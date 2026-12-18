#include "csos/usb_health_device.hpp"
#if CONFIG_CSOS_USB_HEALTH
#include "csos/diagnostic_usb_console.hpp"
#include "csos/device_resources.hpp"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstdio>
#include <cinttypes>
namespace csos {
namespace {std::uint32_t lastAttempt=0,sequence=0,drops=0;}
void usbHealthSample(std::uint32_t now,const UsbHealthSnapshot& sample){
    if(!diagnosticUsbConsoleReady() || now-lastAttempt<2000)return;
    lastAttempt=now;++sequence;
    const auto basic=deviceResources(false);
    constexpr unsigned caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    const auto minimum=heap_caps_get_minimum_free_size(caps);
    const auto largest=heap_caps_get_largest_free_block(caps);
    const auto stack=uxTaskGetStackHighWaterMark(nullptr);
    char line[384];
    const auto size=std::snprintf(line,sizeof line,
        "H1 ms=%" PRIu32 " seq=%" PRIu32 " ctx=%" PRIu32 " try=%" PRIu32
        " phase=%u ready=%u fps=%d cpu=%d free=%zu min=%zu largest=%zu stack=%u"
        " rssi=%d audio=%u play_drop=%" PRIu32 " cap_drop=%" PRIu32
        " q_req=%u cap_req=%u rx_sampled=%u rx=%" PRIu64 " usb_drop=%" PRIu32
        " cpu0=%d cpu1=%d cpu_us=%" PRIu64 " pres_stack=%d\n",
        now,sequence,sample.context,sample.attempt,unsigned(sample.phase),unsigned(sample.ready),
        sample.fps,basic.cpuPercent,basic.freeInternalBytes,minimum,largest,unsigned(stack),
        sample.rssi,unsigned(sample.audioFault),sample.playbackDrops,sample.captureDrops,
        unsigned(sample.qualityRequested),unsigned(sample.fpsCapRequested),unsigned(sample.receiveSampled),
        sample.receiveSampled?sample.receivedBytes:std::uint64_t(0),drops,
        basic.cpuCore0Percent,basic.cpuCore1Percent,basic.sampledUs,sample.presentationStackFree);
    if(size<=0 || static_cast<std::size_t>(size)>=sizeof line
        || !tryWriteDiagnosticUsb(line,static_cast<std::size_t>(size)))++drops;
}
} // namespace csos
#endif
