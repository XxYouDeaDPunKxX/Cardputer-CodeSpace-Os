#pragma once
#include "sdkconfig.h"
#include <cstdint>
namespace csos {
// App-task-only developer hooks. Disabled builds perform no clock, trace or
// formatting work and own no probe instance.
#if CONFIG_CSOS_FPS_PROBE
void fpsProbeSelect(std::uint8_t cap);
void fpsProbeFrame();
void fpsProbeSample();
void fpsProbeExit();
#else
inline void fpsProbeSelect(std::uint8_t) {}
inline void fpsProbeFrame() {}
inline void fpsProbeSample() {}
inline void fpsProbeExit() {}
#endif
} // namespace csos
