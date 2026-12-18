#include "csos/input_telemetry.hpp"
#include <cstdio>
namespace csos {
namespace {
const char* modeName(RemoteMode mode){
    switch(mode){case RemoteMode::Type:return "TYPE";case RemoteMode::Control:return "CONTROL";default:return "UNKNOWN";}
}
const char* number(char (&out)[32],bool known,std::size_t value){
    if(!known)return "unknown";
    std::snprintf(out,sizeof out,"%llu",static_cast<unsigned long long>(value));return out;
}
const char* hardware(char (&out)[32],int value){
    return number(out,value>=0,value>=0?static_cast<std::size_t>(value):0);
}
void emit(InputTelemetryOutput output,const char* line,int size){
    if(output.write && size>0 && size<320)output.write(output.context,line,size);
}
}
bool InputTelemetry::sessionDue(std::uint32_t now){
    if(!active_ || now-sessionAt_<1000u)return false;
    sessionAt_=now;return true;
}
bool InputTelemetry::statusDue(std::uint32_t now){
    if(now-statusAt_<10000u)return false;
    statusAt_=now;return true;
}
void InputTelemetry::keyboardChange(std::uint32_t now,unsigned pressed,RemoteMode mode,InputTelemetryOutput output){
    if(!active_ || pressed>static_cast<unsigned>(Key::Count))return;
    ++counts_.keypadChanges;char line[320];
    emit(output,line,std::snprintf(line,sizeof line,"[CSOS] keypad_change=%lu pressed_count=%u native_mode=%s irq=unknown ms=%lu\n",
        static_cast<unsigned long>(counts_.keypadChanges),pressed,modeName(mode),static_cast<unsigned long>(now)));
}
void InputTelemetry::touchQueued(std::uint32_t now,std::uint32_t frame,std::uint16_t x,std::uint16_t y,std::uint8_t button,InputTelemetryOutput output){
    if(!active_ || !frame || x>=320 || y>=240 || button>1)return;
    ++counts_.touchQueued;char line[320];
    emit(output,line,std::snprintf(line,sizeof line,"[CSOS] direct_click button=%u pixel=%u,%u displayed_frame=%lu ms=%lu\n",
        unsigned(button),unsigned(x),unsigned(y),static_cast<unsigned long>(frame),static_cast<unsigned long>(now)));
}
void InputTelemetry::controlSubmitted(DesktopRecordContext context,const std::uint8_t* bytes,std::size_t size,bool written){
    if(!written || !bytes || !size || size>DesktopUplink::MaxBatchBytes)return;
    std::size_t at=0;std::uint32_t controls=0;
    while(at<size){
        DesktopRecordHeader header;
        if(size-at<8 || !parseDesktopRecordHeader(bytes+at,8,DesktopRecordDirection::ToHost,context,header))return;
        at+=8;
        if(header.size>size-at || !validateDesktopSmallRecord(header,bytes+at,header.size,DesktopRecordDirection::ToHost,context))return;
        if(header.kind!='m')++controls;
        at+=header.size;
    }
    submitted_.fetch_add(controls,std::memory_order_relaxed);
}
void InputTelemetry::emitSession(std::uint32_t now,std::uint16_t fps,const DeviceResourceSnapshot& memory,
    RemoteMode mode,InputHardwareFacts pins,InputTelemetryOutput output) const {
    if(!active_)return;
    char line[320],free[32],minimum[32],largest[32];
    emit(output,line,std::snprintf(line,sizeof line,
        "[CSOS] session fps=%u heap=%s min=%s largest=%s touch_samples=%lu touch_queued=%lu touch_read_faults=%lu ms=%lu\n",
        unsigned(fps),number(free,memory.available,memory.freeInternalBytes),number(minimum,memory.detailedAvailable,memory.minimumInternalBytes),
        number(largest,memory.detailedAvailable,memory.largestInternalBytes),static_cast<unsigned long>(counts_.touchSamples),
        static_cast<unsigned long>(counts_.touchQueued),static_cast<unsigned long>(counts_.touchReadFaults),static_cast<unsigned long>(now)));
    const auto tx=txCounts();
    emit(output,line,std::snprintf(line,sizeof line,
        "[CSOS] input keypad_changes=%lu native_mode=%s i2c_sda=%s i2c_scl=%s irq=unknown tca_pending=unknown control_queued=%lu control_submitted=%lu tca_overflow=unknown keypad_fault=%s ms=%lu\n",
        static_cast<unsigned long>(counts_.keypadChanges),modeName(mode),hardware(free,pins.sda),hardware(minimum,pins.scl),
        static_cast<unsigned long>(tx.queued),static_cast<unsigned long>(tx.submitted),hardware(largest,pins.keypadFault),static_cast<unsigned long>(now)));
}
void InputTelemetry::emitStatus(std::uint32_t now,const DeviceResourceSnapshot& memory,int battery,int rssi,RemoteMode mode,InputTelemetryOutput output) const {
    char line[320],heap[32];
    emit(output,line,std::snprintf(line,sizeof line,"[CSOS] status cpu=%d battery=%d rssi=%d heap=%s native_mode=%s uptime_ms=%lu\n",
        memory.available?memory.cpuPercent:-1,battery,rssi,number(heap,memory.available,memory.freeInternalBytes),modeName(mode),static_cast<unsigned long>(now)));
}
} // namespace csos
