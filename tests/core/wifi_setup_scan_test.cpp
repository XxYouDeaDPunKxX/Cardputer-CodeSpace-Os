#include "csos/wifi_setup_scan.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct NoWrites : BlobPort {
    unsigned writes=0;
    BlobResult read(std::uint8_t*,std::size_t,std::size_t& size) override { size=0; return BlobResult::Missing; }
    BlobResult write(const std::uint8_t*,std::size_t) override { ++writes; return BlobResult::WriteFailed; }
    BlobResult commit() override { return BlobResult::CommitFailed; }
};
struct Scan : WifiScanPort {
    WifiScanSnapshot snapshot{};
    unsigned starts=0, cancellations=0;
    bool busy=false;
    bool start(std::uint32_t request,std::uint32_t,const WifiScanKnown&) override {
        if(busy || snapshot.phase==WifiScanPhase::Pending) return false;
        ++starts; snapshot={}; snapshot.request=request; snapshot.phase=WifiScanPhase::Pending; return true;
    }
    void cancel(std::uint32_t request) override { if(request==snapshot.request) ++cancellations; }
    WifiScanSnapshot observe(std::uint32_t) override { return snapshot; }
    void complete() {
        snapshot.phase=WifiScanPhase::Ready; snapshot.count=snapshot.total=1;
        std::strcpy(snapshot.entries[0].ssid,"detected-network"); snapshot.entries[0].rssi=-35;
    }
};
struct Path {
    NoWrites memory; WifiSettingsStore store{memory}; WifiProfiles saved;
    WifiSetup setup{store,saved}; Scan scan; WifiSetupScan binding{setup,scan}; LocalKeys keys;
    void press(Key key) {
        setup.accept(keys.accept({0,key,KeyEdge::Down}));
        setup.accept(keys.accept({0,key,KeyEdge::Up}));
    }
};
static void pending_scan_delivers_one_real_selection_then_password() {
    Path p; CHECK(p.setup.open()); p.binding.tick(1);
    CHECK(p.scan.starts==1 && p.setup.page()==WifiSetupPage::Scanning);
    p.binding.tick(2); CHECK(p.scan.starts==1 && p.memory.writes==0);
    p.scan.complete(); p.binding.tick(3);
    CHECK(p.setup.page()==WifiSetupPage::Networks && p.setup.count()==1);
    CHECK(std::strcmp(p.setup.choice(0)->network.ssid,"detected-network")==0);
    p.binding.tick(4); CHECK(p.scan.starts==1);
    p.press(Key::Enter); CHECK(p.setup.page()==WifiSetupPage::Password);
    CHECK(p.setup.editor().value()[0]==0 && p.memory.writes==0);
}
static void close_and_reopen_waits_for_cancelled_scan_cleanup() {
    Path p; CHECK(p.setup.open()); p.binding.tick(1);
    const auto old=p.scan.snapshot.request;
    p.press(Key::Option); p.binding.tick(2);
    CHECK(p.setup.page()==WifiSetupPage::Closed && p.scan.cancellations==1);
    CHECK(p.setup.open()); p.binding.tick(3);
    CHECK(p.scan.starts==1 && p.setup.scanRequest()!=old);
    p.scan.complete(); p.binding.tick(4); // a late success cannot populate new page
    CHECK(p.setup.page()==WifiSetupPage::Scanning && p.scan.starts==2 && p.setup.count()==0);
    p.scan.complete(); p.binding.tick(5);
    CHECK(p.setup.page()==WifiSetupPage::Networks && p.setup.count()==1);
}
static void rescan_and_busy_retry_do_not_replay_old_results() {
    Path p; CHECK(p.setup.open()); p.scan.busy=true; p.binding.tick(1);
    CHECK(p.scan.starts==0 && p.setup.page()==WifiSetupPage::Scanning);
    p.scan.busy=false; p.binding.tick(2); p.scan.complete(); p.binding.tick(3);
    p.press(Key::R); p.binding.tick(4);
    CHECK(p.setup.page()==WifiSetupPage::Scanning && p.scan.starts==2);
    const auto current=p.scan.snapshot;
    p.scan.snapshot.phase=WifiScanPhase::Ready; --p.scan.snapshot.request;
    p.binding.tick(5); CHECK(p.setup.page()==WifiSetupPage::Scanning);
    p.scan.snapshot=current; p.scan.complete(); p.binding.tick(6);
    CHECK(p.setup.page()==WifiSetupPage::Networks && p.scan.starts==2);
}
static void scan_failure_preserves_saved_and_manual_paths_without_writing() {
    Path p; WifiProfile known{}; std::strcpy(known.ssid,"saved-network");
    std::strcpy(known.password,"sample-password"); CHECK(p.saved.remember(known));
    CHECK(p.setup.open()); p.binding.tick(1); p.scan.snapshot.phase=WifiScanPhase::Failed;
    p.binding.tick(2);
    CHECK(p.setup.page()==WifiSetupPage::Networks && p.setup.notice()==WifiSetupNotice::ScanFailed);
    CHECK(p.setup.count()==1 && p.setup.choice(0)->saved && !p.setup.choice(0)->detected);
    p.press(Key::Tab); p.press(Key::Enter);
    CHECK(p.setup.page()==WifiSetupPage::Name && p.memory.writes==0);
}
static void malformed_port_result_becomes_visible_failure() {
    Path p; CHECK(p.setup.open()); p.binding.tick(1); p.scan.complete();
    p.scan.snapshot.count=11; p.scan.snapshot.total=11; p.binding.tick(2);
    CHECK(p.setup.page()==WifiSetupPage::Networks && p.setup.notice()==WifiSetupNotice::ScanFailed);
    CHECK(p.setup.count()==0 && p.memory.writes==0);
}
int main() {
    pending_scan_delivers_one_real_selection_then_password();
    close_and_reopen_waits_for_cancelled_scan_cleanup();
    rescan_and_busy_retry_do_not_replay_old_results();
    scan_failure_preserves_saved_and_manual_paths_without_writing();
    malformed_port_result_becomes_visible_failure();
    std::puts("Wi-Fi scan/setup lifecycle: 5 scenarios passed.");
}
