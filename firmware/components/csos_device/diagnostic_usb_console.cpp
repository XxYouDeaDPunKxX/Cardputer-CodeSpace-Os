#include "csos/diagnostic_usb_console.hpp"
#if CONFIG_CSOS_MICROPHONE_TRACE || CONFIG_CSOS_USB_HEALTH
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include <atomic>
#if CONFIG_CSOS_USB_HEALTH
#include <cstdio>
#endif
namespace csos {
namespace {std::atomic<bool> consoleOwned{false};}
bool diagnosticUsbConsoleReady(){return consoleOwned.load(std::memory_order_acquire);}
bool initializeDiagnosticUsbConsole(){
    if(diagnosticUsbConsoleReady())return true;
    if(usb_serial_jtag_is_driver_installed())return false;
    usb_serial_jtag_driver_config_t config{};
    config.tx_buffer_size=2048;config.rx_buffer_size=128;
    if(usb_serial_jtag_driver_install(&config)!=ESP_OK)return false;
    usb_serial_jtag_vfs_use_driver();
    consoleOwned.store(true,std::memory_order_release);return true;
}
#if CONFIG_CSOS_USB_HEALTH
bool tryWriteDiagnosticUsb(const char* line,std::size_t size){
    if(!diagnosticUsbConsoleReady() || !line || !size || ftrylockfile(stdout)!=0)return false;
    const auto accepted=usb_serial_jtag_write_bytes(line,size,0);
    funlockfile(stdout);
    return accepted==static_cast<int>(size);
}
#endif
} // namespace csos
#endif
