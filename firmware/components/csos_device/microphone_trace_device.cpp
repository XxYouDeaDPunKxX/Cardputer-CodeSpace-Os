#include "csos/microphone_trace_device.hpp"
#if CONFIG_CSOS_MICROPHONE_TRACE
#include "csos/diagnostic_usb_console.hpp"
#include "driver/usb_serial_jtag.h"
#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "freertos/task.h"
namespace csos {
bool MicrophoneTraceCapture::begin(bool captureActive){
    static_assert(sizeof(MicrophoneTracePacket)==548,"Source fixed queue/wire record");
    if(queue_ || !captureActive || !diagnosticUsbConsoleReady()
        || heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<13000)return false;
    queue_=xQueueCreate(1,sizeof(MicrophoneTracePacket));if(!queue_)return false;
    finished_.store(false,std::memory_order_relaxed);running_.store(true,std::memory_order_release);
    if(xTaskCreatePinnedToCore(entry,"csos-mic-trace",2048,this,1,nullptr,1)==pdPASS)return true;
    running_.store(false,std::memory_order_relaxed);finished_.store(true,std::memory_order_relaxed);
    vQueueDelete(queue_);queue_=nullptr;return false;
}
bool MicrophoneTraceCapture::record(MicrophoneTraceFields fields,
    const std::array<std::int16_t,256>& input,const std::array<std::int16_t,256>& output){
    if(!queue_ || !recording())return false;
    MicrophoneTracePacket packet;packMicrophoneTrace(fields,input,output,packet);
    if(xQueueSend(queue_,&packet,0)==pdTRUE)return true;
    drops_.fetch_add(1,std::memory_order_relaxed);return false;
}
bool MicrophoneTraceCapture::close(){
    running_.store(false,std::memory_order_release);
    if(!queue_)return true;
    if(!finished_.load(std::memory_order_acquire))return false;
    vQueueDelete(queue_);queue_=nullptr;return true;
}
void MicrophoneTraceCapture::entry(void* context){
    auto* trace=static_cast<MicrophoneTraceCapture*>(context);
    MicrophoneTracePacket packet;
    while(trace->running_.load(std::memory_order_acquire) || uxQueueMessagesWaiting(trace->queue_)){
        if(xQueueReceive(trace->queue_,&packet,pdMS_TO_TICKS(20))!=pdTRUE)continue;
        finishMicrophoneTrace(packet,esp_rom_crc32_le);
        if(usb_serial_jtag_write_bytes(packet.data(),packet.size(),pdMS_TO_TICKS(1))!=static_cast<int>(packet.size()))
            trace->drops_.fetch_add(1,std::memory_order_relaxed);
    }
    trace->finished_.store(true,std::memory_order_release);
    // No queue/owner access after publication; the task stack is kernel-owned.
    vTaskDelete(nullptr);
}
} // namespace csos
#endif
