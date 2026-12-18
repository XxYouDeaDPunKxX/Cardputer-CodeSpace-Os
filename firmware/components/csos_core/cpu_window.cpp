#include "csos/cpu_window.hpp"
#include <limits>

namespace csos {
bool CpuWindow::sample(std::uint64_t now, std::uint64_t first, std::uint64_t second) {
    const bool ordered = initialized_ && now > clock_ && first >= idle0_ && second >= idle1_;
    const auto elapsed = now - clock_, delta0 = first - idle0_, delta1 = second - idle1_;
    clock_ = now; idle0_ = first; idle1_ = second; initialized_ = true; percent_ = -1;
    corePercent_[0]=corePercent_[1]=-1;
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();
    if (!ordered || elapsed > max / 2 || delta0 > max - delta1) return false;
    const auto capacity = elapsed * 2, idle = delta0 + delta1;
    // Preserve the source's tolerance for the two non-atomic idle queries.
    if (idle > capacity && idle - capacity > 200) return false;
    const auto used = idle >= capacity ? 0 : capacity - idle;
    if (used > (max - capacity / 2) / 100) return false;
    percent_ = static_cast<int>((used * 100 + capacity / 2) / capacity);
    const std::uint64_t deltas[]{delta0,delta1};
    for(unsigned core=0;core<2;++core) {
        // The sequential idle queries have the same source200us tolerance.
        if(deltas[core]>elapsed && deltas[core]-elapsed>200)continue;
        const auto busy=deltas[core]>=elapsed?0:elapsed-deltas[core];
        corePercent_[core]=static_cast<int>((busy*100+elapsed/2)/elapsed);
    }
    return true;
}
} // namespace csos
