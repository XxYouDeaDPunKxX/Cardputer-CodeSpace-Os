#include "csos/network_runtime.hpp"
#include <cstring>
namespace csos {
bool NetworkRuntime::forgottenActive(const char* name,bool inSession,std::uint32_t now) {
    if(!name || !name[0] || !saved_.valid() || saved_.find(name)>=0 || owner_!=Owner::None || scanRequest_
        || !observedSsid_[0] || std::strncmp(name,observedSsid_,sizeof observedSsid_)!=0) return false;
    if(!active_.ssid[0]) return true; // Same checked deletion notification is idempotent.
    if(!inSession && session_.phase()!=SessionPhase::Idle && session_.phase()!=SessionPhase::Failed) return false;
    if(!change_.forgetCompletedCredentials(name)) return false;
    active_={}; scanBeforeNext_=true;
    if(inSession) return true; // Erase recovery credentials without changing actual link readiness.
    if(!change_.disconnect(now)) return false;
    session_.invalidateContext(); link_=0; owner_=Owner::Manual; retry_=false;
    return true;
}
bool NetworkRuntime::begin(const WifiProfile& profile,Owner owner,const WifiProfile& previous,std::uint32_t now,SettingsSavePolicy policy) {
    if (!change_.begin(profile,previous,now,policy)) return false;
    session_.invalidateContext(); link_ = 0; owner_ = owner;
    return true;
}
void NetworkRuntime::pause(bool value) {
    if (paused_ == value) return;
    paused_ = value;
    if (value) {
        if (owner_ == Owner::Automatic) change_.cancel();
        if (scanRequest_) scan_.cancel(scanRequest_);
    } else retry_ = true;
}
void NetworkRuntime::retry() { retry_ = true; }
bool NetworkRuntime::choose(const WifiProfile& profile,std::uint32_t now,SettingsSavePolicy policy) {
    if (!wifiProfileValid(profile) || owner_ != Owner::None || scanRequest_
        || (session_.phase() != SessionPhase::Idle && session_.phase() != SessionPhase::Failed)) return false;
    if (!begin(profile,Owner::Manual,active_,now,policy)) return false;
    paused_ = true; retry_ = false;
    return true;
}
void NetworkRuntime::cancelChange() { if (owner_ == Owner::Manual) change_.cancel(); }

void NetworkRuntime::synchronize(const StationObservation& observation) {
    if (owner_ != Owner::None || observation.attempt != change_.attempt()) return;
    const bool online = observation.phase == StationPhase::Online && observedSsid_[0]
        && std::memchr(observation.ssid,0,sizeof observation.ssid)
        && std::strcmp(observation.ssid,observedSsid_) == 0;
    if (online && home_.online() && link_ && link_ != observation.link) {
        home_.invalidate(); session_.invalidateContext();
    } else if (!online && home_.online()) session_.invalidateContext();
    home_.network(online);
    link_ = online ? observation.link : 0;
}

bool NetworkRuntime::scanOrder(const WifiScanSnapshot& result) {
    count_ = next_ = 0;
    if (!saved_.valid() || result.phase != WifiScanPhase::Ready
        || result.count > WifiScanCapacity || result.count > result.total) return false;
    if (result.knownComplete && (result.knownPresent & ~((1u<<scanNames_.count)-1u))) return false;
    for (unsigned i = 0; i < result.count; ++i)
        if (!std::memchr(result.entries[i].ssid,0,sizeof result.entries[i].ssid)) return false;
    bool detected[WifiProfiles::Capacity]{};
    for (unsigned i = 0; i < saved_.count; ++i) {
        if (std::strcmp(saved_.items[i].ssid,tried_) == 0) continue;
        for (unsigned j = 0; j < result.count; ++j)
            if (std::strcmp(saved_.items[i].ssid,result.entries[j].ssid) == 0) detected[i] = true;
        if(result.knownComplete)
            for(unsigned k=0;k<scanNames_.count;++k)
                if((result.knownPresent & (1u<<k)) && std::strcmp(saved_.items[i].ssid,scanNames_.ssids[k])==0)
                    detected[i]=true;
        if (detected[i]) order_[count_++] = static_cast<std::uint8_t>(i);
    }
    return true;
}

void NetworkRuntime::tick(const StationObservation& observation,std::uint32_t now) {
    change_.observe(observation,now);
    change_.tick(now);
    if (owner_ != Owner::None && change_.phase() == NetworkChangePhase::Idle) {
        const auto completed = owner_; owner_ = Owner::None;
        if (wifiProfileValid(change_.activeProfile())) {
            active_ = change_.activeProfile();
            std::memcpy(observedSsid_,active_.ssid,sizeof observedSsid_); scanBeforeNext_=false;
        } else if(change_.outcome()==NetworkChangeOutcome::Disconnected) observedSsid_[0]=0;
        if (completed == Owner::Manual) { stage_ = Stage::Waiting; cycleAt_ = now; retry_ = false; }
        else if (paused_) stage_ = Stage::Idle;
        else stage_ = change_.outcome() == NetworkChangeOutcome::Connected ? Stage::Waiting
            : stage_ == Stage::Preferred ? Stage::NeedScan : Stage::Saved;
    }
    synchronize(observation);
    if (scanRequest_) {
        if (paused_) scan_.cancel(scanRequest_);
        const auto result = scan_.observe(now);
        if (result.request != scanRequest_ || result.phase == WifiScanPhase::Pending || result.phase == WifiScanPhase::Idle)
            return;
        scanRequest_ = 0;
        if (paused_) stage_ = Stage::Idle;
        else {
            const bool valid=scanOrder(result);
            if(!valid && result.phase!=WifiScanPhase::Cancelled)failedScan_=result.request;
            stage_=valid?Stage::Saved:Stage::Waiting;
        }
    }
    if (home_.online()) { stage_ = Stage::Waiting; retry_ = false; return; }
    if (paused_ || owner_ != Owner::None) return;
    if (retry_) { retry_ = false; stage_ = Stage::Idle; }
    if (stage_ == Stage::Waiting) {
        if (now - cycleAt_ < 30000u) return;
        stage_ = Stage::Idle;
    }
    if (stage_ == Stage::Idle) {
        if (!saved_.valid()) return;
        if(scanBeforeNext_) {
            if(!saved_.count) return;
            cycleAt_=now; tried_[0]=0; stage_=Stage::NeedScan;
        }
    }
    if (stage_ == Stage::Idle) {
        const auto* preferred = wifiProfileValid(active_) ? &active_
            : saved_.count ? &saved_.items[saved_.preferred] : nullptr;
        if (!preferred) return;
        std::memcpy(tried_,preferred->ssid,sizeof tried_);
        cycleAt_ = now; stage_ = Stage::Preferred;
        if (!begin(*preferred,Owner::Automatic,{},now)) stage_ = Stage::NeedScan;
        return;
    }
    if (stage_ == Stage::NeedScan) {
        scanNames_ = {};
        if (!saved_.valid()) { stage_=Stage::Waiting; return; }
        scanNames_.count=saved_.count;
        for(unsigned i=0;i<saved_.count;++i)
            std::memcpy(scanNames_.ssids[i],saved_.items[i].ssid,sizeof scanNames_.ssids[i]);
        if (++scanSequence_ == 0) ++scanSequence_;
        if (scan_.start(scanSequence_,now,scanNames_)) { scanRequest_ = scanSequence_; stage_ = Stage::Scanning; }
        return;
    }
    if (stage_ == Stage::Saved) {
        while (saved_.valid() && next_ < count_) {
            const unsigned index = order_[next_++];
            if (index >= saved_.count || std::strcmp(saved_.items[index].ssid,tried_) == 0) continue;
            if (begin(saved_.items[index],Owner::Automatic,{},now)) return;
        }
        stage_ = Stage::Waiting;
    }
}
NetworkRuntimePhase NetworkRuntime::phase() const {
    if (home_.online()) return NetworkRuntimePhase::Online;
    if (owner_ == Owner::Manual) return NetworkRuntimePhase::Changing;
    if (paused_) return NetworkRuntimePhase::Paused;
    if (owner_ == Owner::Automatic) return NetworkRuntimePhase::Connecting;
    if (scanRequest_ || stage_ == Stage::NeedScan) return NetworkRuntimePhase::Scanning;
    return stage_ == Stage::Waiting ? NetworkRuntimePhase::Waiting : NetworkRuntimePhase::Offline;
}
} // namespace csos
