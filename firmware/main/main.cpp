#include "csos/board.hpp"
#include "device_qualification.hpp"
#include "application.hpp"
#include "sdkconfig.h"
#include "csos/diagnostic_usb_console.hpp"
#include "csos/admission_probe_device.hpp"
#include "esp_log.h"

extern "C" void app_main() {
#if CONFIG_CSOS_MICROPHONE_TRACE || CONFIG_CSOS_USB_HEALTH
    if(!csos::initializeDiagnosticUsbConsole())
#if CONFIG_CSOS_MICROPHONE_TRACE
        ESP_LOGW("csos", "Microphone trace USB console unavailable");
#else
        ESP_LOGW("csos", "USB health console unavailable");
#endif
#endif
    if(!csos::initializeAdmissionProbe())
        ESP_LOGW("csos", "Admission probes unavailable");
    ESP_LOGI("csos", "Native Cardputer startup");
    if (!csos::initializeBoard()) {
        ESP_LOGE("csos", "Board initialization failed; board_fault=%u keypad_fault=%u",
                 static_cast<unsigned>(csos::boardFault()),
                 static_cast<unsigned>(csos::keyboardFault()));
        csos::showBoardStatus("CS OS: hardware fault", "Check diagnostic console.");
        return;
    }
#if CONFIG_CSOS_DEVICE_QUALIFICATION
    csos::showBoardStatus("CS OS: board check", "HUD and keypad initialized.\nPhysical qualification pending.");
    runDeviceQualification();
#else
    runApplication();
#endif
}
