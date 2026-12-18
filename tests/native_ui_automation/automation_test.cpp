#include "csos/ui_automation_device.hpp"
#include "csos/diagnostic_usb_console.hpp"
#include "esp_heap_caps.h"
#include "freertos/task.h"
#include "esp_app_desc.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <cstring>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
static std::string input,output;
static unsigned reads,writes;
static bool ready=true,refuse;
bool csos::diagnosticUsbConsoleReady(){return ready;}
bool csos::tryWriteDiagnosticUsb(const char* line,std::size_t count){++writes;output.assign(line,count);return !refuse;}
int usb_serial_jtag_read_bytes(void* data,std::uint32_t length,TickType_t ticks) {
    CHECK(length==1 && ticks==0);++reads;if(input.empty())return 0;
    *static_cast<char*>(data)=input[0];input.erase(0,1);return 1;
}
std::size_t heap_caps_get_free_size(std::uint32_t){return 12345;}
std::size_t heap_caps_get_minimum_free_size(std::uint32_t){return 11111;}
std::size_t heap_caps_get_largest_free_block(std::uint32_t){return 10000;}
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t){return 777;}
const esp_app_desc_t* esp_app_get_description(){static esp_app_desc_t desc{};desc.app_elf_sha256[0]=0xab;return &desc;}
int main(int argc,char** argv) {
    const KeypadSample empty{KeypadKind::Empty};
    if(argc>1 && std::strcmp(argv[1],"physical-held")==0) {
        input="T1 1 1 43\n";uiAutomationPoll(empty,1);uiAutomationObserve({});
        CHECK(uiAutomationPoll({KeypadKind::Pressed,2,2},2).kind==KeypadKind::Reset);
        CHECK(uiAutomationPoll({KeypadKind::Released,2,2},3).kind==KeypadKind::Released);
        CHECK(uiAutomationPoll({KeypadKind::Pressed,1,3},4).kind==KeypadKind::Pressed);
        input="T1 2 0 0\n";uiAutomationPoll(empty,5);uiAutomationObserve({});
        CHECK(output.find("n=2 ok=0")!=std::string::npos);
        CHECK(uiAutomationPoll({KeypadKind::Released,1,3},6).kind==KeypadKind::Released);
        std::puts("PASS physical takeover cancels held injection once and permanently restores physical edges");return 0;
    }
    if(argc>1 && std::strcmp(argv[1],"physical")==0) {
        input="T1 1 0 0\n";uiAutomationPoll(empty,1);uiAutomationObserve({});
        const auto first=uiAutomationPoll({KeypadKind::Pressed,1,3},2);
        CHECK(first.kind==KeypadKind::Pressed && first.column==1 && first.row==3);
        CHECK(uiAutomationPoll({KeypadKind::Released,1,3},3).kind==KeypadKind::Released);
        CHECK(uiAutomationPoll({KeypadKind::Pressed,2,2},4).kind==KeypadKind::Pressed);
        input="T1 2 0 0\n";uiAutomationPoll(empty,5);uiAutomationObserve({});
        CHECK(output.find("n=2 ok=0")!=std::string::npos);
        CHECK(uiAutomationPoll({KeypadKind::Released,2,2},5).kind==KeypadKind::Released);
        CHECK(uiAutomationPoll({KeypadKind::Pressed,1,3},6).kind==KeypadKind::Pressed);
        std::puts("PASS physical input permanently takes over from automation without losing idle Opt/typing edges");return 0;
    }
    input="T1 1 1 43\n";auto key=uiAutomationPoll(empty,10);
    CHECK(key.kind==KeypadKind::Pressed && key.column==1 && key.row==3 && uiAutomationPending());
    input="T1 2 2 43\n";const auto before=reads;
    CHECK(uiAutomationPoll(empty,20).kind==KeypadKind::Empty && reads==before);
    uiAutomationObserve({2,2,1,0,9});CHECK(!uiAutomationPending() && writes==1);
    CHECK(output.find("T1 n=1 ok=1 type=2 page=2 item=1 part=0 rev=9") == 0);
    CHECK(output.find("stack=777 free=12345 min=11111 largest=10000 image=ab00000000000000")!=std::string::npos);
    CHECK(uiAutomationPoll(empty,30).kind==KeypadKind::Released);uiAutomationObserve({});
    input="T1 3 2 43\n";CHECK(uiAutomationPoll(empty,40).kind==KeypadKind::Empty);
    uiAutomationObserve({});CHECK(output.find("n=3 ok=0")!=std::string::npos);
    ready=false;input="T1 4 0 0\n";const auto unchanged=reads;
    CHECK(uiAutomationPoll(empty,50).kind==KeypadKind::Empty && reads==unchanged);ready=true;
    CHECK(uiAutomationPoll(empty,60).kind==KeypadKind::Empty);refuse=true;uiAutomationObserve({});
    CHECK(!uiAutomationPending());refuse=false;
    input="T1 5 1 43\n";CHECK(uiAutomationPoll(empty,100).kind==KeypadKind::Pressed);uiAutomationObserve({});
    CHECK(uiAutomationPoll(empty,3100).kind==KeypadKind::Reset);
    input="T1 6 1 41\n";CHECK(uiAutomationPoll(empty,3200).kind==KeypadKind::Empty);
    uiAutomationObserve({});CHECK(output.find("ok=0")!=std::string::npos);
    CHECK(uiAutomationPoll({KeypadKind::Pressed,1,3},3201).kind==KeypadKind::Pressed);
    CHECK(uiAutomationPoll({KeypadKind::Released,1,3},3202).kind==KeypadKind::Released);
    std::puts("PASS opt-in USB UI driver: zero-wait, one outstanding request, actual key edges, resource/image facts, refusal and held timeout");
}
