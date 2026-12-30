#include "csos/fps_probe_device.hpp"
#if CONFIG_CSOS_FPS_PROBE
#include "csos/fps_probe.hpp"
#include "esp_app_trace.h"
#include "esp_timer.h"
namespace csos {
namespace {
FpsProbe probe;
std::uint32_t now() {return static_cast<std::uint32_t>(esp_timer_get_time()/1000);}
bool write(const char* line,std::size_t size) {
    // SDK buffer acceptance only. Never wait for the debugger or claim capture.
    return esp_apptrace_write(ESP_APPTRACE_DEST_JTAG,line,size,0)==ESP_OK;
}
}
void fpsProbeSelect(std::uint8_t cap) {const auto at=now();probe.select(at,cap);probe.report(FpsEvent::Select,at,write);}
void fpsProbeFrame() {probe.frame();}
void fpsProbeSample() {probe.report(FpsEvent::Sample,now(),write);}
void fpsProbeExit() {probe.report(FpsEvent::Exit,now(),write);}
} // namespace csos
#endif
