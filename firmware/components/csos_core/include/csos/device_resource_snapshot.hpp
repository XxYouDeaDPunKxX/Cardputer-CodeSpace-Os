#pragma once
#include <cstddef>
#include <cstdint>
namespace csos {
struct DeviceResourceSnapshot {
    bool available = false, detailedAvailable = false, chipTemperatureValid = false;
    std::uint64_t sampledUs = 0, detailedUs = 0, temperatureUs = 0;
    int cpuPercent = -1;
    int cpuCore0Percent = -1,cpuCore1Percent = -1;
    std::size_t freeInternalBytes = 0, minimumInternalBytes = 0, largestInternalBytes = 0;
    std::size_t mainStackFreeBytes = 0;
    int resetReason = 0;
    float chipCelsius = 0;
    std::int32_t temperatureError = 0;
};
} // namespace csos
