#include "csos/microphone_trace_device.hpp"
#include "csos/diagnostic_usb_console.hpp"
#include "esp_rom_crc.h"
#include "driver/usb_serial_jtag.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
static unsigned installs,bindings,queues,queueDeletes;
static bool foreign,installFailure,queueFailure,taskFailure;
static std::size_t freeHeap=30000;
static TaskFunction_t pendingEntry;
static void* pendingArgument;
static std::thread consumer;
static thread_local bool isConsumer=false;
static std::atomic<bool> enteredWrite{false},releaseWrite{false};
static bool pauseWrite,refuseWrite;
static MicrophoneTracePacket written{};
static unsigned writes;
bool usb_serial_jtag_is_driver_installed(){return foreign || installs;}
esp_err_t usb_serial_jtag_driver_install(usb_serial_jtag_driver_config_t* config){
    CHECK(config->tx_buffer_size==2048 && config->rx_buffer_size>64);
    if(installFailure)return ESP_ERR_NO_MEM;
    ++installs;return ESP_OK;
}
void usb_serial_jtag_vfs_use_driver(){CHECK(installs==1);++bindings;}
int usb_serial_jtag_write_bytes(const void* bytes,std::size_t size,TickType_t timeout){
    CHECK(isConsumer && size==548 && timeout==pdMS_TO_TICKS(1) && bindings==1);
    enteredWrite=true;
    while(pauseWrite && !releaseWrite.load())std::this_thread::yield();
    std::memcpy(written.data(),bytes,size);++writes;
    return refuseWrite?0:static_cast<int>(size);
}
std::size_t heap_caps_get_free_size(unsigned caps){CHECK(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));return freeHeap;}
struct Queue {std::mutex mutex;std::condition_variable changed;bool full=false;MicrophoneTracePacket packet{};unsigned users=0;};
QueueHandle_t xQueueCreate(UBaseType_t count,UBaseType_t size){CHECK(count==1 && size==548);if(queueFailure)return nullptr;++queues;return new Queue;}
void vQueueDelete(QueueHandle_t queue){CHECK(queue && !queue->users && queues);--queues;++queueDeletes;delete queue;}
BaseType_t xQueueSend(QueueHandle_t queue,const void* bytes,TickType_t timeout){
    CHECK(!timeout);std::lock_guard<std::mutex> hold(queue->mutex);
    if(queue->full)return 0;
    std::memcpy(queue->packet.data(),bytes,548);queue->full=true;queue->changed.notify_all();return pdTRUE;
}
BaseType_t xQueueReceive(QueueHandle_t queue,void* bytes,TickType_t timeout){
    CHECK(timeout==20);std::unique_lock<std::mutex> hold(queue->mutex);++queue->users;
    queue->changed.wait_for(hold,std::chrono::milliseconds(timeout),[&]{return queue->full;});
    const bool full=queue->full;
    if(full){std::memcpy(bytes,queue->packet.data(),548);queue->full=false;}
    --queue->users;return full?pdTRUE:0;
}
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t queue){std::lock_guard<std::mutex> hold(queue->mutex);return queue->full;}
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t entry,const char*,std::uint32_t stack,void* arg,UBaseType_t priority,TaskHandle_t*,int core){
    CHECK(stack==2048 && priority==1 && core==1 && !consumer.joinable());
    if(taskFailure)return 0;
    pendingEntry=entry;pendingArgument=arg;return pdPASS;
}
void vTaskDelete(TaskHandle_t task){CHECK(!task);}
template<class Predicate>void wait(Predicate predicate){const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(3);while(!predicate()){CHECK(std::chrono::steady_clock::now()<end);std::this_thread::yield();}}
void runConsumer(){CHECK(pendingEntry);consumer=std::thread([]{isConsumer=true;pendingEntry(pendingArgument);});}
void join(){consumer.join();pendingEntry=nullptr;}
int main(int argc,char** argv){
    const std::string mode=argc>1?argv[1]:"normal";
    MicrophoneTraceCapture trace;
    CHECK(!trace.busy() && !trace.recording() && trace.drops()==0 && trace.close());
    CHECK(!trace.begin(true) && !queues);
    if(mode=="foreign"){
        foreign=true;CHECK(!initializeDiagnosticUsbConsole() && !bindings && !installs);
        CHECK(!trace.begin(true) && !queues);return 0;
    }
    if(mode=="install-failure"){
        installFailure=true;CHECK(!initializeDiagnosticUsbConsole() && !bindings && !queues);
        CHECK(!trace.begin(true));return 0;
    }
    CHECK(initializeDiagnosticUsbConsole() && initializeDiagnosticUsbConsole() && installs==1 && bindings==1);
    CHECK(!trace.begin(false) && !queues);
    freeHeap=12999;CHECK(!trace.begin(true) && !queues);freeHeap=30000;
    queueFailure=true;CHECK(!trace.begin(true) && !queues);queueFailure=false;
    taskFailure=true;CHECK(!trace.begin(true) && !queues && !trace.busy());taskFailure=false;
    CHECK(trace.begin(true) && queues==1 && trace.recording());
    CHECK(!trace.begin(true) && queues==1);
    std::array<std::int16_t,256> input{},output{};input[0]=-32768;input[2]=0x0d0a;output[0]=32767;
    MicrophoneTraceFields fields{3,0x00010002,128,384,100,0,10,5};
    MicrophoneTracePacket expected;
    CHECK(encodeMicrophoneTrace(fields,input,output,esp_rom_crc32_le,expected));
    CHECK(trace.record(fields,input,output));
    CHECK(!trace.record(fields,input,output) && trace.drops()==1);
    input.fill(123);output.fill(-999);
    const auto deleted=queueDeletes;
    CHECK(!trace.close() && trace.busy() && !trace.recording() && queueDeletes==deleted);
    CHECK(!trace.record(fields,input,output) && trace.drops()==1);
    pauseWrite=true;runConsumer();wait([]{return enteredWrite.load();});
    CHECK(!trace.close() && queues==1 && queueDeletes==deleted);
    releaseWrite=true;join();CHECK(trace.close() && !queues && writes==1 && written==expected);
    CHECK(trace.drops()==1 && trace.close());
    // A later explicit trace shares the console and retains session drop totals.
    pauseWrite=false;refuseWrite=true;CHECK(trace.begin(true));
    CHECK(trace.record(fields,input,output));CHECK(!trace.close());runConsumer();join();
    CHECK(trace.close() && !queues && trace.drops()==2 && installs==1 && bindings==1);
    std::puts("PASS native AUD6: source queue/task/heap bounds, copied raw/reference, consumer CRC/USB, refusal, foreign/init failures and retained uncertain cleanup");
}
