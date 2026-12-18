#include "csos/control_runtime.hpp"
#include <algorithm>
#include <cstring>
namespace csos {
void ControlRuntime::record(ControlOperation operation,std::uint32_t request,std::uint32_t context,ControlFault fault,int http,std::int32_t nativeError) {
    diagnostic_={diagnostic_.serial+1,request,context,operation,fault,http,nativeError};
}
bool ControlRuntime::canOfferStop() const {
    return home_.online() && home_.host()==HostPhase::Running && !home_.lifecyclePending()
        && githubConfigured() && !githubBlocked_ && !stopQueued_;
}
bool ControlRuntime::queueStop(std::uint32_t,const char* network,std::uint32_t confirmationContext,SessionToken session) {
    if(!canOfferStop() || confirmationContext!=home_.context() || !network || !network[0]
        || ((session.context==0)!=(session.attempt==0))) return false;
    unsigned length=0; while(length<sizeof stopNetwork_ && network[length]) ++length;
    if(length==sizeof stopNetwork_) return false;
    std::memset(stopNetwork_,0,sizeof stopNetwork_); std::memcpy(stopNetwork_,network,length);
    stopSession_=session; stopContext_=confirmationContext; stopStatusRequest_=0;
    stopQueued_=true; stopReleased_=!session.context; stopVerified_=false;submitBlocked_=false;return true;
}
bool ControlRuntime::sessionReleased(SessionToken ended) {
    if(!stopQueued_ || !stopSession_.context || ended.context!=stopSession_.context || ended.attempt!=stopSession_.attempt) return false;
    stopReleased_=true; return true;
}
bool ControlRuntime::githubConfigured() const {
    return access_.hasGithubCredentials() && codespaceMatchesHost(access_.name,host_);
}
bool ControlRuntime::probeConfigured() const {
    return host_ && host_[0] && access_.hasServiceCredentials() && access_.hasDesktopCredentials();
}
bool ControlRuntime::retryReady(std::uint32_t now) const { return !retryDelay_ || now-retryAt_>=retryDelay_; }
void ControlRuntime::retry(std::uint32_t now) {
    submitBlocked_=false;
    if(retryReady(now)) { githubBlocked_=false; githubChecked_=false; }
    probeBlocked_=false; probeChecked_=false;
}
bool ControlRuntime::request(ControlOperation operation,std::uint32_t now,const char* network,bool confirmed) {
    fault_=ControlFault::None;
    if(!home_.online()) { fault_=ControlFault::Offline; return false; }
    if(paused_ || inSession_) { fault_=ControlFault::Paused; return false; }
    if(busy_) { fault_=ControlFault::Busy; return false; }
    const bool probe=operation==ControlOperation::Probe;
    if(operation!=ControlOperation::Status && operation!=ControlOperation::Start && operation!=ControlOperation::Stop && !probe) {
        fault_=ControlFault::Unsupported; return false;
    }
    if(probe?!probeConfigured():!githubConfigured()) {
        fault_=ControlFault::Configuration;record(operation,0,home_.context(),fault_);return false;
    }
    if(!probe && !retryReady(now)) { fault_=ControlFault::RateLimited; return false; }
    if((probe && probeBlocked_) || (!probe && githubBlocked_)) { fault_=ControlFault::NotAllowed; return false; }
    auto staged=home_;
    if((operation==ControlOperation::Start && !staged.requestStart(now)) ||
        (operation==ControlOperation::Stop && (!confirmed || !network || !network[0] || !staged.requestStop(now,true)))) {
        fault_=ControlFault::NotAllowed; return false;
    }
    ControlJob job; job.operation=operation; job.context=staged.context(); job.access=access_; job.hostObservedAt=home_.hostObservedAt();
    if(network) {
        unsigned length=0; while(length<sizeof job.network && network[length]) ++length;
        if(length==sizeof job.network) { fault_=ControlFault::Configuration; return false; }
        std::memcpy(job.network,network,length);
    }
    if(++sequence_==0) ++sequence_;
    job.request=sequence_;
    if(!port_.submit(job)) {
        fault_=ControlFault::SubmitFailed;submitBlocked_=true;submitFailedAt_=now;
        record(operation,job.request,job.context,fault_);return false;
    }
    submitBlocked_=false;
    home_=staged; context_=home_.context(); active_=operation; request_=job.request; jobContext_=job.context; busy_=true;
    if(operation==ControlOperation::Status) { githubAt_=now; githubChecked_=true; }
    else if(probe) { probeAt_=now; probeChecked_=true; }
    else { lifecycleAt_=now; probeChecked_=false; }
    return true;
}
void ControlRuntime::rate(const ControlResult& result,std::uint32_t now) {
    if(result.http==429 || (result.http==403 && result.rateLimited)) {
        const auto fallback=60000u<<std::min(rateAttempts_,4u);
        if(rateAttempts_<4) ++rateAttempts_;
        retryDelay_=std::max<std::uint32_t>(fallback,std::min<std::uint32_t>(result.retryAfterMs,0x7fffffffu)); retryAt_=now;
    } else if((result.http>=200 && result.http<300) || (result.http==403 && retryReady(now))) {
        retryDelay_=0; rateAttempts_=0;
    }
}
void ControlRuntime::complete(const ControlResult& result,std::uint32_t now) {
    if(!busy_ || result.request!=request_ || result.context!=jobContext_ || result.operation!=active_) return;
    busy_=false;
    if(active_!=ControlOperation::Probe) rate(result,now);
    if(result.context!=home_.context() || !home_.online()) return;
    fault_=result.ok?ControlFault::None:result.fault!=ControlFault::None?result.fault:ControlFault::OperationFailed;
    record(result.operation,result.request,result.context,fault_,result.http,result.nativeError);
    if(active_==ControlOperation::Status) {
        home_.observeHost(result.ok?result.host:HostPhase::Unknown,now,result.context);
        githubBlocked_=result.http==401 || result.authRejected;
        if(stopQueued_ && result.request==stopStatusRequest_) {
            stopVerified_=result.ok && result.host==HostPhase::Running;
            if(!stopVerified_) stopQueued_=false;
        }
    } else if(active_==ControlOperation::Probe) {
        home_.observeDesktop(result.ok?DesktopPhase::Ready:result.authRejected?DesktopPhase::AccessRejected:DesktopPhase::Unavailable,now,result.context);
        probeBlocked_=result.authRejected || result.manualRetry;
    } else {
        home_.observeHost(HostPhase::Unknown,now,result.context); githubChecked_=false;
        if((result.http>=400 && result.http<500) || (!result.ok && result.http==0)) home_.requestFailed(result.context);
    }
}
void ControlRuntime::tick(std::uint32_t now,bool paused,bool inSession) {
    paused_=paused; inSession_=inSession;
    if(context_!=home_.context()) {
        if(stopQueued_ && stopContext_!=home_.context()) stopQueued_=false;
        context_=home_.context(); githubChecked_=probeChecked_=false; githubBlocked_=probeBlocked_=false;
        submitBlocked_=false;
    }
    ControlResult result; if(port_.poll(result)) complete(result,now);
    if(!busy_ && home_.lifecyclePending() && now-lifecycleAt_>=30000u) {
        record(active_,request_,home_.context(),ControlFault::LifecycleTimeout);
        home_.invalidate(); context_=home_.context(); githubChecked_=probeChecked_=false; fault_=ControlFault::LifecycleTimeout;
    }
    if(busy_ || paused_ || inSession_ || !home_.online()) return;
    // Refusal by the one worker follows the existing automatic check cadence.
    // Explicit retry/context changes remain separate from API rate deadlines.
    if(submitBlocked_ && now-submitFailedAt_<=15000u)return;
    if(stopQueued_) {
        if(!stopReleased_) return;
        if(stopVerified_) {
            stopQueued_=false;
            request(ControlOperation::Stop,now,stopNetwork_,true);
        } else if(!stopStatusRequest_ && request(ControlOperation::Status,now,"")) stopStatusRequest_=request_;
        return;
    }
    const bool githubDue=githubConfigured() && !githubBlocked_ && retryReady(now) && (!githubChecked_ || now-githubAt_>15000u);
    const bool probeDue=probeConfigured() && !home_.lifecyclePending() && !probeBlocked_ &&
        (!probeChecked_ || now-probeAt_>15000u) && (!githubConfigured() || home_.host()!=HostPhase::Stopped);
    if(probeDue && !home_.canConnect(now) && (!githubDue || githubChecked_)) request(ControlOperation::Probe,now,"");
    else if(githubDue) request(ControlOperation::Status,now,"");
    else if(probeDue) request(ControlOperation::Probe,now,"");
}
} // namespace csos
