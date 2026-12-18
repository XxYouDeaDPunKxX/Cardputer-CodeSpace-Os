#include "csos/device_resources.hpp"
#include "csos/cpu_window.hpp"
#include "driver/temperature_sensor.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include <cmath>

#if !CONFIG_FREERTOS_RUN_TIME_STATS_USING_ESP_TIMER
#error Device CPU measurements require ESP_TIMER runtime statistics
#endif
static_assert(sizeof(TaskStatus_t::ulRunTimeCounter) == sizeof(std::uint64_t),
              "Device CPU measurements require U64 runtime statistics");

namespace csos {
namespace {
constexpr unsigned heapCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
constexpr std::uint64_t second = 1000000;
struct Resources {
    DeviceResourceSnapshot snapshot;
    CpuWindow cpu;
    TaskHandle_t mainTask = nullptr;
    temperature_sensor_handle_t sensor = nullptr; // Firmware lifetime, disabled between readings.
    std::uint64_t temperatureAt = 0, disableAt = 0;
    bool temperatureAttempted = false, sensorEnabled = false;

    void temperature(std::uint64_t now) {
        if (sensorEnabled) {
            // A failed disable keeps ownership. Retry cleanup before any read or enable.
            if (now >= disableAt && now - disableAt < second) return;
            disableAt = now;
            snapshot.temperatureError = temperature_sensor_disable(sensor);
            if (snapshot.temperatureError == ESP_OK) sensorEnabled = false;
            return;
        }
        if (temperatureAttempted && now >= temperatureAt && now - temperatureAt < 5 * second) return;
        temperatureAt = now; temperatureAttempted = true;
        snapshot.temperatureUs = now; snapshot.chipTemperatureValid = false;
        if (!sensor) {
            temperature_sensor_config_t config{};
            config.range_min = -10; config.range_max = 80;
            config.clk_src = TEMPERATURE_SENSOR_CLK_SRC_DEFAULT;
            snapshot.temperatureError = temperature_sensor_install(&config,&sensor);
            if (snapshot.temperatureError != ESP_OK) return;
        }
        snapshot.temperatureError = temperature_sensor_enable(sensor);
        if (snapshot.temperatureError != ESP_OK) return;
        sensorEnabled = true;
        float celsius = 0;
        const auto read = temperature_sensor_get_celsius(sensor,&celsius);
        disableAt = now;
        const auto disable = temperature_sensor_disable(sensor);
        if (disable == ESP_OK) sensorEnabled = false;
        snapshot.temperatureError = disable != ESP_OK ? disable : read;
        if (snapshot.temperatureError != ESP_OK) return;
        if (!std::isfinite(celsius) || celsius < -10 || celsius > 80) {
            snapshot.temperatureError = ESP_ERR_INVALID_RESPONSE;
            return;
        }
        snapshot.chipCelsius = celsius; snapshot.chipTemperatureValid = true;
    }
};
Resources resources;
} // namespace

DeviceResourceSnapshot deviceResources(bool detailed) {
    auto& r = resources;
    const auto clock = esp_timer_get_time();
    if (clock < 0) { r.snapshot = {}; r.cpu = {}; return r.snapshot; }
    const auto now = static_cast<std::uint64_t>(clock);
    if (r.snapshot.available && now < r.snapshot.sampledUs) { r.snapshot = {}; r.cpu = {}; }
    if (!r.mainTask) r.mainTask = xTaskGetCurrentTaskHandle();
    if (!r.snapshot.available || now - r.snapshot.sampledUs >= second) {
        const auto idle0 = xTaskGetIdleTaskHandleForCore(0), idle1 = xTaskGetIdleTaskHandleForCore(1);
        if (idle0 && idle1) {
            TaskStatus_t first{}, secondIdle{};
            vTaskGetInfo(idle0,&first,pdFALSE,eInvalid);
            vTaskGetInfo(idle1,&secondIdle,pdFALSE,eInvalid);
            r.cpu.sample(now,first.ulRunTimeCounter,secondIdle.ulRunTimeCounter);
        } else r.cpu = {};
        r.snapshot.cpuPercent = r.cpu.percent();
        r.snapshot.cpuCore0Percent=r.cpu.corePercent(0);r.snapshot.cpuCore1Percent=r.cpu.corePercent(1);
        r.snapshot.freeInternalBytes = heap_caps_get_free_size(heapCaps);
        r.snapshot.available = true; r.snapshot.sampledUs = now;
    }
    if (detailed) {
        if (!r.snapshot.detailedAvailable || now - r.snapshot.detailedUs >= second) {
            r.snapshot.minimumInternalBytes = heap_caps_get_minimum_free_size(heapCaps);
            r.snapshot.largestInternalBytes = heap_caps_get_largest_free_block(heapCaps);
            // IDF watermark units are bytes. Query only the owning app task on demand.
            r.snapshot.mainStackFreeBytes = uxTaskGetStackHighWaterMark(r.mainTask);
            r.snapshot.resetReason = static_cast<int>(esp_reset_reason());
            r.snapshot.detailedAvailable = true; r.snapshot.detailedUs = now;
        }
        r.temperature(now);
    }
    return r.snapshot;
}
} // namespace csos
