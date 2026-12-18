#include "csos/wifi_setup_scan.hpp"
namespace csos {
void WifiSetupScan::tick(std::uint32_t now) {
    const auto result = scan_.observe(now);
    const auto wanted = setup_.page() == WifiSetupPage::Scanning ? setup_.scanRequest() : 0;
    if (active_) {
        if (wanted != active_) scan_.cancel(active_);
        if (result.request != active_ || result.phase == WifiScanPhase::Pending || result.phase == WifiScanPhase::Idle)
            return;
        if (wanted == active_) {
            const bool valid = setup_.scanned(active_, result.entries, result.count, result.total,
                                              result.phase == WifiScanPhase::Ready);
            if (!valid) setup_.scanned(active_, nullptr, 0, 0, false);
        }
        active_ = 0;
    }
    if (setup_.page() == WifiSetupPage::Scanning && scan_.start(wanted, now)) active_ = wanted;
}
} // namespace csos
