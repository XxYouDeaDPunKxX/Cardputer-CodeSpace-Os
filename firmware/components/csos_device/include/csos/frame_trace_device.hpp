#pragma once
#include "sdkconfig.h"
#include "csos/frame_trace.hpp"
#include "csos/desktop_protocol.hpp"
namespace csos {
// Presentation owns image/frame hooks; the serial session worker owns RX/TX.
// App resets before start and dumps only after checked release. Reset before
// those producers start. Dump only after their matching checked release.
#if CONFIG_CSOS_FRAME_TRACE
std::uint32_t frameTraceNow();
void frameTraceUiReset();
void frameTraceWorkerReset();
void frameTraceImageDrawn();
void frameTraceFrame(std::uint32_t id,TraceFrameRx,bool ackQueued);
void frameTraceAudio(std::uint16_t bytes);
void frameTraceBatch(DesktopRecordContext,const std::uint8_t*,std::size_t,std::uint32_t startedUs,bool accepted);
bool frameTraceDump();
#else
inline std::uint32_t frameTraceNow(){return 0;}
inline void frameTraceUiReset(){}
inline void frameTraceWorkerReset(){}
inline void frameTraceImageDrawn(){}
inline void frameTraceFrame(std::uint32_t,TraceFrameRx,bool){}
inline void frameTraceAudio(std::uint16_t){}
inline void frameTraceBatch(DesktopRecordContext,const std::uint8_t*,std::size_t,std::uint32_t,bool){}
inline bool frameTraceDump(){return false;}
#endif
} // namespace csos
