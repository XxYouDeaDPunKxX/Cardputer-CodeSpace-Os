#include "csos/session_network_setup.hpp"
namespace csos {
namespace {
bool same(SessionToken a,SessionToken b) { return a.context==b.context && a.attempt==b.attempt; }
}
std::uint32_t SessionNetworkSetup::prepare(const WifiProfile& profile,bool inSession,SessionToken current,SettingsSavePolicy policy) {
    if(!wifiProfileValid(profile) || (inSession && (!current.context || !current.attempt))) return 0;
    if(++sequence_==0) ++sequence_;
    draft_=profile; draftSession_=inSession?current:SessionToken{};
    draftPolicy_=policy;
    request_=sequence_;
    if(!inSession) {
        pending_=draft_; pendingSession_={}; released_=true;
        pendingPolicy_=draftPolicy_;draftPolicy_=SettingsSavePolicy::PreserveInvalid;
        draft_={}; draftSession_={}; request_=0;
    }
    return sequence_;
}
bool SessionNetworkSetup::confirm(std::uint32_t request,SessionToken current) {
    if(!request || request!=request_ || !same(current,draftSession_)) return false;
    pending_=draft_; pendingSession_=current; released_=false;
    pendingPolicy_=draftPolicy_;draftPolicy_=SettingsSavePolicy::PreserveInvalid;
    draft_={}; draftSession_={}; request_=0;
    return true;
}
void SessionNetworkSetup::cancelEdit(std::uint32_t request) {
    if(!request || request!=request_) return;
    draft_={}; draftSession_={}; request_=0;
    draftPolicy_=SettingsSavePolicy::PreserveInvalid;
}
void SessionNetworkSetup::sessionReleased(SessionToken ended) {
    if(!ended.context || !ended.attempt) return;
    if(same(ended,draftSession_)) cancelEdit(request_);
    if(pending_.ssid[0] && same(ended,pendingSession_)) released_=true;
}
void SessionNetworkSetup::tick(std::uint32_t now) {
    if(!pending_.ssid[0] || !released_) return;
    // Pausing only cancels automatic work; poll/cleanup proceeds through the
    // existing runtime before this explicit transaction can acquire the radio.
    runtime_.pause(true);
    if(runtime_.choose(pending_,now,pendingPolicy_)) {
        pending_={}; pendingSession_={}; released_=false;pendingPolicy_=SettingsSavePolicy::PreserveInvalid;
    }
}
} // namespace csos
