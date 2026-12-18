#pragma once
#include "csos/wifi_settings.hpp"

namespace csos {
// Application-task owner only; obtaining the store performs no storage/radio I/O.
WifiSettingsStore& wifiSettingsStorage();
} // namespace csos
