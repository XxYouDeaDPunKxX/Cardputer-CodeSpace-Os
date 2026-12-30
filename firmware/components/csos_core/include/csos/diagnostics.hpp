#pragma once
#include "csos/session_state.hpp"
#include <array>

namespace csos {
struct ControlDiagnostic;
enum class DiagnosticArea : std::uint8_t {Session,Wifi,Storage,Cloud,Input,Boot,Count};
enum class DiagnosticSeverity : std::uint8_t {Notice,Warning,Error};
// Source cause taxonomy; these values are local diagnostics, not wire codes.
enum class DiagnosticFault : std::uint16_t {
    None,WifiLost,WifiAssociation,WifiRestore,WifiScan,
    StorageOpen,StorageRead,StorageWrite,StorageCommit,StorageVerify,
    CloudIdentity,CloudSubmit,CloudRequest,CloudAccess,
    InputSize,InputQueue,BootHud,BootVideo,BootQueue,BootWorker,BootAudio,
    StorageIo,CloudConfiguration,BootDesktopWorker,
};
enum class DiagnosticExit : std::uint16_t {
    None,User,Peer,Replaced,ServerClosed,ConnectionLost,ReceiveIdle,ReceiveQueue,
    ReceiveSlot,TransmitQueue,TransmitWrite,Receive,WebSocketProtocol,TransportOwner,
    TileSize,Protocol,Jpeg,Lossless,ReceiveTask,
    Display,DisplayLight,Memory,Authentication,PinRejected,Cleanup,SessionStart,
};
struct DiagnosticEvent {
    std::uint64_t order=0;
    std::uint32_t atMs=0;
    std::uint16_t code=0;
    DiagnosticArea area=DiagnosticArea::Session;
    DiagnosticSeverity severity=DiagnosticSeverity::Notice;
    std::int32_t detail=0;
    int http=0;
    std::int32_t nativeError=0;
    SessionToken identity{};
};
struct DiagnosticSnapshot {
    std::array<DiagnosticEvent,6> events{};
    unsigned count=0;
    std::uint64_t revision=0;
    bool notice=false;
};
const char* diagnosticAreaText(DiagnosticArea);
const char* diagnosticFaultText(DiagnosticFault);
const char* diagnosticExitText(DiagnosticExit);
DiagnosticSeverity diagnosticExitSeverity(DiagnosticExit);

// App-task only. One retained cause per source area, not an event-history ring.
class DiagnosticLog {
public:
    bool fault(DiagnosticArea,DiagnosticFault,std::int32_t detail,std::uint32_t now,SessionToken identity={},
               DiagnosticSeverity=DiagnosticSeverity::Error,bool preserveCause=false,bool notify=true);
    bool session(DiagnosticExit,std::uint32_t now,SessionToken identity={});
    bool control(const ControlDiagnostic&,std::uint32_t now);
    DiagnosticSnapshot snapshot() const;
    bool markRead(std::uint64_t displayedRevision);
private:
    bool retain(DiagnosticEvent,bool preserveCause,bool notify);
    std::array<DiagnosticEvent,6> retained_{};
    std::uint64_t revision_=0;
    bool notice_=false;
};
} // namespace csos
