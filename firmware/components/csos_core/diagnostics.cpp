#include "csos/diagnostics.hpp"
#include "csos/control_runtime.hpp"
#include <algorithm>

namespace csos {
namespace {
DiagnosticArea faultArea(DiagnosticFault code) {
    if(code==DiagnosticFault::StorageIo)return DiagnosticArea::Storage;
    if(code==DiagnosticFault::CloudConfiguration)return DiagnosticArea::Cloud;
    if(code==DiagnosticFault::BootDesktopWorker)return DiagnosticArea::Boot;
    if(code>=DiagnosticFault::WifiLost && code<=DiagnosticFault::WifiScan)return DiagnosticArea::Wifi;
    if(code>=DiagnosticFault::StorageOpen && code<=DiagnosticFault::StorageVerify)return DiagnosticArea::Storage;
    if(code>=DiagnosticFault::CloudIdentity && code<=DiagnosticFault::CloudAccess)return DiagnosticArea::Cloud;
    if(code>=DiagnosticFault::InputSize && code<=DiagnosticFault::InputQueue)return DiagnosticArea::Input;
    if(code>=DiagnosticFault::BootHud && code<=DiagnosticFault::BootAudio)return DiagnosticArea::Boot;
    return DiagnosticArea::Count;
}
}
bool DiagnosticLog::retain(DiagnosticEvent event,bool preserve,bool notify) {
    auto& previous=retained_[static_cast<unsigned>(event.area)];
    if(previous.code && (preserve || previous.severity>event.severity))return false;
    event.order=++revision_;previous=event;notice_=notice_ || notify;return true;
}
bool DiagnosticLog::fault(DiagnosticArea area,DiagnosticFault code,std::int32_t detail,std::uint32_t now,
                          SessionToken identity,DiagnosticSeverity severity,bool preserve,bool notify) {
    if(area==DiagnosticArea::Session || area>=DiagnosticArea::Count || faultArea(code)!=area || severity>DiagnosticSeverity::Error)return false;
    DiagnosticEvent event;event.atMs=now;event.code=static_cast<std::uint16_t>(code);event.area=area;
    event.severity=severity;event.detail=detail;event.identity=identity;
    return retain(event,preserve || area==DiagnosticArea::Boot,notify);
}
bool DiagnosticLog::session(DiagnosticExit exit,std::uint32_t now,SessionToken identity) {
    if(exit==DiagnosticExit::None || exit>DiagnosticExit::SessionStart)return false;
    const auto severity=diagnosticExitSeverity(exit);
    if(severity==DiagnosticSeverity::Notice)return false;
    DiagnosticEvent event;event.atMs=now;event.code=static_cast<std::uint16_t>(exit);
    event.severity=severity;event.identity=identity;
    return retain(event,false,true);
}
bool DiagnosticLog::control(const ControlDiagnostic& result,std::uint32_t now) {
    if(!result.serial || result.fault==ControlFault::None || result.fault>ControlFault::TransportTimeout || result.operation>ControlOperation::Probe)return false;
    DiagnosticEvent event;event.area=DiagnosticArea::Cloud;event.severity=DiagnosticSeverity::Error;event.atMs=now;
    event.code=static_cast<std::uint16_t>(result.fault==ControlFault::Configuration?DiagnosticFault::CloudConfiguration:
        result.fault==ControlFault::SubmitFailed?DiagnosticFault::CloudSubmit:
        result.operation==ControlOperation::Probe?DiagnosticFault::CloudAccess:DiagnosticFault::CloudRequest);
    event.detail=static_cast<std::int32_t>(result.fault);event.http=result.http;event.nativeError=result.nativeError;
    event.identity={result.context,result.request};return retain(event,false,true);
}
DiagnosticSnapshot DiagnosticLog::snapshot() const {
    DiagnosticSnapshot out;out.revision=revision_;out.notice=notice_;
    for(const auto& event:retained_)if(event.code)out.events[out.count++]=event;
    // Keep the exact populated range. GCC's optimized std::sort diagnoses its
    // internal16-element insertion path against this six-element array.
    const auto end=out.events.begin()+out.count;
    std::partial_sort(out.events.begin(),end,end,[](const auto& a,const auto& b){return a.order>b.order;});
    return out;
}
bool DiagnosticLog::markRead(std::uint64_t displayed) {
    if(!displayed || displayed!=revision_)return false;
    notice_=false;return true;
}
const char* diagnosticAreaText(DiagnosticArea area) {
    switch(area) {
    case DiagnosticArea::Session:return "Session";case DiagnosticArea::Wifi:return "Wi-Fi";
    case DiagnosticArea::Storage:return "Settings storage";case DiagnosticArea::Cloud:return "Cloud";
    case DiagnosticArea::Input:return "Input";case DiagnosticArea::Boot:return "Boot";
    default:return "";
    }
}
const char* diagnosticFaultText(DiagnosticFault code) {
    switch(code) {
    case DiagnosticFault::WifiLost:return "Connection lost";
    case DiagnosticFault::WifiAssociation:return "Association failed";
    case DiagnosticFault::WifiRestore:return "Network restore failed";
    case DiagnosticFault::WifiScan:return "Network scan failed";
    case DiagnosticFault::StorageOpen:return "Archive open failed";
    case DiagnosticFault::StorageRead:return "Invalid archive read";
    case DiagnosticFault::StorageIo:return "Archive I/O failed";
    case DiagnosticFault::StorageWrite:return "Write failed";
    case DiagnosticFault::StorageCommit:return "Commit failed";
    case DiagnosticFault::StorageVerify:return "Save verification failed";
    case DiagnosticFault::CloudIdentity:return "Name differs from WSS";
    case DiagnosticFault::CloudConfiguration:return "Access configuration invalid";
    case DiagnosticFault::CloudSubmit:return "Operation not queued";
    case DiagnosticFault::CloudRequest:return "Remote operation failed";
    case DiagnosticFault::CloudAccess:return "Desktop access failed";
    case DiagnosticFault::InputSize:return "Command too large";
    case DiagnosticFault::InputQueue:return "Command not queued";
    case DiagnosticFault::BootHud:return "Not enough HUD memory";
    case DiagnosticFault::BootVideo:return "Not enough video memory";
    case DiagnosticFault::BootQueue:return "Video queue not created";
    case DiagnosticFault::BootWorker:return "Control worker unavailable";
    case DiagnosticFault::BootDesktopWorker:return "Desktop worker unavailable";
    case DiagnosticFault::BootAudio:return "Not enough audio memory";
    default:return "";
    }
}
const char* diagnosticExitText(DiagnosticExit exit) {
    switch(exit) {
    case DiagnosticExit::User:return "Disconnect requested";
    case DiagnosticExit::Peer:return "Disconnected by the PC";
    case DiagnosticExit::Replaced:return "Another client took over";
    case DiagnosticExit::ServerClosed:return "Server closed session";
    case DiagnosticExit::ConnectionLost:return "Connection lost";
    case DiagnosticExit::ReceiveIdle:return "Server stopped responding";
    case DiagnosticExit::ReceiveQueue:return "Video queue full";
    case DiagnosticExit::ReceiveSlot:return "Video slot wait expired";
    case DiagnosticExit::TransmitQueue:return "Send queue full";
    case DiagnosticExit::TransmitWrite:return "WebSocket send failed";
    case DiagnosticExit::Receive:return "WebSocket block rejected";
    case DiagnosticExit::WebSocketProtocol:return "Invalid WebSocket message";
    case DiagnosticExit::TransportOwner:return "WebSocket access outside owner";
    case DiagnosticExit::TileSize:return "Tile too big";
    case DiagnosticExit::Protocol:return "Protocol error";
    case DiagnosticExit::Jpeg:return "JPEG decode failed";
    case DiagnosticExit::Lossless:return "Lossless video decode failed";
    case DiagnosticExit::ReceiveTask:return "RX task allocation failed";
    case DiagnosticExit::Display:return "Display operation failed";
    case DiagnosticExit::DisplayLight:return "Display light control failed";
    case DiagnosticExit::Memory:return "Not enough session memory";
    case DiagnosticExit::Authentication:return "Desktop authentication failed";
    case DiagnosticExit::PinRejected:return "Desktop PIN rejected";
    case DiagnosticExit::Cleanup:return "Session cleanup unverified";
    case DiagnosticExit::SessionStart:return "Desktop session unavailable";
    default:return "";
    }
}
DiagnosticSeverity diagnosticExitSeverity(DiagnosticExit exit) {
    if(exit==DiagnosticExit::None || exit==DiagnosticExit::User || exit==DiagnosticExit::Peer || exit==DiagnosticExit::Replaced || exit>DiagnosticExit::SessionStart)return DiagnosticSeverity::Notice;
    if(exit==DiagnosticExit::ServerClosed || exit==DiagnosticExit::ConnectionLost)return DiagnosticSeverity::Warning;
    return DiagnosticSeverity::Error;
}
} // namespace csos
