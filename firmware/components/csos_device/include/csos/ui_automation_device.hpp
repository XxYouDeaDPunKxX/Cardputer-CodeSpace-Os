#pragma once
#include "sdkconfig.h"
#include "csos/keypad.hpp"
namespace csos {
struct UiAutomationSnapshot {
    // Same view families as the real local application; calibration8/desktop9.
    unsigned type=0,page=0,item=0,part=0;
    std::uint32_t revision=0;
};
#if CONFIG_CSOS_UI_AUTOMATION
KeypadSample uiAutomationPoll(KeypadSample physical,std::uint32_t now);
bool uiAutomationPending();
void uiAutomationObserve(const UiAutomationSnapshot&);
#else
inline KeypadSample uiAutomationPoll(KeypadSample physical,std::uint32_t) {return physical;}
inline bool uiAutomationPending() {return false;}
inline void uiAutomationObserve(const UiAutomationSnapshot&) {}
#endif
}
