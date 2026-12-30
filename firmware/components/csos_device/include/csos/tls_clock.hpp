#pragma once
#include <cstdint>
namespace csos {
// Serial control/probe/session worker ownership, never the UI task. Both TLS
// paths share the same SNTP instance. waitMs bounds this caller's sync wait.
using TlsClockCancelled=bool (*)(void*);
bool synchronizeTlsClock(std::uint32_t waitMs,std::int32_t& nativeError,
    TlsClockCancelled cancelled=nullptr,void* context=nullptr);
} // namespace csos
