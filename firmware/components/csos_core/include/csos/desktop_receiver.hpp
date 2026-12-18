#pragma once
#include "csos/desktop_protocol.hpp"
namespace csos {
struct DesktopImageLease {
    std::uint8_t* bytes=nullptr;
    std::size_t capacity=0;
    std::uint32_t session=0,ticket=0;
    std::uint8_t slot=0;
};
enum class DesktopTransferResult : std::uint8_t { Accepted,Busy,Fault };
class DesktopReceivePort {
public:
    virtual ~DesktopReceivePort()=default;
    virtual DesktopTransferResult reserve(const DesktopImageRecord&,DesktopImageLease&)=0;
    // Accepted transfers ownership; Busy/Fault retains it with the producer.
    virtual DesktopTransferResult publishImage(const DesktopRecordHeader&,const DesktopImageRecord&,const DesktopImageLease&)=0;
    // Copy complete bytes before returning Accepted. Never retain this pointer.
    virtual DesktopTransferResult publishSmall(const DesktopRecordHeader&,const std::uint8_t*,std::size_t)=0;
    virtual bool discard(const DesktopImageLease&)=0;
};
enum class DesktopReceiveStatus : std::uint8_t { NeedData,Backpressure,Ended,Failed };
enum class DesktopReceiveFault : std::uint8_t { None,Protocol,Truncated,BackpressureTimeout,Sink,Cleanup,Cancelled };
struct DesktopReceiveProgress {
    std::size_t consumed=0;
    DesktopReceiveStatus status=DesktopReceiveStatus::NeedData;
    DesktopReceiveFault fault=DesktopReceiveFault::None;
};
// Sole protocol-worker owner. No ACK/presentation or hidden network I/O. Caller
// retains any unconsumed bytes and services essential TX before the next tick.
// Call cancel/end before teardown; destructor never releases uncertain storage.
class DesktopReceiver {
public:
    DesktopReceiver(DesktopRecordContext context,DesktopReceivePort& port):context_(context),port_(port) {}
    DesktopReceiver(const DesktopReceiver&)=delete;
    DesktopReceiver& operator=(const DesktopReceiver&)=delete;
    DesktopReceiveProgress push(const std::uint8_t*,std::size_t,std::uint32_t now);
    DesktopReceiveProgress tick(std::uint32_t now) { return push(nullptr,0,now); }
    DesktopReceiveProgress end(std::uint32_t now);
    DesktopReceiveProgress cancel();
private:
    enum class Phase : std::uint8_t { Header,Metadata,Reserve,Image,Small,Publish };
    DesktopReceiveProgress fail(DesktopReceiveFault,std::size_t consumed=0);
    DesktopReceiveProgress wait(std::uint32_t now,std::size_t consumed);
    DesktopRecordContext context_;
    DesktopReceivePort& port_;
    std::array<std::uint8_t,8> headerBytes_{};
    std::array<std::uint8_t,421> small_{};
    DesktopRecordHeader header_{};
    DesktopImageRecord image_{};
    DesktopImageLease lease_{};
    std::size_t filled_=0;
    std::uint32_t blockedAt_=0;
    Phase phase_=Phase::Header;
    DesktopReceiveFault fault_=DesktopReceiveFault::None;
    bool blocked_=false,eof_=false;
};
} // namespace csos
