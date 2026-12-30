#include "csos/input_telemetry_device.hpp"
#if CONFIG_CSOS_INPUT_TELEMETRY
#include "csos/board.hpp"
#include "esp_heap_caps.h"
#include "esp_app_trace.h"
namespace csos {
namespace {
InputTelemetry telemetry;
bool write(void*,const char* line,std::size_t size){return esp_apptrace_write(ESP_APPTRACE_DEST_JTAG,line,size,0)==ESP_OK;}
const InputTelemetryOutput output{nullptr,write};
std::uint16_t u16(const std::uint8_t* p){return std::uint16_t(p[0])|std::uint16_t(p[1])<<8;}
}
void inputTelemetryBegin(std::uint32_t now){telemetry.beginSession(now);}
void inputTelemetryEnd(){telemetry.endSession();}
bool inputTelemetrySessionDue(std::uint32_t now){return telemetry.sessionDue(now);}
bool inputTelemetryStatusDue(std::uint32_t now){return telemetry.statusDue(now);}
void inputTelemetryKeyboard(std::uint32_t now,unsigned count,RemoteMode mode){telemetry.keyboardChange(now,count,mode,output);}
void inputTelemetryTouchSample(){telemetry.touchSample();}
void inputTelemetryTouchReadFault(){telemetry.touchReadFault();}
void inputTelemetryTouchQueued(std::uint32_t now,const std::uint8_t* p,std::size_t size){
    if(!p || size!=9)return;
    const auto frame=std::uint32_t(p[0])|std::uint32_t(p[1])<<8|std::uint32_t(p[2])<<16|std::uint32_t(p[3])<<24;
    telemetry.touchQueued(now,frame,u16(p+4),u16(p+6),p[8],output);
}
void inputTelemetryControlQueued(std::uint8_t kind){telemetry.controlQueued(kind);}
void inputTelemetryControlSubmitted(DesktopRecordContext context,const std::uint8_t* bytes,std::size_t size,bool accepted){telemetry.controlSubmitted(context,bytes,size,accepted);}
void inputTelemetrySession(std::uint32_t now,std::uint16_t fps,RemoteMode mode){
    const auto caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    DeviceResourceSnapshot memory;memory.available=memory.detailedAvailable=true;
    memory.freeInternalBytes=heap_caps_get_free_size(caps);
    memory.minimumInternalBytes=heap_caps_get_minimum_free_size(caps);
    memory.largestInternalBytes=heap_caps_get_largest_free_block(caps);
    const auto pins=boardKeyboardPins();
    telemetry.emitSession(now,fps,memory,mode,{pins[0],pins[1],pins[0]>=0?static_cast<int>(keyboardFault()):-1},output);
}
void inputTelemetryStatus(std::uint32_t now,const DeviceResourceSnapshot& memory,int battery,int rssi,RemoteMode mode){telemetry.emitStatus(now,memory,battery,rssi,mode,output);}
} // namespace csos
#endif
