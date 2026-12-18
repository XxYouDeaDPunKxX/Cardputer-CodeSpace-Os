#pragma once
#include "csos/access_settings.hpp"
#include "csos/session_state.hpp"
#include "csos/desktop_handshake.hpp"
#include "csos/desktop_outbox.hpp"
#include "csos/desktop_receiver.hpp"
namespace csos {
struct DesktopSessionJob {
    SessionToken token{};
    std::uint32_t link=0,capabilities=DesktopJpeg|DesktopInput;
    AccessSettings access{};
};
enum class DesktopWorkerPhase : std::uint8_t { Idle,Connecting,Authenticating,Streaming,Closing,Released,Quarantined };
enum class DesktopSessionFault : std::uint8_t { None,Configuration,Busy,NoMemory,Transport,Authentication,Receive,ReceiveTimeout,Transmit,Peer,Cancelled,Cleanup };
struct DesktopSessionSnapshot {
    bool initialized=false;
    DesktopWorkerPhase phase=DesktopWorkerPhase::Idle;
    SessionToken token{};
    DesktopSessionFault fault=DesktopSessionFault::None;
    DesktopSessionFault firstFault=DesktopSessionFault::None;
    DesktopHandshakeFault handshake=DesktopHandshakeFault::None;
    DesktopReceiveFault receive=DesktopReceiveFault::None;
    std::uint8_t goodbye=255;
    DesktopTransportSnapshot transport{};
    DesktopTransportSnapshot transportCause{};
    DesktopAcceptance acceptance{};
    std::uint32_t session=0;
    DesktopOutboxToken outbox{};
    std::uint64_t receivedBytes=0;
    std::uint32_t receiveSampleAt=0;
    bool receiveSampled=false;
};
// Boot initialization, then application-task submit/observation/close barriers.
// Streaming is protocol handoff, never proof of first presented image/Active.
bool initializeDesktopSessionWorker();
void observeDesktopSession(SessionToken,bool online,std::uint32_t link);
bool submitDesktopSession(const DesktopSessionJob&);
DesktopSessionSnapshot desktopSessionSnapshot();
bool desktopSessionCurrent(SessionToken);
bool requestDesktopClose(SessionToken);
// Caller has stopped input/media producers, queued releases and fenced output.
bool finishDesktopClose(SessionToken);
// Consume proven native release before replacing it with another attempt.
bool acknowledgeDesktopRelease(SessionToken);
} // namespace csos
