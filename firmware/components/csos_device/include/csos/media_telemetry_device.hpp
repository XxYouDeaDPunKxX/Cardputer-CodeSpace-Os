#pragma once
#include "sdkconfig.h"
#include "csos/media_telemetry_hooks.hpp"
#include "csos/desktop_audio.hpp"
namespace csos {
// Reset before new session owners start, after all prior callbacks/UI/audio stop.
// Audio worker alone owns cycle/write/process/due/service. Service outside mutex.
#if CONFIG_CSOS_MEDIA_TELEMETRY
void mediaTelemetryReset();
void mediaAudioCycle();
void mediaAudioBuffer(unsigned queued);
void mediaAudioWrite(std::uint32_t);
void mediaMicrophoneProcess(std::uint32_t);
bool mediaTelemetryDue();
void mediaTelemetryService(const DesktopAudioSnapshot&,std::uint32_t limited,std::uint32_t micLimited);
#else
inline void mediaTelemetryReset(){}
inline void mediaAudioCycle(){}
inline void mediaAudioBuffer(unsigned){}
inline void mediaAudioWrite(std::uint32_t){}
inline void mediaMicrophoneProcess(std::uint32_t){}
inline bool mediaTelemetryDue(){return false;}
inline void mediaTelemetryService(const DesktopAudioSnapshot&,std::uint32_t,std::uint32_t){}
#endif
} // namespace csos
