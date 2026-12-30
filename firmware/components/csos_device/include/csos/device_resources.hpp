#pragma once
#include "csos/device_resource_snapshot.hpp"

namespace csos {
// App-task owner only. Basic CPU/internal heap at most once per second.
// Detailed calls additionally sample heap/boot/main-stack; chip sensor every5s.
// Cached facts carry individual timestamps; unavailable CPU remains -1.
DeviceResourceSnapshot deviceResources(bool detailed = false);
} // namespace csos
