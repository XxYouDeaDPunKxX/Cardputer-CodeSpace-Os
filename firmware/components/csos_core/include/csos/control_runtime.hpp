#pragma once
#include "csos/access_settings.hpp"
#include "csos/home_state.hpp"
#include "csos/session_state.hpp"
namespace csos {
enum class ControlOperation : std::uint8_t { Status,Start,Stop,Probe };
enum class ControlFault : std::uint8_t {
    None,Offline,Paused,Busy,Configuration,NotAllowed,RateLimited,SubmitFailed,
    OperationFailed,LifecycleTimeout,Clock,Transport,BadResponse,Unsupported,Cancelled,NoMemory,Cleanup,
    ServiceUnauthorized,ServiceForbidden,DesktopPinRejected,Tls,DesktopUnavailable,Protocol,TransportTimeout,
};
struct ControlJob {
    ControlOperation operation=ControlOperation::Status;
    std::uint32_t request=0,context=0;
    AccessSettings access{};
    char network[33]{};
    std::uint32_t hostObservedAt=0;
};
struct ControlResult {
    ControlOperation operation=ControlOperation::Status;
    std::uint32_t request=0,context=0;
    int http=0;
    HostPhase host=HostPhase::Unknown;
    bool ok=false,authRejected=false,manualRetry=false,rateLimited=false;
    std::uint32_t retryAfterMs=0;
    ControlFault fault=ControlFault::None;
    std::int32_t nativeError=0;
};
struct ControlDiagnostic {
    std::uint64_t serial=0;
    std::uint32_t request=0,context=0;
    ControlOperation operation=ControlOperation::Status;
    ControlFault fault=ControlFault::None;
    int http=0;
    std::int32_t nativeError=0;
};
class ControlPort {
public:
    virtual ~ControlPort()=default;
    // Copy or refuse without blocking. poll succeeds only after worker cleanup.
    virtual bool submit(const ControlJob&)=0;
    virtual bool poll(ControlResult&)=0;
};
// Application-task owner; call tick with current page/session ownership before
// dispatching input. The configured host string must outlive this controller.
class ControlRuntime {
public:
    ControlRuntime(HomeState& home,ControlPort& port,const AccessSettings& access,const char* host)
        :home_(home),port_(port),access_(access),host_(host),context_(home.context()) {}
    void tick(std::uint32_t now,bool paused,bool inSession);
    bool request(ControlOperation,std::uint32_t now,const char* network,bool confirmed=false);
    void retry(std::uint32_t now);
    bool canOfferStop() const;
    bool queueStop(std::uint32_t now,const char* network,std::uint32_t confirmationContext,SessionToken session={});
    bool sessionReleased(SessionToken);
    bool stopQueued() const { return stopQueued_; }
    bool busy() const { return busy_; }
    ControlFault lastFault() const { return fault_; }
    ControlDiagnostic diagnostic() const {return diagnostic_;}
    bool githubBlocked() const { return githubBlocked_; }
    bool probeBlocked() const { return probeBlocked_; }
private:
    bool githubConfigured() const;
    bool probeConfigured() const;
    bool retryReady(std::uint32_t now) const;
    void rate(const ControlResult&,std::uint32_t now);
    void complete(const ControlResult&,std::uint32_t now);
    void record(ControlOperation,std::uint32_t request,std::uint32_t context,ControlFault,int http=0,std::int32_t nativeError=0);
    HomeState& home_;
    ControlPort& port_;
    const AccessSettings& access_;
    const char* host_;
    ControlOperation active_=ControlOperation::Status;
    std::uint32_t sequence_=0,request_=0,jobContext_=0,context_=0;
    std::uint32_t githubAt_=0,probeAt_=0,lifecycleAt_=0,retryAt_=0,retryDelay_=0;
    std::uint32_t submitFailedAt_=0;
    unsigned rateAttempts_=0;
    ControlFault fault_=ControlFault::None;
    ControlDiagnostic diagnostic_{};
    bool busy_=false,paused_=false,inSession_=false,githubChecked_=false,probeChecked_=false;
    bool submitBlocked_=false;
    bool githubBlocked_=false,probeBlocked_=false;
    bool stopQueued_=false,stopReleased_=false,stopVerified_=false;
    SessionToken stopSession_{};
    std::uint32_t stopContext_=0,stopStatusRequest_=0;
    char stopNetwork_[33]{};
};
} // namespace csos
