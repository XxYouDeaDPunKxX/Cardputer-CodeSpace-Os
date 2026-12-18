#pragma once
#include "csos/ble_trial.hpp"

namespace csos {
// App-task requests and snapshots only. No controller SDK work on this path.
bool requestBleTrialDevice(BleTrialCommand, SessionToken);
void serviceBleTrialDevice(SessionToken current, bool ready);
BleTrialStatus bleTrialDeviceStatus();
} // namespace csos
