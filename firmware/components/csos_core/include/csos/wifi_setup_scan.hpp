#pragma once
#include "csos/wifi_setup.hpp"

namespace csos {
class WifiSetupScan {
public:
    WifiSetupScan(WifiSetup& setup, WifiScanPort& scan) : setup_(setup), scan_(scan) {}
    void tick(std::uint32_t now);
private:
    WifiSetup& setup_;
    WifiScanPort& scan_;
    std::uint32_t active_ = 0;
};
} // namespace csos
