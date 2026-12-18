#pragma once
#include "csos/network_change.hpp"
#include "csos/wifi_scan.hpp"

namespace csos {
enum class WifiStationOperation : std::uint8_t { None, Initialize, Stop, Configure, Start, Connect, Observe, Cleanup };
struct WifiStationDiagnostic {
    WifiStationOperation operation = WifiStationOperation::None;
    std::int32_t error = 0;
    std::uint16_t disconnectReason = 0;
};
// Application-task owner only. Initialize explicitly; obtaining the port does
// not start or initialize the radio. Poll processes deferred native work.
bool initializeWifiStation();
StationPort& wifiStation();
WifiScanPort& wifiScan();
StationObservation wifiStationObservation();
WifiStationDiagnostic wifiStationDiagnostic();
} // namespace csos
