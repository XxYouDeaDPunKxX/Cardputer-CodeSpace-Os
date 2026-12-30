#include "csos/network_change.hpp"
#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expression); std::exit(1); } } while (false)
using namespace csos;
static WifiProfile profile(const char* name) {
    WifiProfile value{};
    std::strncpy(value.ssid, name, sizeof value.ssid - 1);
    std::strcpy(value.password, "sample-pass");
    return value;
}
struct Radio : StationPort {
    bool acceptStop = true, acceptStart = true;
    unsigned stops = 0, starts = 0;
    std::uint32_t attempt = 0;
    WifiProfile requested{};
    bool stop(std::uint32_t id) override { ++stops; attempt = id; return acceptStop; }
    bool start(const WifiProfile& target, std::uint32_t id) override {
        ++starts; requested = target; attempt = id; return acceptStart;
    }
};
struct Memory : BlobPort {
    std::vector<std::uint8_t> bytes, staged;
    BlobResult writeResult = BlobResult::Ok, commitResult = BlobResult::Ok;
    unsigned writes = 0;
    bool corrupt = false;
    BlobResult read(std::uint8_t* out, std::size_t capacity, std::size_t& size) override {
        size = bytes.size();
        if (bytes.empty()) return BlobResult::Missing;
        if (size > capacity) return BlobResult::Corrupt;
        std::copy(bytes.begin(), bytes.end(), out); return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* data, std::size_t size) override {
        ++writes;
        if (writeResult != BlobResult::Ok) return writeResult;
        staged.assign(data, data + size); return BlobResult::Ok;
    }
    BlobResult commit() override {
        if (commitResult != BlobResult::Ok) return commitResult;
        bytes = staged;
        if (corrupt) bytes.back() ^= 1;
        return BlobResult::Ok;
    }
};
struct Fixture {
    Radio radio; Memory memory; WifiSettingsStore store{memory};
    WifiProfiles saved; HomeState home;
    NetworkChange change{radio, store, saved, home};
    void observe(StationPhase phase, std::uint32_t now, const char* ssid = "", std::uint32_t id = 0) {
        StationObservation observation{};
        observation.attempt = id ? id : change.attempt(); observation.phase = phase;
        std::strncpy(observation.ssid, ssid, sizeof observation.ssid - 1);
        change.observe(observation, now);
    }
    void test(std::uint32_t now = 1, const WifiProfile& previous = {}) {
        CHECK(change.begin(profile("candidate"), previous, now));
        observe(StationPhase::Stopped, now + 1);
        CHECK(change.phase() == NetworkChangePhase::Testing);
    }
};
static void start_intent_invalidates_home_and_only_verified_connection_saves() {
    Fixture f;
    f.home.network(true);
    f.home.observeDesktop(DesktopPhase::Ready, 1, f.home.context());
    const auto oldContext = f.home.context();
    CHECK(f.change.begin(profile("candidate"), {}, 2));
    CHECK(!f.home.online() && f.home.context() != oldContext && !f.home.canConnect(2));
    CHECK(f.radio.stops == 1 && f.radio.starts == 0 && f.memory.writes == 0);
    f.observe(StationPhase::Stopped, 3);
    CHECK(f.radio.starts == 1 && !f.home.online() && f.memory.writes == 0);
    f.observe(StationPhase::Starting, 4);
    CHECK(!f.home.online() && f.memory.writes == 0);
    f.observe(StationPhase::Online, 5, "candidate");
    CHECK(f.change.outcome() == NetworkChangeOutcome::Connected && f.home.online());
    CHECK(f.change.phase() == NetworkChangePhase::Idle && f.change.saveState() == NetworkSaveState::Saved);
    CHECK(f.saved.count == 1 && f.memory.writes == 1 && !f.home.canConnect(5));
    CHECK(std::strcmp(f.change.activeProfile().ssid, "candidate") == 0);
}
static void stale_wrong_and_malformed_facts_cannot_complete_the_test() {
    Fixture f; f.test();
    f.observe(StationPhase::Online, 3, "candidate", f.change.attempt() - 1);
    f.observe(StationPhase::Online, 4, "different");
    StationObservation bad{}; bad.attempt = f.change.attempt(); bad.phase = StationPhase::Online;
    std::fill(std::begin(bad.ssid), std::end(bad.ssid), 'x'); f.change.observe(bad, 5);
    CHECK(!f.home.online() && f.saved.count == 0 && f.change.phase() == NetworkChangePhase::Testing);
}
static void cancel_stops_candidate_restores_previous_and_rejects_late_success() {
    Fixture f; CHECK(f.saved.remember(profile("previous"))); f.test(1, profile("previous"));
    const auto tested = f.change.attempt();
    f.change.cancel(); f.observe(StationPhase::Online, 3, "candidate");
    CHECK(f.change.phase() == NetworkChangePhase::DisconnectingToRestore && !f.home.online());
    CHECK(f.memory.writes == 0 && f.change.attempt() != tested);
    f.observe(StationPhase::Stopped, 4);
    CHECK(f.change.phase() == NetworkChangePhase::Restoring && std::strcmp(f.radio.requested.ssid, "previous") == 0);
    f.change.cancel(); f.observe(StationPhase::Online, 5, "candidate", tested);
    CHECK(!f.home.online());
    f.observe(StationPhase::Online, 6, "previous");
    CHECK(f.home.online() && f.change.outcome() == NetworkChangeOutcome::Cancelled && f.memory.writes == 0);
    CHECK(f.saved.count == 1 && f.saved.find("previous") == 0 && f.saved.find("candidate") == -1);
}
static void test_timeout_restores_with_wraparound_safe_elapsed_time() {
    Fixture f; f.test(UINT_MAX - 100, profile("previous"));
    f.change.tick(static_cast<std::uint32_t>(UINT_MAX - 99u + 19999u));
    CHECK(f.change.phase() == NetworkChangePhase::Testing);
    f.change.tick(static_cast<std::uint32_t>(UINT_MAX - 99u + 20000u));
    CHECK(f.change.phase() == NetworkChangePhase::DisconnectingToRestore);
    CHECK(f.change.fault() == NetworkChangeFault::AssociationTimeout);
    f.observe(StationPhase::Stopped, 20001);
    f.observe(StationPhase::Online, 20002, "previous");
    CHECK(f.home.online() && f.change.outcome() == NetworkChangeOutcome::Failed);
}
static void no_previous_network_finishes_offline_after_stop() {
    for (bool cancel : {false, true}) {
        Fixture f; f.test();
        if (cancel) { f.change.cancel(); f.change.tick(3); }
        else f.observe(StationPhase::Failed, 3);
        f.observe(StationPhase::Stopped, 4);
        CHECK(!f.home.online() && f.change.phase() == NetworkChangePhase::Idle);
        CHECK(f.change.outcome() == (cancel ? NetworkChangeOutcome::Cancelled : NetworkChangeOutcome::Failed));
        CHECK(f.change.saveState() == NetworkSaveState::NotAttempted && f.memory.writes == 0);
    }
}
static void full_or_failed_storage_keeps_a_verified_connection_usable() {
    for (unsigned variant = 0; variant < 4; ++variant) {
        Fixture f;
        CHECK(f.saved.remember(profile("previous")));
        if (variant == 0) for (unsigned i = 1; i < 8; ++i)
            CHECK(f.saved.remember(profile((std::string("saved-") + std::to_string(i)).c_str())));
        if (variant == 1) f.memory.writeResult = BlobResult::WriteFailed;
        if (variant == 2) f.memory.commitResult = BlobResult::CommitFailed;
        if (variant == 3) f.memory.corrupt = true;
        const auto oldPreferred = f.saved.preferred;
        f.test(); f.observe(StationPhase::Online, 3, "candidate");
        CHECK(f.home.online() && f.change.outcome() == NetworkChangeOutcome::Connected);
        CHECK(f.change.saveState() == (variant == 0 ? NetworkSaveState::Full : NetworkSaveState::Failed));
        if (variant) CHECK(f.change.saveResult() == (variant == 1 ? BlobResult::WriteFailed :
                                                   variant == 2 ? BlobResult::CommitFailed : BlobResult::VerifyFailed));
        CHECK(f.saved.preferred == oldPreferred && f.saved.find("candidate") == -1);
    }
}
static void rejected_driver_commands_and_disconnect_timeouts_are_explicit() {
    Fixture rejected; rejected.radio.acceptStop = false;
    CHECK(rejected.change.begin(profile("candidate"), {}, 1));
    CHECK(rejected.change.outcome() == NetworkChangeOutcome::Failed && rejected.change.fault() == NetworkChangeFault::StopRejected);
    Fixture timeout; CHECK(timeout.change.begin(profile("candidate"), {}, 1));
    timeout.change.tick(1500); CHECK(timeout.change.phase() == NetworkChangePhase::Disconnecting);
    timeout.change.tick(1501); CHECK(timeout.change.fault() == NetworkChangeFault::DisconnectTimeout);
    CHECK(timeout.change.outcome() == NetworkChangeOutcome::Failed && !timeout.home.online());
    Fixture start; start.radio.acceptStart = false;
    CHECK(start.change.begin(profile("candidate"), {}, 1)); start.observe(StationPhase::Stopped, 2);
    CHECK(start.change.phase() == NetworkChangePhase::DisconnectingToRestore);
    CHECK(start.change.fault() == NetworkChangeFault::StartRejected);
}
static void restoration_errors_cannot_claim_previous_network_online() {
    for (unsigned variant = 0; variant < 4; ++variant) {
        Fixture f; f.test(1, profile("previous")); f.change.cancel(); f.change.tick(3);
        if (variant == 0) f.radio.acceptStart = false;
        f.observe(StationPhase::Stopped, 4);
        if (variant == 1) f.observe(StationPhase::Failed, 5);
        if (variant == 3) f.radio.acceptStop = false;
        if (variant >= 2) f.change.tick(20004);
        CHECK(!f.home.online() && f.change.phase() == NetworkChangePhase::Idle);
        CHECK(f.change.fault() == (variant == 0 ? NetworkChangeFault::RestoreStartRejected :
                                  variant == 1 ? NetworkChangeFault::RestoreFailed :
                                  variant == 2 ? NetworkChangeFault::RestoreTimeout : NetworkChangeFault::StopRejected));
        CHECK(f.change.activeProfile().ssid[0] == 0 && f.memory.writes == 0);
        CHECK(f.radio.stops == 3); // failed restoration must stop its producer
    }
}
static void invalid_or_busy_requests_leave_the_transaction_unchanged() {
    Fixture f; auto invalid = profile("");
    CHECK(!f.change.begin(invalid, {}, 1) && f.radio.stops == 0);
    auto malformed = profile("previous");
    std::fill(std::begin(malformed.password), std::end(malformed.password), 'x');
    CHECK(!f.change.begin(profile("candidate"), malformed, 1) && f.radio.stops == 0);
    f.test(); const auto attempt = f.change.attempt();
    CHECK(!f.change.begin(profile("other"), {}, 3));
    CHECK(f.radio.stops == 1 && f.change.attempt() == attempt && f.change.phase() == NetworkChangePhase::Testing);
}
static void cancelling_during_initial_disconnect_never_starts_the_candidate() {
    Fixture f; CHECK(f.change.begin(profile("candidate"), profile("previous"), 1));
    f.change.cancel(); f.change.cancel(); f.observe(StationPhase::Stopped, 2);
    CHECK(f.change.phase() == NetworkChangePhase::Restoring && f.radio.starts == 1);
    CHECK(std::strcmp(f.radio.requested.ssid, "previous") == 0);
    f.observe(StationPhase::Online, 3, "previous");
    CHECK(f.change.outcome() == NetworkChangeOutcome::Cancelled && f.memory.writes == 0);
}
static void disconnect_only_keeps_attempt_barrier_and_has_no_save_or_restore() {
    Fixture f; CHECK(f.change.begin(profile("current"),{},1)); f.observe(StationPhase::Stopped,2);
    f.observe(StationPhase::Online,3,"current"); CHECK(f.home.online());
    const auto old=f.change.attempt(); const auto writes=f.memory.writes; const auto starts=f.radio.starts;
    CHECK(f.change.disconnect(4) && !f.home.online()); CHECK(f.change.attempt()!=old);
    StationObservation stale{}; stale.attempt=old; stale.phase=StationPhase::Stopped;
    f.change.observe(stale,5); CHECK(f.change.outcome()==NetworkChangeOutcome::Pending);
    f.observe(StationPhase::Online,6,"current"); CHECK(f.change.outcome()==NetworkChangeOutcome::Pending);
    f.change.cancel(); f.observe(StationPhase::Stopped,7);
    CHECK(f.change.outcome()==NetworkChangeOutcome::Disconnected && f.change.phase()==NetworkChangePhase::Idle);
    CHECK(!f.change.activeProfile().ssid[0] && f.memory.writes==writes && f.radio.starts==starts);
}
static void disconnect_only_failures_and_clock_wrap_do_not_report_a_physical_stop() {
    Fixture rejected; rejected.radio.acceptStop=false; CHECK(rejected.change.disconnect(1));
    CHECK(rejected.change.outcome()==NetworkChangeOutcome::Failed && rejected.change.fault()==NetworkChangeFault::StopRejected);
    Fixture timeout; CHECK(timeout.change.disconnect(0xfffffff0u)); timeout.change.tick(0x100u);
    CHECK(timeout.change.outcome()==NetworkChangeOutcome::Pending); timeout.change.tick(0x5ccu);
    CHECK(timeout.change.outcome()==NetworkChangeOutcome::Failed && timeout.change.fault()==NetworkChangeFault::DisconnectTimeout);
    CHECK(timeout.memory.writes==0 && timeout.radio.starts==0);
}
int main() {
    start_intent_invalidates_home_and_only_verified_connection_saves();
    stale_wrong_and_malformed_facts_cannot_complete_the_test();
    cancel_stops_candidate_restores_previous_and_rejects_late_success();
    test_timeout_restores_with_wraparound_safe_elapsed_time();
    no_previous_network_finishes_offline_after_stop();
    full_or_failed_storage_keeps_a_verified_connection_usable();
    rejected_driver_commands_and_disconnect_timeouts_are_explicit();
    restoration_errors_cannot_claim_previous_network_online();
    invalid_or_busy_requests_leave_the_transaction_unchanged();
    cancelling_during_initial_disconnect_never_starts_the_candidate();
    disconnect_only_keeps_attempt_barrier_and_has_no_save_or_restore();
    disconnect_only_failures_and_clock_wrap_do_not_report_a_physical_stop();
    std::puts("Network change: 12 verified switch/cancel/restore/disconnect scenarios passed.");
}
