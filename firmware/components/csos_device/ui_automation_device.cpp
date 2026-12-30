#include "csos/ui_automation_device.hpp"
#if CONFIG_CSOS_UI_AUTOMATION
#include "csos/ui_automation.hpp"
#include "csos/diagnostic_usb_console.hpp"
#include "driver/usb_serial_jtag.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "freertos/task.h"
#include <cstdio>
#include <cinttypes>

namespace csos {
namespace {
UiAutomationParser parser;
UiAutomationInput input;
UiAutomationRequest request;
bool pending=false,accepted=false,aborted=false,started=false;
std::uint32_t lastInputAt=0;
}
bool uiAutomationPending(){return pending;}
KeypadSample uiAutomationPoll(KeypadSample physical,std::uint32_t now) {
    if(physical.kind!=KeypadKind::Empty) {
        if(started && !aborted) {
            const bool held=input.held()!=0;
            input.reset();aborted=true;accepted=false;
            if(held)return {KeypadKind::Reset};
        }
        return physical;
    }
    if(input.held() && now-lastInputAt>=3000) {
        input.reset();aborted=true;accepted=false;return {KeypadKind::Reset};
    }
    if(pending || !diagnosticUsbConsoleReady())return physical;
    // At most48 timeout0 byte reads, one request and one real input edge/tick.
    for(unsigned n=0;n<48;++n) {
        char byte;
        if(usb_serial_jtag_read_bytes(&byte,1,0)!=1)break;
        if(!parser.feed(byte,request))continue;
        KeypadSample event{KeypadKind::Empty};
        accepted=!aborted && input.apply(request,event);pending=true;lastInputAt=now;
        started=started || request.valid;
        return event;
    }
    return physical;
}
void uiAutomationObserve(const UiAutomationSnapshot& snapshot) {
    if(!pending)return;
    constexpr unsigned caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    char image[17];const auto* description=esp_app_get_description();
    for(unsigned n=0;n<8;++n)std::snprintf(image+n*2,3,"%02x",description->app_elf_sha256[n]);
    char line[256];
    const auto size=std::snprintf(line,sizeof line,
        "T1 n=%" PRIu32 " ok=%u type=%u page=%u item=%u part=%u rev=%" PRIu32
        " stack=%u free=%zu min=%zu largest=%zu image=%s\n",
        request.sequence,unsigned(accepted),snapshot.type,snapshot.page,snapshot.item,snapshot.part,snapshot.revision,
        unsigned(uxTaskGetStackHighWaterMark(nullptr)),heap_caps_get_free_size(caps),
        heap_caps_get_minimum_free_size(caps),heap_caps_get_largest_free_block(caps),image);
    if(size>0 && static_cast<std::size_t>(size)<sizeof line)tryWriteDiagnosticUsb(line,static_cast<std::size_t>(size));
    pending=false;
}
}
#endif
