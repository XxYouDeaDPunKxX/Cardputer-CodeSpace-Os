#include "csos/diagnostic_usb_console.hpp"
#include "csos/usb_health_device.hpp"
int main(){csos::usbHealthSample(2000,{});return csos::initializeDiagnosticUsbConsole() || csos::diagnosticUsbConsoleReady() || csos::tryWriteDiagnosticUsb("x",1);}
