#include "csos/diagnostic_usb_console.hpp"
#include "csos/usb_health_device.hpp"
#include "csos/device_resources.hpp"
#include "driver/usb_serial_jtag.h"
#include "esp_heap_caps.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <limits>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
static unsigned installs,bindings,locks,unlocks,writes,resources,minimums,largest,stacks;
static bool foreign,installFailure,busy,refuse,locked;
static std::string written;
bool usb_serial_jtag_is_driver_installed(){return foreign || installs;}
esp_err_t usb_serial_jtag_driver_install(usb_serial_jtag_driver_config_t* config){
    CHECK(config->tx_buffer_size==2048 && config->rx_buffer_size==128);
    if(installFailure)return ESP_ERR_NO_MEM;
    ++installs;return ESP_OK;
}
void usb_serial_jtag_vfs_use_driver(){CHECK(installs==1);++bindings;}
extern "C" int ftrylockfile(FILE* stream){CHECK(stream==stdout && !locked);++locks;locked=!busy;return busy?1:0;}
extern "C" void funlockfile(FILE* stream){CHECK(stream==stdout && locked);locked=false;++unlocks;}
int usb_serial_jtag_write_bytes(const void* data,std::size_t size,TickType_t timeout){
    CHECK(!busy && !timeout && bindings==1 && size>0 && size<384 && locked);
    written.assign(static_cast<const char*>(data),size);++writes;
    return refuse?0:static_cast<int>(size);
}
DeviceResourceSnapshot csos::deviceResources(bool detailed){
    CHECK(!detailed);++resources;DeviceResourceSnapshot result;result.cpuPercent=-1;
    result.freeInternalBytes=std::numeric_limits<std::uint32_t>::max();return result;
}
std::size_t heap_caps_get_minimum_free_size(unsigned caps){CHECK(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));++minimums;return 2345;}
std::size_t heap_caps_get_largest_free_block(unsigned caps){CHECK(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));++largest;return 3456;}
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t task){CHECK(!task);++stacks;return 456;}
int main(int argc,char** argv){
    const std::string mode=argc>1?argv[1]:"normal";
    UsbHealthSnapshot snapshot;
    snapshot.receivedBytes=std::numeric_limits<std::uint64_t>::max(); // Unobserved totals must not look sampled.
    usbHealthSample(2000,snapshot);CHECK(!resources && !writes);
    CHECK(!diagnosticUsbConsoleReady());
    if(mode=="foreign" || mode=="install-failure"){
        foreign=mode=="foreign";installFailure=!foreign;
        CHECK(!initializeDiagnosticUsbConsole() && !diagnosticUsbConsoleReady() && !bindings);
        usbHealthSample(4000,snapshot);CHECK(!resources && !writes);return 0;
    }
    CHECK(initializeDiagnosticUsbConsole() && initializeDiagnosticUsbConsole() && diagnosticUsbConsoleReady());
    CHECK(installs==1 && bindings==1);
    if(mode=="wrap"){
        usbHealthSample(0xffffff00u,snapshot);CHECK(writes==1);
        usbHealthSample(1743,snapshot);CHECK(writes==1);
        usbHealthSample(1744,snapshot);CHECK(writes==2);
        CHECK(written.find("ms=1744 seq=2 ")!=std::string::npos);return 0;
    }
    usbHealthSample(0,snapshot);usbHealthSample(1999,snapshot);CHECK(!resources && !writes);
    usbHealthSample(2000,snapshot);CHECK(writes==1 && resources==1);
    CHECK(written=="H1 ms=2000 seq=1 ctx=0 try=0 phase=0 ready=0 fps=-1 cpu=-1 free=4294967295 min=2345 largest=3456 stack=456 rssi=-128 audio=0 play_drop=0 cap_drop=0 q_req=255 cap_req=255 rx_sampled=0 rx=0 usb_drop=0 cpu0=-1 cpu1=-1 cpu_us=0 pres_stack=-1\n");
    CHECK(minimums==1 && largest==1 && stacks==1 && unlocks==1);
    usbHealthSample(2000,snapshot);usbHealthSample(3999,snapshot);CHECK(resources==1);
    busy=true;usbHealthSample(4000,snapshot);CHECK(writes==1 && locks==2 && unlocks==1);
    busy=false;refuse=true;usbHealthSample(6000,snapshot);CHECK(writes==2 && unlocks==2);
    refuse=false;snapshot.context=0xffffffffu;snapshot.attempt=0xffffffffu;
    snapshot.phase=255;snapshot.ready=true;snapshot.fps=65535;snapshot.rssi=-128;
    snapshot.audioFault=255;snapshot.playbackDrops=0xffffffffu;snapshot.captureDrops=0xffffffffu;
    snapshot.qualityRequested=2;snapshot.fpsCapRequested=0;
    snapshot.receiveSampled=true;snapshot.receivedBytes=std::numeric_limits<std::uint64_t>::max();
    usbHealthSample(8000,snapshot);CHECK(writes==3 && unlocks==3);
    CHECK(written=="H1 ms=8000 seq=4 ctx=4294967295 try=4294967295 phase=255 ready=1 fps=65535 cpu=-1 free=4294967295 min=2345 largest=3456 stack=456 rssi=-128 audio=255 play_drop=4294967295 cap_drop=4294967295 q_req=2 cap_req=0 rx_sampled=1 rx=18446744073709551615 usb_drop=2 cpu0=-1 cpu1=-1 cpu_us=0 pres_stack=-1\n");
    usbHealthSample(20000,snapshot);CHECK(writes==4);
    usbHealthSample(20001,snapshot);CHECK(writes==4); // No catch-up or queued retries.
    CHECK(resources==5 && minimums==5 && largest==5 && stacks==5);
    CHECK(!tryWriteDiagnosticUsb(nullptr,1) && !tryWriteDiagnosticUsb("",0));
    std::puts("PASS optional USB health: cadence, refusal, bounded numeric output and shared owner");
}
