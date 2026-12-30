#include "csos/network_change.hpp"
#include <cstring>

namespace csos {
bool NetworkChange::forgetCompletedCredentials(const char* name) {
    if(!name || !name[0] || phase_!=NetworkChangePhase::Idle) return false;
    WifiProfile* profiles[]{&candidate_,&previous_,&active_};
    for(auto* profile:profiles)
        if(std::strncmp(profile->ssid,name,sizeof profile->ssid)==0) *profile={};
    return true;
}
bool NetworkChange::disconnect(std::uint32_t now) {
    if(phase_!=NetworkChangePhase::Idle) return false;
    candidate_=previous_=active_={}; cancelled_=false;
    savePolicy_=SettingsSavePolicy::PreserveInvalid;
    fault_=NetworkChangeFault::None; saveState_=NetworkSaveState::NotAttempted; saveResult_=BlobResult::Ok;
    outcome_=NetworkChangeOutcome::Pending; phase_=NetworkChangePhase::DisconnectingOnly; since_=now;
    home_.network(false);
    if(!station_.stop(nextAttempt())) finishOffline(NetworkChangeFault::StopRejected);
    return true;
}
namespace {
constexpr std::uint32_t DisconnectMs = 1500, AssociationMs = 20000;
}
std::uint32_t NetworkChange::nextAttempt() {
    if (++attempt_ == 0) ++attempt_;
    return attempt_;
}
bool NetworkChange::begin(const WifiProfile& candidate, const WifiProfile& previous, std::uint32_t now,SettingsSavePolicy policy) {
    if (phase_ != NetworkChangePhase::Idle || !wifiProfileValid(candidate)
        || (previous.ssid[0] && !wifiProfileValid(previous))) return false;
    candidate_ = candidate;
    savePolicy_=policy;
    previous_ = previous.ssid[0] ? previous : WifiProfile{};
    active_ = {};
    cancelled_ = false;
    fault_ = NetworkChangeFault::None;
    saveState_ = NetworkSaveState::NotAttempted;
    saveResult_ = BlobResult::Ok;
    outcome_ = NetworkChangeOutcome::Pending;
    phase_ = NetworkChangePhase::Disconnecting;
    since_ = now;
    home_.network(false);
    if (!station_.stop(nextAttempt())) finishOffline(NetworkChangeFault::StopRejected);
    return true;
}
void NetworkChange::cancel() {
    if (phase_ == NetworkChangePhase::Disconnecting || phase_ == NetworkChangePhase::Testing) cancelled_ = true;
}
void NetworkChange::finishOffline(NetworkChangeFault fault) {
    // Stop a failed/timed-out restore so it cannot keep associating in the
    // background. Acceptance still does not prove a physical stopped barrier.
    if (phase_ == NetworkChangePhase::Restoring && !station_.stop(nextAttempt())) fault = NetworkChangeFault::StopRejected;
    fault_ = fault;
    home_.network(false);
    active_ = {};
    phase_ = NetworkChangePhase::Idle;
    outcome_ = cancelled_ ? NetworkChangeOutcome::Cancelled : NetworkChangeOutcome::Failed;
}
void NetworkChange::rollback(NetworkChangeFault fault, std::uint32_t now) {
    fault_ = fault;
    phase_ = NetworkChangePhase::DisconnectingToRestore;
    since_ = now;
    if (!station_.stop(nextAttempt())) finishOffline(NetworkChangeFault::StopRejected);
}
void NetworkChange::restore(std::uint32_t now) {
    if (!previous_.ssid[0]) { finishOffline(fault_); return; }
    phase_ = NetworkChangePhase::Restoring;
    since_ = now;
    if (!station_.start(previous_, nextAttempt())) finishOffline(NetworkChangeFault::RestoreStartRejected);
}
void NetworkChange::stopped(std::uint32_t now) {
    if (phase_ == NetworkChangePhase::DisconnectingToRestore || cancelled_) { restore(now); return; }
    phase_ = NetworkChangePhase::Testing;
    since_ = now;
    if (!station_.start(candidate_, nextAttempt())) rollback(NetworkChangeFault::StartRejected, now);
}
void NetworkChange::connected() {
    active_ = candidate_;
    home_.network(true);
    phase_ = NetworkChangePhase::Idle;
    outcome_ = NetworkChangeOutcome::Connected;
    auto draft = saved_;
    if (!draft.valid()) {
        saveState_ = NetworkSaveState::Failed;
        saveResult_ = BlobResult::InvalidInput;
    } else if (!draft.remember(candidate_)) {
        saveState_ = NetworkSaveState::Full;
    } else {
        saveResult_ = store_.save(draft,savePolicy_);
        saveState_ = saveResult_ == BlobResult::Ok ? NetworkSaveState::Saved : NetworkSaveState::Failed;
        if (saveResult_ == BlobResult::Ok) saved_ = draft;
    }
}
void NetworkChange::observe(const StationObservation& observation, std::uint32_t now) {
    if (phase_ == NetworkChangePhase::Idle || observation.attempt != attempt_) return;
    if(phase_==NetworkChangePhase::DisconnectingOnly) {
        if(observation.phase==StationPhase::Stopped) {
            phase_=NetworkChangePhase::Idle; outcome_=NetworkChangeOutcome::Disconnected;
        } else if(observation.phase==StationPhase::Failed) finishOffline(NetworkChangeFault::StopRejected);
        return;
    }
    if (phase_ == NetworkChangePhase::Testing && cancelled_) {
        rollback(NetworkChangeFault::None, now); return;
    }
    if (phase_ == NetworkChangePhase::Disconnecting || phase_ == NetworkChangePhase::DisconnectingToRestore) {
        if (observation.phase == StationPhase::Stopped) stopped(now);
        else if (observation.phase == StationPhase::Failed) finishOffline(NetworkChangeFault::StopRejected);
        return;
    }
    if (observation.phase == StationPhase::Failed || observation.phase == StationPhase::Stopped) {
        if (phase_ == NetworkChangePhase::Testing) rollback(NetworkChangeFault::AssociationFailed, now);
        else finishOffline(NetworkChangeFault::RestoreFailed);
        return;
    }
    if (observation.phase != StationPhase::Online ||
        !std::memchr(observation.ssid, '\0', sizeof observation.ssid)) return;
    const auto& expected = phase_ == NetworkChangePhase::Testing ? candidate_ : previous_;
    if (std::strcmp(observation.ssid, expected.ssid) != 0) return;
    if (phase_ == NetworkChangePhase::Testing) connected();
    else {
        active_ = previous_;
        home_.network(true);
        phase_ = NetworkChangePhase::Idle;
        outcome_ = cancelled_ ? NetworkChangeOutcome::Cancelled : NetworkChangeOutcome::Failed;
    }
}
void NetworkChange::tick(std::uint32_t now) {
    if (phase_ == NetworkChangePhase::Idle) return;
    if (phase_ == NetworkChangePhase::Testing && cancelled_) {
        rollback(NetworkChangeFault::None, now); return;
    }
    const auto elapsed = std::uint32_t(now - since_);
    if (phase_ == NetworkChangePhase::Disconnecting || phase_ == NetworkChangePhase::DisconnectingToRestore
        || phase_ == NetworkChangePhase::DisconnectingOnly) {
        if (elapsed >= DisconnectMs) finishOffline(NetworkChangeFault::DisconnectTimeout);
    } else if (elapsed >= AssociationMs) {
        if (phase_ == NetworkChangePhase::Testing) rollback(NetworkChangeFault::AssociationTimeout, now);
        else finishOffline(NetworkChangeFault::RestoreTimeout);
    }
}
} // namespace csos
