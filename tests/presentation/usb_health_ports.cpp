#include "csos/diagnostic_usb_console.hpp"
#include "driver/usb_serial_jtag.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"USB replay FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
static unsigned writes;
static bool installed,locked,refused,readySeen,quarantineSeen;
bool usb_serial_jtag_is_driver_installed(){return installed;}
esp_err_t usb_serial_jtag_driver_install(usb_serial_jtag_driver_config_t* config){
    CHECK(!installed && config->tx_buffer_size==2048 && config->rx_buffer_size==128);
    installed=true;return ESP_OK;
}
void usb_serial_jtag_vfs_use_driver(){CHECK(installed);}
extern "C" int ftrylockfile(FILE* stream){CHECK(stream==stdout && !locked);locked=true;return 0;}
extern "C" void funlockfile(FILE* stream){CHECK(stream==stdout && locked);locked=false;}
unsigned uxTaskGetStackHighWaterMark(void* task){CHECK(!task);return 640;}
std::size_t heap_caps_get_minimum_free_size(unsigned caps){CHECK(caps==3);return 100000;}
std::size_t heap_caps_get_largest_free_block(unsigned caps){CHECK(caps==3);return 65536;}
int usb_serial_jtag_write_bytes(const void* data,std::size_t size,TickType_t timeout){
    CHECK(!timeout && locked && size>0 && size<384);
    const std::string row(static_cast<const char*>(data),size);
    CHECK(row.rfind("H1 ms=",0)==0 && row.back()=='\n');
    CHECK(row.find("fixture")==std::string::npos && row.find("=sample")==std::string::npos);
    CHECK(row.find(" q_req=")!=std::string::npos && row.find(" cap_req=")!=std::string::npos && row.find(" rx_sampled=")!=std::string::npos);
    CHECK(row.find("cpu=42 free=65536 min=100000 largest=65536 stack=640")!=std::string::npos);
    if(row.find("ready=1")!=std::string::npos){readySeen=true;CHECK(row.find("phase=3 ready=1")!=std::string::npos);}
    if(row.find("phase=6 ready=0")!=std::string::npos)quarantineSeen=true;
    CHECK(row.find("usb_drop="+std::to_string(refused?writes:0)+" cpu0=")!=std::string::npos);
    CHECK(row.find(" cpu1=")!=std::string::npos && row.find(" cpu_us=")!=std::string::npos);
    ++writes;return refused?0:static_cast<int>(size);
}
void beginUsbHealthReplay(){refused=std::getenv("CSOS_TEST_USB_REFUSE")!=nullptr;CHECK(csos::initializeDiagnosticUsbConsole());}
void checkUsbHealthReplay(bool required,bool quarantined){CHECK(!locked);if(required)CHECK(writes && readySeen);if(quarantined)CHECK(quarantineSeen);}
