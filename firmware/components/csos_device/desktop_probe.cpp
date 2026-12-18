#include "csos/desktop_probe.hpp"
#include "csos/desktop_handshake.hpp"
#include "esp_err.h"
#include "sdkconfig.h"
namespace csos {
namespace {
bool current(const void* context) { return controlJobCurrent(*static_cast<const ControlJob*>(context)); }
bool fail(ControlResult& out,ControlFault fault,std::int32_t error=0) {
    out.ok=false; out.fault=fault; out.nativeError=error;
    out.manualRetry=fault==ControlFault::Protocol || fault==ControlFault::Configuration || fault==ControlFault::Cleanup;
    return false;
}
bool transportFailure(DesktopTransportSnapshot state,ControlResult& out) {
    out.http=state.httpStatus;
    switch(state.fault) {
    case DesktopTransportFault::Clock: return fail(out,ControlFault::Clock,state.nativeError);
    case DesktopTransportFault::Allocation: case DesktopTransportFault::Initialize:
        return fail(out,ControlFault::NoMemory,state.nativeError);
    case DesktopTransportFault::InvalidConfig: return fail(out,ControlFault::Configuration,state.nativeError);
    case DesktopTransportFault::Protocol: return fail(out,ControlFault::Protocol,state.nativeError);
    case DesktopTransportFault::Unauthorized:
        fail(out,ControlFault::ServiceUnauthorized,state.nativeError); out.authRejected=true; return false;
    case DesktopTransportFault::Forbidden:
        fail(out,ControlFault::ServiceForbidden,state.nativeError); out.authRejected=true; return false;
    case DesktopTransportFault::Tls: return fail(out,ControlFault::Tls,state.nativeError);
    case DesktopTransportFault::Cancelled: return fail(out,ControlFault::Cancelled,state.nativeError);
    case DesktopTransportFault::Timeout: return fail(out,ControlFault::TransportTimeout,ESP_ERR_TIMEOUT);
    case DesktopTransportFault::Cleanup: return fail(out,ControlFault::Cleanup,state.nativeError);
    default: return fail(out,ControlFault::Transport,state.nativeError);
    }
}
bool handshake(DesktopTransport& stream,const ControlJob& job,ControlResult& out) {
    const auto result=nativeDesktopHandshake(stream,{DesktopRole::Probe,0,job.request,job.access.desktopPin,current,&job});
    if(result.ok) return true;
    switch(result.fault) {
    case DesktopHandshakeFault::Transport: return transportFailure(result.transport,out);
    case DesktopHandshakeFault::Configuration: return fail(out,ControlFault::Configuration,result.nativeError);
    case DesktopHandshakeFault::Unavailable: return fail(out,ControlFault::DesktopUnavailable,result.nativeError);
    case DesktopHandshakeFault::PinRejected:
        fail(out,ControlFault::DesktopPinRejected,result.nativeError); out.authRejected=true; return false;
    case DesktopHandshakeFault::Cancelled: return fail(out,ControlFault::Cancelled,result.nativeError);
    case DesktopHandshakeFault::NoMemory: return fail(out,ControlFault::NoMemory,result.nativeError);
    case DesktopHandshakeFault::Timeout: return fail(out,ControlFault::TransportTimeout,result.nativeError);
    default: return fail(out,ControlFault::Protocol,result.nativeError);
    }
}
}
void nativeDesktopProbe(const ControlJob& job,ControlResult& result) {
    result={}; result.operation=job.operation; result.request=job.request; result.context=job.context;
    if(job.operation!=ControlOperation::Probe || !job.request || !job.access.hasServiceCredentials()
        || !job.access.hasDesktopCredentials() || !codespaceMatchesHost(job.access.name,CONFIG_CSOS_WSS_HOST)) {
        fail(result,ControlFault::Configuration); return;
    }
    if(!controlJobCurrent(job)) { fail(result,ControlFault::Cancelled); return; }
    auto& stream=nativeDesktopTransport(); const auto previous=stream.snapshot();
    const bool began=stream.begin(CONFIG_CSOS_WSS_HOST,job.access.serviceUser,job.access.servicePassword,current,&job,job.access.githubToken);
    const auto state=stream.snapshot();
    if(state.generation==previous.generation) {
        if(state.state==DesktopTransportState::Quarantined) transportFailure(state,result);
        else fail(result,ControlFault::Busy);
        return; // Never close another attempt when begin refused ownership.
    }
    const bool accepted=began?handshake(stream,job,result):transportFailure(state,result);
    if(!stream.close()) { fail(result,ControlFault::Cleanup,stream.snapshot().nativeError); return; }
    if(!controlJobCurrent(job)) { fail(result,ControlFault::Cancelled); return; }
    result.ok=accepted;
}
} // namespace csos
