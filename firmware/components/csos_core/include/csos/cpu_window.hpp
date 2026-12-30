#pragma once
#include <cstdint>

namespace csos {
// Two-core utilization from ESP_TIMER and cumulative idle task runtime, in us.
class CpuWindow {
public:
    bool sample(std::uint64_t nowUs, std::uint64_t idle0, std::uint64_t idle1);
    int percent() const { return percent_; }
    int corePercent(unsigned core) const { return core<2?corePercent_[core]:-1; }
private:
    std::uint64_t clock_ = 0, idle0_ = 0, idle1_ = 0;
    bool initialized_ = false;
    int percent_ = -1;
    int corePercent_[2] = {-1,-1};
};
} // namespace csos
