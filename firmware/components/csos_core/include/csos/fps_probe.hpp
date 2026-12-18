#pragma once
#include <cstddef>
#include <cstdint>
namespace csos {
enum class FpsEvent : std::uint8_t {Sample,Select,Exit};
using FpsWrite=bool(*)(const char*,std::size_t);
// Developer probe, one app-task writer. Count only completed/ACK-queued frames;
// successful output means copied by the sink, never evidence of host capture.
class FpsProbe {
public:
    void select(std::uint32_t now,std::uint8_t cap) {selectedAt_=lastAt_=now;lastTotal_=total_;cap_=cap;++sequence_;}
    void frame() {++total_;}
    bool report(FpsEvent,std::uint32_t now,FpsWrite);
private:
    std::uint32_t selectedAt_=0,lastAt_=0,total_=0,lastTotal_=0,sequence_=0;
    std::uint8_t cap_=255;
};
} // namespace csos
