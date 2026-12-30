#pragma once
#include <cstddef>
#include <cstdint>
#include "csos/wifi_settings.hpp"

namespace csos {
constexpr unsigned WifiScanCapacity = 10;
struct WifiScanEntry { char ssid[33]{}; std::int16_t rssi = 0; bool open = false; };
struct WifiScanKnown {
    char ssids[WifiProfiles::Capacity][33]{};
    unsigned count = 0;
};
enum class WifiScanPhase : std::uint8_t { Idle, Pending, Ready, Failed, Cancelled };
struct WifiScanSnapshot {
    std::uint32_t request = 0;
    WifiScanPhase phase = WifiScanPhase::Idle;
    std::uint16_t count = 0, total = 0;
    WifiScanEntry entries[WifiScanCapacity]{};
    std::int32_t error = 0, cleanupError = 0;
    // Exact presence among ALL collected APs, in the request's name order.
    // The copied ten-record window alone cannot establish absence.
    std::uint8_t knownPresent = 0;
    bool knownComplete = false;
};
class WifiScanPort {
public:
    virtual ~WifiScanPort() = default;
    // false means not accepted (invalid request or owner busy); no new work.
    virtual bool start(std::uint32_t request, std::uint32_t now, const WifiScanKnown& known = {}) = 0;
    virtual void cancel(std::uint32_t request) = 0;
    virtual WifiScanSnapshot observe(std::uint32_t now) = 0;
};
} // namespace csos
