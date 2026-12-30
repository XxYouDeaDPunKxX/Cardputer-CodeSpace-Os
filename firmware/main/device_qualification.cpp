#include "device_qualification.hpp"
#include "csos/board.hpp"
#include "csos/external_devices.hpp"

#include <cstdio>
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
constexpr unsigned StripRows = 6;
// Retain static storage even if a failed transfer makes this workload stop.
DMA_ATTR std::uint8_t strip[csos::ExternalDisplay::Width * StripRows * 2];

void fillStrip(unsigned top) {
    for (unsigned dy = 0; dy < StripRows; ++dy) {
        for (unsigned x = 0; x < csos::ExternalDisplay::Width; ++x) {
            const auto y = top + dy;
            std::uint16_t color = y < 120 ? (x < 160 ? 0xF800 : 0x07E0)
                                          : (x < 160 ? 0x001F : 0xFFFF);
            if (x == 0 || x == 319 || y == 0 || y == 239) color = 0;
            const auto offset = (dy * csos::ExternalDisplay::Width + x) * 2;
            strip[offset] = color >> 8;
            strip[offset + 1] = color & 0xFF;
        }
    }
}

void showFault(const char* detail) {
    ESP_LOGE("qualification", "%s", detail);
    csos::showBoardStatus("CS OS: device fault", detail);
}
}

void runDeviceQualification() {
    auto& display = csos::externalDisplay();
    if (display.initialize() != csos::DisplayResult::Ok) {
        showFault("External device init failed.\nCheck diagnostic console.");
        return;
    }
    csos::showBoardStatus("CS OS: device check", "Drawing TFT test pattern.\nSetup/calibration pending.");
    unsigned nextRow = 0;
    unsigned keyDown = 0, keyUp = 0;
    std::int64_t submittedAt = 0, lastStatusAt = 0;
    for (;;) {
        const auto key = csos::pollBoard();
        if (key.kind == csos::KeypadKind::Pressed) ++keyDown;
        if (key.kind == csos::KeypadKind::Released) ++keyUp;
        if (key.kind == csos::KeypadKind::Reset) {
            showFault("Keyboard history lost.\nRestart/check console.");
            return;
        }
        const auto now = esp_timer_get_time();
        const auto completion = display.pollCompletion();
        if (completion == csos::DisplayResult::Busy) {
            if (now - submittedAt > 2000000) {
                // No cleanup/reuse of a buffer whose completion is unknown.
                showFault("TFT transfer timed out.\nRestart/check console.");
                return;
            }
        } else if (completion != csos::DisplayResult::Ok) {
            showFault("TFT owner failed.\nCheck diagnostic console.");
            return;
        } else if (nextRow < csos::ExternalDisplay::Height) {
            fillStrip(nextRow);
            if (display.present({0, static_cast<int>(nextRow), csos::ExternalDisplay::Width, StripRows},
                                strip, sizeof strip) != csos::DisplayResult::Ok) {
                showFault("TFT submission failed.\nCheck diagnostic console.");
                return;
            }
            nextRow += StripRows;
            submittedAt = now;
        } else {
            csos::RawTouch point;
            const auto result = display.readTouch(point);
            if (result == csos::DisplayResult::Fault) {
                showFault("Raw touch read failed.\nCheck diagnostic console.");
                return;
            }
            if (now - lastStatusAt >= 200000) {
                char detail[100];
                if (result == csos::DisplayResult::Invalid) {
                    std::snprintf(detail, sizeof detail, "Invalid raw touch sample.\nCalibration pending.");
                } else if (point.pressed) {
                    std::snprintf(detail, sizeof detail, "Raw touch: %u, %u\nPressure: %u\nKeys: %u down / %u up\nCalibration pending.",
                                  point.x, point.y, point.pressure, keyDown, keyUp);
                } else {
                    std::snprintf(detail, sizeof detail, "TFT pattern transferred.\nTouch: released\nKeys: %u down / %u up\nSetup/calibration pending.",
                                  keyDown, keyUp);
                }
                csos::showBoardStatus("CS OS: device check", detail);
                lastStatusAt = now;
            }
        }
        // Physical key content is never written to diagnostic output.
        const TickType_t delay = pdMS_TO_TICKS(10);
        vTaskDelay(delay ? delay : 1);
    }
}
