#pragma once
#include "sdkconfig.h"
#include "csos/ui_stall_trace.hpp"
namespace csos {
// App-task-only optional developer tracing; the source FPS probe suppresses it.
#if CONFIG_CSOS_UI_TRACE && !CONFIG_CSOS_FPS_PROBE
void uiTraceReset();
void uiTrace(UiTraceStep,UiTraceContext);
#else
inline void uiTraceReset(){}
inline void uiTrace(UiTraceStep,UiTraceContext){}
#endif
} // namespace csos
