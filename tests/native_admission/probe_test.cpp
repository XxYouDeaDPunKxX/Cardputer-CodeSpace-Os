#include "csos/admission_probe_device.hpp"
#include "esp_heap_caps.h"
#include "esp_transport.h"
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL probe line%d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
static std::atomic<std::uint32_t> clockUs{100000},clocks{0};
static unsigned registrations,monitorStarts,heapReads,usbWrites,forwards;
static esp_alloc_failed_hook_t failedHook;
static bool refuseUsb,refuseMonitor,failDuringReset;
static int realReturn=6,realErrno=11;
static int lastLength,lastTimeout;
static const char* lastBytes;
static esp_transport_handle_t lastHandle;
static std::string output;
std::int64_t esp_timer_get_time(){++clocks;errno=77;return clockUs.fetch_add(50);}
esp_err_t heap_caps_register_failed_alloc_callback(esp_alloc_failed_hook_t hook){++registrations;failedHook=hook;return ESP_OK;}
esp_err_t heap_caps_monitor_local_minimum_free_size_start(){++monitorStarts;if(failDuringReset)failedHook(16384,3,"ignored");return refuseMonitor?-1:ESP_OK;}
std::size_t heap_caps_get_free_size(unsigned caps){CHECK(caps==3 || caps==5);++heapReads;return caps==3?31000:24000;}
std::size_t heap_caps_get_minimum_free_size(unsigned caps){CHECK(caps==3 || caps==5);++heapReads;return caps==3?19000:16000;}
std::size_t heap_caps_get_largest_free_block(unsigned caps){CHECK(caps==3 || caps==5);++heapReads;return caps==3?17000:12000;}
namespace csos {
bool diagnosticUsbConsoleReady(){return true;}
bool tryWriteDiagnosticUsb(const char* line,std::size_t n){CHECK(n && n<320);++usbWrites;if(refuseUsb)return false;output.append(line,n);return true;}
}
int fakeTransportWrite(esp_transport_handle_t handle,const char* bytes,int n,int timeout){
    ++forwards;lastHandle=handle;lastBytes=bytes;lastLength=n;lastTimeout=timeout;
    clockUs+=1000;errno=realErrno;return realReturn;
}
static void clearOutput(){output.clear();}
int main(int argc,char** argv){
    const bool off=argc>1 && std::string(argv[1])=="off";
    if(argc>1 && std::string(argv[1])=="init-failure") {
        refuseMonitor=true;CHECK(!initializeAdmissionProbe());
        admissionProbePhase(1,1);sampleAdmissionProbe(2000,12,34,15);
        CHECK(registrations==1 && monitorStarts==1 && !heapReads && !clocks && !usbWrites);
        std::puts("PASS admission init refusal leaves probes inactive");return 0;
    }
    CHECK(initializeAdmissionProbe());CHECK(initializeAdmissionProbe());
    auto* handle=reinterpret_cast<esp_transport_handle_t>(0x1234);
    admissionProbeTransport(handle,7);
    if(off){admissionProbePhase(1,1);sampleAdmissionProbe(2000,12,34,15);CHECK(!registrations && !monitorStarts && !heapReads && !clocks && !usbWrites);std::puts("PASS disabled admission probe: no SDK/heap/clock/USB work");return 0;}
    CHECK(registrations==1 && monitorStarts==1 && failedHook);
    clearOutput();
    const auto writes=usbWrites,reads=heapReads;
    failedHook(24577,3,"sensitive-allocator-text");
    CHECK(usbWrites==writes && heapReads==reads);
    sampleAdmissionProbe(2000,12,34,15);
    CHECK(output.find("F1 ")!=std::string::npos && output.find("bytes=24577")!=std::string::npos);
    CHECK(output.find("sensitive")==std::string::npos && output.find("M1 ")!=std::string::npos && output.find("media=15")!=std::string::npos);
    clearOutput();sampleAdmissionProbe(2001,12,34,0);CHECK(output.empty());
    // Real linker wrapping, not a call to a test substitute for the wrapper.
    const char payload[]="private-payload";
    CHECK(esp_transport_write(handle,payload,6,8000)==6 && errno==11);
    realReturn=-0x6880;
    CHECK(esp_transport_write(handle,payload,6,8000)==-0x6880 && errno==11);
    CHECK(lastHandle==handle && lastBytes==payload && lastLength==6 && lastTimeout==8000);
    clearOutput();sampleAdmissionProbe(4000,12,34,0);
    CHECK(output.find("W1 ")!=std::string::npos && output.find("ret=-26752")!=std::string::npos);
    CHECK(output.find("gen=7")!=std::string::npos && output.find("private")==std::string::npos);
    clearOutput();realReturn=2;CHECK(esp_transport_write(handle,payload,6,8000)==2 && errno==11);
    refuseUsb=true;sampleAdmissionProbe(6000,12,34,0);CHECK(output.empty());
    refuseUsb=false;sampleAdmissionProbe(8000,12,34,0);CHECK(output.find("ret=2")!=std::string::npos);
    const auto before=clocks.load();admissionProbeTransport(nullptr,0);
    CHECK(esp_transport_write(handle,payload,6,20)==2 && clocks==before && errno==11);
    clearOutput();admissionProbePhase(1,1);CHECK(output.find("D1 ")!=std::string::npos);
    CHECK(monitorStarts==2);const auto unchanged=usbWrites;admissionProbePhase(1,1);CHECK(usbWrites==unchanged && monitorStarts==2);
    refuseMonitor=true;admissionProbePhase(1,2);refuseMonitor=false;
    clearOutput();sampleAdmissionProbe(10000,12,34,0);CHECK(output.find("win=0")!=std::string::npos);
    admissionProbePhase(1,3);CHECK(monitorStarts==4);
    clearOutput();std::vector<std::thread> writers;
    for(unsigned i=0;i<8;++i)writers.emplace_back([]{for(unsigned n=0;n<100;++n)failedHook(8192,7,"ignored");});
    for(auto& thread:writers)thread.join();
    sampleAdmissionProbe(12000,12,34,0);
    CHECK(output.find("af=801")!=std::string::npos && output.find("alost=799")!=std::string::npos);
    refuseUsb=true;failDuringReset=true;admissionProbePhase(1,4);
    refuseUsb=false;failDuringReset=false;clearOutput();sampleAdmissionProbe(14000,12,34,0);
    CHECK(output.find("plost=1")!=std::string::npos && output.find("F1 ")!=std::string::npos);
    CHECK(output.find("win=0 bytes=16384")!=std::string::npos);
    clearOutput();sampleAdmissionProbe(0xfffffff0u,12,34,0);const auto wrapWrites=usbWrites;
    sampleAdmissionProbe(1000,12,34,0);CHECK(usbWrites==wrapWrites);
    sampleAdmissionProbe(2000,12,34,15);CHECK(usbWrites>wrapWrites);
    CHECK(forwards==4);std::puts("PASS admission probe: bounded failure mailboxes, real TLS linker wrap, return/errno preservation, USB retention, phase windows, concurrency and cadence wrap");
}
