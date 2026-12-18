#pragma once
#include "csos/desktop_protocol.hpp"
#include "csos/desktop_transport.hpp"
namespace csos {
struct DesktopHandshakeRequest {
    DesktopRole role=DesktopRole::Probe;
    std::uint32_t requestedCapabilities=0,attempt=0;
    const char* pin=nullptr;
    DesktopTransportProgress current=nullptr;
    const void* context=nullptr;
};
enum class DesktopHandshakeFault : std::uint8_t { None,Configuration,Protocol,Unavailable,PinRejected,Cancelled,NoMemory,Timeout,Transport };
struct DesktopHandshakeResult {
    bool ok=false;
    DesktopHandshakeFault fault=DesktopHandshakeFault::None;
    DesktopAcceptance acceptance{};
    std::uint32_t session=0;
    DesktopTransportSnapshot transport{};
    std::int32_t nativeError=0;
};
// Opening protocol worker only. Does not open/close, transfer stream ownership,
// start producers or claim first image/input/presence. Caller checks cleanup.
DesktopHandshakeResult nativeDesktopHandshake(DesktopTransport&,const DesktopHandshakeRequest&);
} // namespace csos
