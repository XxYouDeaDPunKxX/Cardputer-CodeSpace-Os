#include "csos/ui_stall_trace_device.hpp"
#if CONFIG_CSOS_UI_TRACE && !CONFIG_CSOS_FPS_PROBE
#include "esp_app_trace.h"
#include "esp_timer.h"
namespace csos {
namespace {
UiStallTrace trace;
bool write(const char* line,std::size_t size){return esp_apptrace_write(ESP_APPTRACE_DEST_JTAG,line,size,0)==ESP_OK;}
}
void uiTraceReset(){trace={};}
void uiTrace(UiTraceStep step,UiTraceContext context){
    trace.report(step,static_cast<std::uint32_t>(esp_timer_get_time()/1000),context,write);
}
} // namespace csos
#endif
