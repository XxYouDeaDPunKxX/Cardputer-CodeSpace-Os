#pragma once
#include <cstdint>

namespace csos {
enum class BleTrialPhase : std::uint8_t {
    Off,
    Starting,
    On,
    Scanning,
    Stopping,
    StartFailed,
    RestartRequired
};
enum class BleTrialCommand : std::uint8_t { Start, Scan, Stop };
struct BleTrialStatus {
    BleTrialPhase phase = BleTrialPhase::Off;
    std::uint32_t reports = 0;
    bool scanCompleted = false;
};
} // namespace csos
