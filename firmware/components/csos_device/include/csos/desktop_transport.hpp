#pragma once
#include <cstddef>
#include <cstdint>
namespace csos {
enum class DesktopTransportState { Idle, Connecting, Connected, Closed, Failed, Quarantined };
enum class DesktopTransportFault {
    None, InvalidConfig, Clock, Allocation, Initialize, Register, Start,
    Protocol, Backpressure, Write, Unauthorized, Forbidden, Tls, Network,
    Cancelled, Timeout, Cleanup
};
struct DesktopTransportSnapshot {
    DesktopTransportState state=DesktopTransportState::Idle;
    DesktopTransportFault fault=DesktopTransportFault::None;
    std::uint32_t generation=0;
    std::int32_t nativeError=0;
    int httpStatus=0;
};
using DesktopTransportProgress=bool (*)(const void*);
// One firmware-lifetime byte stream, shared sequentially by probe and session.
// begin/read/write/close belong to the opening protocol worker. begin starts
// asynchronous WSS after clock synchronization; Connected is transport-only.
// snapshot/cancel are nonblocking and may be used by the local owner.
// Optional progress is checked on the opening worker during clock/startup,
// including a cancellation that happened before this owner acquired the stream.
class DesktopTransport {
public:
    bool begin(const char* host,const char* user,const char* password,
        DesktopTransportProgress progress=nullptr,const void* context=nullptr,
        const char* githubToken=nullptr);
    DesktopTransportSnapshot snapshot() const;
    std::size_t read(std::uint8_t*,std::size_t capacity);
    bool write(const std::uint8_t*,std::size_t size,std::uint32_t timeoutMs);
    void cancel();
    bool close();
private:
    DesktopTransport()=default;
    DesktopTransport(const DesktopTransport&)=delete;
    DesktopTransport& operator=(const DesktopTransport&)=delete;
    friend DesktopTransport& nativeDesktopTransport();
};
DesktopTransport& nativeDesktopTransport();
} // namespace csos
