#pragma once
#include "sdkconfig.h"
#include <cstddef>
namespace csos {
#if CONFIG_CSOS_MICROPHONE_TRACE || CONFIG_CSOS_USB_HEALTH
// Boot/app owner only. Driver/VFS ownership lasts for this firmware boot;
// stopping an observation never discards the console TX ring.
bool initializeDiagnosticUsbConsole();
bool diagnosticUsbConsoleReady();
#else
inline bool initializeDiagnosticUsbConsole(){return false;}
inline bool diagnosticUsbConsoleReady(){return false;}
#endif
#if CONFIG_CSOS_USB_HEALTH
// Best-effort complete record acceptance, not proof of physical host receipt.
bool tryWriteDiagnosticUsb(const char*,std::size_t);
#else
inline bool tryWriteDiagnosticUsb(const char*,std::size_t){return false;}
#endif
} // namespace csos
