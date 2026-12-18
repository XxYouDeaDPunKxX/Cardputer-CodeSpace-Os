#pragma once
#include "csos/desktop_protocol.hpp"
namespace csos {
enum class DesktopUplinkResult : std::uint8_t { Queued,Busy,Invalid,Fault };
// Single serialized owner; native adapter supplies synchronization/lifetime.
// Copies records. No I/O, allocation, input state or audio activation here.
class DesktopUplink {
public:
    static constexpr std::size_t MaxBatchBytes=1400;
    explicit DesktopUplink(DesktopRecordContext context):context_(context) {}
    DesktopUplink(const DesktopUplink&)=delete;
    DesktopUplink& operator=(const DesktopUplink&)=delete;
    DesktopUplinkResult enqueue(const DesktopRecordHeader&,const std::uint8_t*,std::size_t,std::uint32_t now);
    std::size_t batch(std::uint8_t*,std::size_t capacity,std::uint32_t now);
    void clearMicrophone() { micHead_=micCount_=0; }
    bool failed() const { return failed_; }
private:
    struct Packet { std::array<std::uint8_t,64> bytes{}; std::uint8_t size=0; };
    struct Microphone { std::array<std::uint8_t,136> bytes{}; std::uint32_t at=0; };
    DesktopRecordContext context_;
    std::array<Packet,16> controls_{};
    std::array<Microphone,4> microphone_{};
    unsigned controlHead_=0,controlCount_=0,micHead_=0,micCount_=0;
    bool failed_=false;
};
} // namespace csos
