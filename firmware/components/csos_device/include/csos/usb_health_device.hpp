#pragma once
#include "sdkconfig.h"
#include <cstdint>
namespace csos {
struct UsbHealthSnapshot {
    std::uint32_t context=0,attempt=0;
    std::uint8_t phase=0;
    bool ready=false;
    int fps=-1,rssi=-128,presentationStackFree=-1;
    std::uint8_t audioFault=0;
    std::uint32_t playbackDrops=0,captureDrops=0;
    std::uint8_t qualityRequested=255,fpsCapRequested=255;
    bool receiveSampled=false;
    std::uint64_t receivedBytes=0;
};
#if CONFIG_CSOS_USB_HEALTH
// App task only, outside critical sections. One attempt/2000ms, no catch-up.
void usbHealthSample(std::uint32_t now,const UsbHealthSnapshot&);
#else
inline void usbHealthSample(std::uint32_t,const UsbHealthSnapshot&){}
#endif
} // namespace csos
