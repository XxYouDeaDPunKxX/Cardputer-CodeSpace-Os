#include "csos/network_runtime.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct Memory : BlobPort {
    std::vector<std::uint8_t> data, pending;
    unsigned writes=0; bool fail=false;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=data.size(); if(data.empty()) return BlobResult::Missing;
        if(size>capacity) return BlobResult::Corrupt;
        std::copy(data.begin(),data.end(),out); return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* in,std::size_t size) override {
        ++writes; pending.assign(in,in+size); return BlobResult::Ok;
    }
    BlobResult commit() override { if(fail) return BlobResult::CommitFailed; data=pending; return BlobResult::Ok; }
};
struct Station : StationPort {
    unsigned stops=0, starts=0; std::uint32_t attempt=0; WifiProfile target{};
    bool stop(std::uint32_t id) override { ++stops; attempt=id; return true; }
    bool start(const WifiProfile& value,std::uint32_t id) override { ++starts; target=value; attempt=id; return true; }
};
struct Scan : WifiScanPort {
    WifiScanSnapshot result; WifiScanKnown known; unsigned starts=0, cancelled=0;
    bool start(std::uint32_t id,std::uint32_t,const WifiScanKnown& names) override {
        if(result.phase==WifiScanPhase::Pending) return false;
        ++starts; known=names; result={}; result.request=id; result.phase=WifiScanPhase::Pending; return true;
    }
    void cancel(std::uint32_t id) override { if(id==result.request) ++cancelled; }
    WifiScanSnapshot observe(std::uint32_t) override { return result; }
};
static WifiProfile profile(const char* name) {
    WifiProfile p{}; std::strncpy(p.ssid,name,32); std::strcpy(p.password,"sample-pass"); return p;
}
struct Path {
    Memory memory; WifiSettingsStore store{memory}; WifiProfiles saved; HomeState home; SessionState session;
    Station station; Scan scan; NetworkRuntime runtime{station,scan,store,saved,home,session};
    std::uint32_t clock=1;
    void tick(StationPhase phase=StationPhase::Stopped,const char* name="",std::uint32_t link=0) {
        StationObservation o{}; o.attempt=station.attempt; o.phase=phase; o.link=link;
        std::strncpy(o.ssid,name,32); runtime.tick(o,clock++);
    }
    void savedBoot() {
        CHECK(saved.remember(profile("primary"))); CHECK(store.save(saved)==BlobResult::Ok); memory.writes=0;
        tick(); tick(); CHECK(std::strcmp(station.target.ssid,"primary")==0);
        tick(StationPhase::Online,"primary",1); CHECK(home.online());
    }
    SessionToken desktop() {
        const auto token=session.begin(); CHECK(session.transportConnected(token)); CHECK(session.authenticated(token));
        CHECK(session.negotiated(token)); CHECK(session.imagePresented(token)); return token;
    }
    void failPreferredToScan() {
        tick(); tick(); tick(StationPhase::Failed); tick(); tick();
        CHECK(scan.starts==1 && runtime.phase()==NetworkRuntimePhase::Scanning);
    }
};
static void fresh_boot_has_no_credentials_or_implicit_scan_write_or_desktop() {
    Path p; p.tick(); p.tick();
    CHECK(p.runtime.phase()==NetworkRuntimePhase::Offline && p.station.starts==0 && p.station.stops==0);
    CHECK(p.scan.starts==0 && p.memory.writes==0 && p.session.phase()==SessionPhase::Idle);
}
static void saved_boot_is_verified_and_does_not_rewrite_identical_profile() {
    Path p; p.savedBoot();
    CHECK(p.runtime.phase()==NetworkRuntimePhase::Online && p.memory.writes==0);
    CHECK(p.home.host()==HostPhase::Unknown && !p.home.canConnect(p.clock));
}
static void same_ssid_new_ip_invalidates_host_probes_and_old_session() {
    Path p; p.savedBoot(); const auto token=p.desktop(); const auto context=p.home.context();
    CHECK(p.home.observeHost(HostPhase::Running,p.clock,context));
    CHECK(p.home.observeDesktop(DesktopPhase::Ready,p.clock,context));
    p.tick(StationPhase::Online,"primary",2);
    CHECK(p.home.online() && p.home.context()!=context && !p.home.canConnect(p.clock));
    CHECK(p.session.phase()==SessionPhase::Failed && !p.session.imagePresented(token));
    CHECK(!p.home.observeDesktop(DesktopPhase::Ready,p.clock,context));
}
static void link_loss_invalidates_once_and_recovers_active_profile_after_reference_interval() {
    Path p; p.savedBoot(); const auto token=p.desktop(); const auto starts=p.station.starts;
    p.tick(StationPhase::Failed); CHECK(!p.home.online() && p.session.phase()==SessionPhase::Failed);
    const auto context=p.home.context(); p.tick(StationPhase::Failed);
    CHECK(p.home.context()==context && !p.session.imagePresented(token) && p.station.starts==starts);
    p.clock=30001; p.tick(StationPhase::Failed); p.tick();
    CHECK(p.station.starts==starts+1 && std::strcmp(p.station.target.ssid,"primary")==0);
    p.tick(StationPhase::Online,"primary",3); CHECK(p.home.online());
}
static void scan_detected_saved_alternative_is_tried_without_repeating_primary() {
    Path p; CHECK(p.saved.remember(profile("backup"))); CHECK(p.saved.remember(profile("primary")));
    p.failPreferredToScan(); p.scan.result.phase=WifiScanPhase::Ready;
    p.scan.result.count=p.scan.result.total=2;
    std::strcpy(p.scan.result.entries[0].ssid,"primary"); std::strcpy(p.scan.result.entries[1].ssid,"backup");
    p.tick(); p.tick(); CHECK(std::strcmp(p.station.target.ssid,"backup")==0);
    p.tick(StationPhase::Online,"backup",1);
    CHECK(p.home.online() && p.saved.preferred==0 && p.memory.writes==1);
}
static void truncated_scan_does_not_exclude_a_saved_ap_beyond_the_window() {
    Path p; CHECK(p.saved.remember(profile("weak-backup"))); CHECK(p.saved.remember(profile("primary")));
    p.failPreferredToScan(); p.scan.result.phase=WifiScanPhase::Ready;
    p.scan.result.count=1; p.scan.result.total=30; std::strcpy(p.scan.result.entries[0].ssid,"unrelated");
    p.scan.result.knownComplete=true; p.scan.result.knownPresent=1; // weak-backup was actually observed outside window
    p.tick(); p.tick(); CHECK(std::strcmp(p.station.target.ssid,"weak-backup")==0);
}
static void truncated_scan_never_guesses_that_an_unobserved_saved_network_is_present() {
    Path p; CHECK(p.saved.remember(profile("absent-backup"))); CHECK(p.saved.remember(profile("primary")));
    p.failPreferredToScan(); p.scan.result.phase=WifiScanPhase::Ready;
    p.scan.result.count=1; p.scan.result.total=30; std::strcpy(p.scan.result.entries[0].ssid,"unrelated");
    p.scan.result.knownComplete=true; p.scan.result.knownPresent=0;
    p.tick(); p.tick(); CHECK(p.station.starts==1 && p.runtime.phase()==NetworkRuntimePhase::Waiting);
}
static void failed_or_empty_complete_scan_waits_without_invented_connectivity() {
    for(bool fail : {false,true}) {
        Path p; CHECK(p.saved.remember(profile("primary"))); p.failPreferredToScan();
        p.scan.result.phase=fail?WifiScanPhase::Failed:WifiScanPhase::Ready; p.tick();
        CHECK(p.runtime.failedScanRequest()==(fail?p.scan.result.request:0u));
        CHECK(p.runtime.phase()==NetworkRuntimePhase::Waiting && !p.home.online() && p.memory.writes==0);
        const auto starts=p.station.starts; p.tick(); CHECK(p.station.starts==starts);
    }
}
static void pausing_cancels_recovery_and_cannot_save_late_success() {
    Path p; CHECK(p.saved.remember(profile("primary"))); p.tick(); p.tick();
    p.runtime.pause(true); p.tick(StationPhase::Online,"primary",1);
    CHECK(!p.home.online() && p.memory.writes==0); p.tick();
    CHECK(p.runtime.phase()==NetworkRuntimePhase::Paused);
    p.runtime.pause(false); p.tick(); p.tick();
    CHECK(p.station.starts==2);
}
static void pause_waits_for_scan_cleanup_before_yielding_or_restarting() {
    Path p; CHECK(p.saved.remember(profile("primary"))); p.failPreferredToScan();
    p.runtime.pause(true); p.tick(); CHECK(p.scan.cancelled>0);
    CHECK(!p.runtime.choose(profile("manual"),p.clock));
    p.scan.result.phase=WifiScanPhase::Ready; p.tick();
    CHECK(p.runtime.phase()==NetworkRuntimePhase::Paused && p.memory.writes==0);
    CHECK(p.runtime.choose(profile("manual"),p.clock));
}
static void session_only_success_stays_usable_and_recovers_without_saved_profile() {
    Path p; p.memory.fail=true; p.runtime.pause(true);
    CHECK(p.runtime.choose(profile("temporary"),p.clock++)); p.tick(); p.tick(StationPhase::Online,"temporary",1);
    CHECK(p.home.online() && p.saved.count==0 && p.runtime.change().saveState()==NetworkSaveState::Failed);
    p.runtime.pause(false); p.tick(StationPhase::Failed); p.tick();
    CHECK(std::strcmp(p.station.target.ssid,"temporary")==0 && p.station.starts==2);
}
static void manual_cancel_restores_previous_and_active_session_blocks_network_switch() {
    Path p; p.savedBoot(); const auto token=p.desktop(); const auto stops=p.station.stops;
    CHECK(!p.runtime.choose(profile("manual"),p.clock) && p.station.stops==stops);
    CHECK(p.session.requestClose(token)); CHECK(p.session.closed(token));
    CHECK(p.runtime.choose(profile("manual"),p.clock++)); p.tick(); p.runtime.cancelChange();
    p.tick(StationPhase::Online,"manual",2); p.tick();
    CHECK(std::strcmp(p.station.target.ssid,"primary")==0); p.tick(StationPhase::Online,"primary",3);
    CHECK(p.home.online() && p.runtime.change().outcome()==NetworkChangeOutcome::Cancelled && p.memory.writes==0);
}
static void malformed_or_stale_observations_cannot_publish_online() {
    Path p; CHECK(p.saved.remember(profile("primary"))); p.tick(); p.tick();
    StationObservation stale{}; stale.phase=StationPhase::Online; stale.attempt=999; stale.link=1;
    std::strcpy(stale.ssid,"primary"); p.runtime.tick(stale,p.clock++); CHECK(!p.home.online());
    stale.attempt=p.station.attempt; std::memset(stale.ssid,'x',sizeof stale.ssid);
    p.runtime.tick(stale,p.clock++); CHECK(!p.home.online());
    p.tick(StationPhase::Online,"wrong-network",1); CHECK(!p.home.online());
}
static void invalid_saved_profiles_are_not_used_and_retry_handles_clock_wrap() {
    Path corrupt; corrupt.saved.count=9; corrupt.tick();
    CHECK(corrupt.station.starts==0 && corrupt.scan.starts==0);
    Path p; p.clock=0xfffffff0u; CHECK(p.saved.remember(profile("primary"))); p.failPreferredToScan();
    p.scan.result.phase=WifiScanPhase::Failed; p.tick();
    const auto stops=p.station.stops; p.clock=0x100u; p.tick(); CHECK(p.station.stops==stops);
    p.clock=0x7520u; p.tick(); CHECK(p.station.stops==stops+1);
}
static void leaving_editor_does_not_immediately_overrule_failed_manual_change() {
    Path p; CHECK(p.saved.remember(profile("primary"))); p.runtime.pause(true);
    CHECK(p.runtime.choose(profile("manual"),p.clock++)); p.tick();
    p.runtime.pause(false); p.tick(StationPhase::Failed); p.tick();
    CHECK(p.runtime.phase()==NetworkRuntimePhase::Waiting && !p.home.online());
    const auto stops=p.station.stops; p.tick(); CHECK(p.station.stops==stops);
    p.runtime.retry(); p.tick(); CHECK(p.station.stops==stops+1);
}
static void forget_current_retains_live_link_but_erases_recovery_credentials() {
    Path p; p.savedBoot(); const auto token=p.desktop(); const auto stops=p.station.stops;
    CHECK(!p.runtime.forgottenActive("primary",true,p.clock)); // deletion has not succeeded
    CHECK(p.saved.forget(0) && p.store.save(p.saved)==BlobResult::Ok); p.memory.writes=0;
    CHECK(p.runtime.forgottenActive("primary",true,p.clock));
    CHECK(p.home.online() && p.session.phase()==SessionPhase::Active && p.station.stops==stops);
    CHECK(!p.runtime.activeProfile().ssid[0] && std::strcmp(p.runtime.networkName(),"primary")==0);
    CHECK(!p.runtime.change().activeProfile().ssid[0]);
    p.tick(StationPhase::Online,"primary",1);
    CHECK(p.home.online() && p.session.imagePresented(token) && p.memory.writes==0);
    p.tick(StationPhase::Failed); p.clock+=30000; p.tick(StationPhase::Failed); p.tick();
    CHECK(!p.home.online() && p.station.stops==stops && p.station.starts==1 && p.memory.writes==0);
}
static void forget_current_before_linux_requests_a_verified_stop_without_saving() {
    Path p; p.savedBoot(); const auto oldAttempt=p.station.attempt; const auto stops=p.station.stops;
    CHECK(p.saved.forget(0) && p.store.save(p.saved)==BlobResult::Ok); p.memory.writes=0;
    CHECK(p.runtime.forgottenActive("primary",false,p.clock++));
    CHECK(p.station.stops==stops+1 && p.station.attempt!=oldAttempt && !p.home.online());
    CHECK(p.runtime.change().outcome()==NetworkChangeOutcome::Pending);
    p.tick(); CHECK(p.runtime.change().outcome()==NetworkChangeOutcome::Disconnected && p.memory.writes==0);
    CHECK(!p.runtime.activeProfile().ssid[0] && p.station.starts==1);
}
static void lost_forgotten_link_scans_remaining_saved_names_instead_of_guessing() {
    Path p; CHECK(p.saved.remember(profile("backup"))); p.savedBoot(); p.desktop();
    CHECK(p.saved.forget(1) && p.store.save(p.saved)==BlobResult::Ok); p.memory.writes=0;
    CHECK(p.runtime.forgottenActive("primary",true,p.clock)); p.runtime.pause(false);
    p.tick(StationPhase::Failed); p.clock+=30000; p.tick(StationPhase::Failed);
    CHECK(p.scan.starts==1 && p.station.starts==1 && p.memory.writes==0);
    CHECK(p.scan.known.count==1 && std::strcmp(p.scan.known.ssids[0],"backup")==0);
    p.scan.result.phase=WifiScanPhase::Ready; p.scan.result.knownComplete=true; p.scan.result.knownPresent=0;
    p.tick(); CHECK(p.station.starts==1 && p.saved.find("primary")==-1);
}
int main() {
    truncated_scan_never_guesses_that_an_unobserved_saved_network_is_present();
    fresh_boot_has_no_credentials_or_implicit_scan_write_or_desktop();
    saved_boot_is_verified_and_does_not_rewrite_identical_profile();
    same_ssid_new_ip_invalidates_host_probes_and_old_session();
    link_loss_invalidates_once_and_recovers_active_profile_after_reference_interval();
    scan_detected_saved_alternative_is_tried_without_repeating_primary();
    truncated_scan_does_not_exclude_a_saved_ap_beyond_the_window();
    failed_or_empty_complete_scan_waits_without_invented_connectivity();
    pausing_cancels_recovery_and_cannot_save_late_success();
    pause_waits_for_scan_cleanup_before_yielding_or_restarting();
    session_only_success_stays_usable_and_recovers_without_saved_profile();
    manual_cancel_restores_previous_and_active_session_blocks_network_switch();
    malformed_or_stale_observations_cannot_publish_online();
    invalid_saved_profiles_are_not_used_and_retry_handles_clock_wrap();
    leaving_editor_does_not_immediately_overrule_failed_manual_change();
    forget_current_retains_live_link_but_erases_recovery_credentials();
    forget_current_before_linux_requests_a_verified_stop_without_saving();
    lost_forgotten_link_scans_remaining_saved_names_instead_of_guessing();
    std::puts("Network runtime: 18 recovery/session/forget composition scenarios passed.");
}
