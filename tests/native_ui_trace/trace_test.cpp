#include "csos/ui_stall_trace_device.hpp"
#include "esp_app_trace.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
static unsigned clockReads,writes;static std::uint32_t now;static bool accept=true;static std::string output;
std::int64_t esp_timer_get_time(){++clockReads;return std::int64_t(now)*1000;}
esp_err_t esp_apptrace_write(esp_apptrace_dest_t dest,const void* bytes,std::uint32_t size,std::uint32_t timeout){
    CHECK(dest==ESP_APPTRACE_DEST_JTAG && !timeout && size<112);++writes;
    if(!accept)return -1;
    output.assign(static_cast<const char*>(bytes),size);return ESP_OK;
}
int main(){
    uiTraceReset();const UiTraceContext context{1,2,3,4};
    uiTrace(UiTraceStep::Cycle,context);
    now=100;uiTrace(UiTraceStep::InputChanged,context);
    now=500;accept=false;uiTrace(UiTraceStep::Cycle,context);
    now=501;accept=true;uiTrace(UiTraceStep::ReceiveBegin,context);
#if CONFIG_CSOS_UI_TRACE && !CONFIG_CSOS_FPS_PROBE
    CHECK(writes==3 && clockReads==4);
    CHECK(output=="[CSOS] ui_step=rx_begin focus=2 page=3 item=4 ms=501\n");
    uiTraceReset();now=502;uiTrace(UiTraceStep::HudBegin,context);CHECK(writes==3);
#else
    CHECK(!writes && !clockReads);
#endif
    std::puts("PASS optional native UI stall trace: zero Off/FPS clock/sink; JTAG timeout0, current time, refused output and reset");
}
