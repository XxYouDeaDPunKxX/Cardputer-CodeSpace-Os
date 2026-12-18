#include "csos/fps_probe_device.hpp"
#include "esp_app_trace.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
static unsigned clockReads,writes;
static std::uint32_t now;
static bool accept=true;
static std::string output;
std::int64_t esp_timer_get_time(){++clockReads;return std::int64_t(now)*1000;}
esp_err_t esp_apptrace_write(esp_apptrace_dest_t dest,const void* bytes,std::uint32_t size,std::uint32_t timeout){
    CHECK(dest==ESP_APPTRACE_DEST_JTAG && timeout==0 && size<224);
    ++writes;if(!accept)return -1;output.assign(static_cast<const char*>(bytes),size);return ESP_OK;
}
int main(){
    now=100;csos::fpsProbeSelect(30);csos::fpsProbeFrame();
    now=1099;csos::fpsProbeSample();
#if CONFIG_CSOS_FPS_PROBE
    CHECK(writes==1 && output.find("event=select ms=100 seq=1 cap=30")!=std::string::npos);
    accept=false;now=1100;csos::fpsProbeSample();CHECK(writes==2);
    csos::fpsProbeFrame();accept=true;now=1300;csos::fpsProbeSample();
    CHECK(output=="[CSOS] fps_probe event=sample ms=1300 seq=1 cap=30 selected_ms=100 dt_ms=1200 frames=2 total=2\n");
    now=2300;csos::fpsProbeSample();CHECK(output.find("frames=0 total=2\n")!=std::string::npos);
    now=2400;csos::fpsProbeSelect(255);csos::fpsProbeFrame();
    now=2500;csos::fpsProbeExit();CHECK(output.find("event=exit ms=2500 seq=2 cap=255 selected_ms=2400 dt_ms=100 frames=1 total=3\n")!=std::string::npos);
    CHECK(clockReads==7 && writes==6);
#else
    now=2500;csos::fpsProbeExit();CHECK(!writes && !clockReads);
#endif
    std::puts("PASS native optional FPS probe: JTAG timeout0, rejected sink, elapsed deltas and disabled zero I/O");
}
