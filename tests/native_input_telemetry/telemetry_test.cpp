#include "csos/input_telemetry_device.hpp"
#include "csos/board.hpp"
#include "esp_app_trace.h"
#include "esp_heap_caps.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
static unsigned writes,heapCalls,pinCalls;static std::string output;
esp_err_t esp_apptrace_write(esp_apptrace_dest_t dest,const void* bytes,std::uint32_t size,std::uint32_t timeout){
    CHECK(dest==ESP_APPTRACE_DEST_JTAG && !timeout && size<320);++writes;output.append(static_cast<const char*>(bytes),size);return -1;
}
std::size_t heap_caps_get_free_size(unsigned caps){CHECK(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));++heapCalls;return 0;}
std::size_t heap_caps_get_minimum_free_size(unsigned caps){CHECK(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));++heapCalls;return 0;}
std::size_t heap_caps_get_largest_free_block(unsigned caps){CHECK(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));++heapCalls;return 0;}
namespace csos {
std::array<int,2> boardKeyboardPins(){++pinCalls;return {8,9};}
KeypadFault keyboardFault(){return KeypadFault::Overflow;}
}
int main(){
    inputTelemetryBegin(100);inputTelemetryKeyboard(110,1,RemoteMode::Type);
    inputTelemetryTouchSample();inputTelemetryTouchReadFault();
    const std::uint8_t click[]{7,0,0,0,12,0,34,0,1};inputTelemetryTouchQueued(120,click,sizeof click);
    inputTelemetryControlQueued('P');inputTelemetryControlQueued('m');
    const std::uint8_t batch[]{'P',0,0,0,0x78,0x56,0x34,0x12};
    inputTelemetryControlSubmitted({0x12345678,63},batch,sizeof batch,true);
    inputTelemetrySession(1100,17,RemoteMode::Control);
    inputTelemetryStatus(10000,{},-1,-128,RemoteMode::Type);
#if CONFIG_CSOS_INPUT_TELEMETRY
    CHECK(writes==5 && heapCalls==3 && pinCalls==1);
    CHECK(output.find("keypad_change=1 pressed_count=1 native_mode=TYPE irq=unknown ms=110\n")!=std::string::npos);
    CHECK(output.find("touch_samples=1 touch_queued=1 touch_read_faults=1 ms=1100\n")!=std::string::npos);
    CHECK(output.find("control_queued=1 control_submitted=1 tca_overflow=unknown keypad_fault=2 ms=1100\n")!=std::string::npos);
    CHECK(output.find("status cpu=-1 battery=-1 rssi=-128 heap=unknown native_mode=TYPE uptime_ms=10000\n")!=std::string::npos);
    CHECK(!inputTelemetrySessionDue(1099) && inputTelemetrySessionDue(1100) && !inputTelemetrySessionDue(1100));
    CHECK(!inputTelemetryStatusDue(9999) && inputTelemetryStatusDue(10000) && !inputTelemetryStatusDue(10000));
    inputTelemetryEnd();CHECK(!inputTelemetrySessionDue(20000));inputTelemetryKeyboard(20000,2,RemoteMode::Type);
    inputTelemetryBegin(20000);inputTelemetrySession(21000,0,RemoteMode::Type);
    CHECK(output.find("keypad_changes=1 native_mode=TYPE")!=std::string::npos && writes==7);
#else
    CHECK(!writes && !heapCalls && !pinCalls && output.empty() && !inputTelemetrySessionDue(10000) && !inputTelemetryStatusDue(10000));
    inputTelemetryEnd();
#endif
    std::puts("PASS optional native input/status: boot counters, actual heap/pin/fault facts, unknown raw registers, refused JTAG and Off zero I/O");
}
