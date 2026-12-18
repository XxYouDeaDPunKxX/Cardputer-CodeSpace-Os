#include "csos/ble_trial_device.hpp"
#include "esp_bt.h"
#include "freertos/task.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);                      \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)
using namespace csos;
namespace {
constexpr SessionToken session{12, 34};
esp_bt_controller_status_t sdk = ESP_BT_CONTROLLER_STATUS_IDLE;
const esp_vhci_host_callback_t *callback = nullptr;
void (*worker)(void *) = nullptr;
std::uint32_t now = 100;
unsigned created = 0, enabled = 0, disabled = 0;
unsigned beforeInitSamples = 0;
unsigned notifications = 0, lastWait = 0;
int workerCore = -1;
unsigned workerPriority = 0;
bool refuseTask = false, stopInInit = false, refuseUsb = false, lateInit = false;
std::string log;
std::vector<std::uint16_t> commands;
struct Yield {};
void pump(unsigned steps = 1) {
    CHECK(worker);
    for (unsigned n = 0; n < steps; ++n) {
        try {
            worker(nullptr);
        } catch (const Yield &) {
        }
    }
}
void until(BleTrialPhase phase) {
    for (unsigned n = 0; n < 20 && bleTrialDeviceStatus().phase != phase; ++n)
        pump();
    CHECK(bleTrialDeviceStatus().phase == phase);
}
} // namespace
std::int64_t esp_timer_get_time() {
    return std::int64_t(now) * 1000;
}
std::size_t heap_caps_get_free_size(unsigned) {
    return 30000;
}
std::size_t heap_caps_get_minimum_free_size(unsigned) {
    return 18000;
}
std::size_t heap_caps_get_largest_free_block(unsigned) {
    return 16000;
}
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t) {
    return 512;
}
int xTaskCreate(void (*entry)(void *), const char *, unsigned bytes, void *, unsigned priority,
                TaskHandle_t *task) {
    workerPriority = priority;
    CHECK(bytes == 4096);
    ++created;
    if (refuseTask)
        return 0;
    worker = entry;
    *task = &created;
    return pdPASS;
}
int xTaskCreatePinnedToCore(void (*entry)(void *), const char *name, unsigned bytes, void *arg,
                            unsigned priority, TaskHandle_t *task, int core) {
    workerCore = core;
    return xTaskCreate(entry, name, bytes, arg, priority, task);
}
void vTaskDelay(unsigned ms) {
    now += ms;
    throw Yield{};
}
void xTaskNotifyGive(TaskHandle_t) {
    ++notifications;
}
unsigned ulTaskNotifyTake(int clear, unsigned ticks) {
    CHECK(clear == pdTRUE);
    lastWait = ticks;
    if (notifications) {
        const auto result = notifications;
        notifications = 0;
        return result;
    }
    if (ticks != portMAX_DELAY)
        now += ticks;
    throw Yield{};
}
namespace csos {
bool tryWriteDiagnosticUsb(const char *line, std::size_t size) {
    if (std::string(line, size).find(" point=1 ") != std::string::npos) {
        CHECK(sdk == ESP_BT_CONTROLLER_STATUS_IDLE && enabled == disabled);
        ++beforeInitSamples;
    }
    if (refuseUsb)
        return false;
    log.append(line, size);
    return true;
}
} // namespace csos
esp_bt_controller_status_t esp_bt_controller_get_status() {
    return sdk;
}
esp_err_t esp_bt_controller_init(esp_bt_controller_config_t *) {
    CHECK(sdk == ESP_BT_CONTROLLER_STATUS_IDLE);
    if (stopInInit)
        CHECK(requestBleTrialDevice(BleTrialCommand::Stop, session));
    if (lateInit) {
        now += 6000;
        serviceBleTrialDevice(session, true);
        CHECK(bleTrialDeviceStatus().phase == BleTrialPhase::RestartRequired);
    }
    sdk = ESP_BT_CONTROLLER_STATUS_INITED;
    return ESP_OK;
}
esp_err_t esp_bt_controller_enable(esp_bt_mode_t) {
    sdk = ESP_BT_CONTROLLER_STATUS_ENABLED;
    ++enabled;
    return ESP_OK;
}
esp_err_t esp_bt_controller_disable() {
    CHECK(sdk == ESP_BT_CONTROLLER_STATUS_ENABLED);
    sdk = ESP_BT_CONTROLLER_STATUS_INITED;
    ++disabled;
    return ESP_OK;
}
esp_err_t esp_bt_controller_deinit() {
    CHECK(sdk == ESP_BT_CONTROLLER_STATUS_INITED);
    sdk = ESP_BT_CONTROLLER_STATUS_IDLE;
    callback = nullptr;
    return ESP_OK;
}
bool esp_vhci_host_check_send_available() {
    return true;
}
esp_err_t esp_vhci_host_register_callback(const esp_vhci_host_callback_t *value) {
    callback = value;
    return ESP_OK;
}
void esp_vhci_host_send_packet(std::uint8_t *packet, std::uint16_t size) {
    CHECK(size >= 4 && callback);
    const auto opcode = std::uint16_t(packet[1] | packet[2] << 8);
    commands.push_back(opcode);
    std::uint8_t complete[]{4, 14, 4, 1, packet[1], packet[2], 0};
    callback->notify_host_recv(complete, sizeof complete);
}
int main(int argc, char **argv) {
    CHECK(argc == 2);
    const std::string mode = argv[1];
    CHECK(!requestBleTrialDevice(BleTrialCommand::Start, session) && !created);
    serviceBleTrialDevice(session, true);
    if (mode == "task-refusal") {
        refuseTask = true;
        CHECK(!requestBleTrialDevice(BleTrialCommand::Start, session));
        CHECK(bleTrialDeviceStatus().phase == BleTrialPhase::StartFailed && !enabled);
        CHECK(log.find("err=257") != std::string::npos && log.find("stack=0") != std::string::npos);
        CHECK(log.find("ctx=12 try=34") != std::string::npos);
    } else if (mode == "queued-stop" || mode == "init-stop" || mode == "late-init") {
        stopInInit = mode == "init-stop";
        lateInit = mode == "late-init";
        CHECK(requestBleTrialDevice(BleTrialCommand::Start, session));
        if (!stopInInit && !lateInit)
            CHECK(requestBleTrialDevice(BleTrialCommand::Stop, session));
        pump(8);
        CHECK(bleTrialDeviceStatus().phase == BleTrialPhase::Off);
        CHECK(enabled == disabled && enabled == unsigned(stopInInit || lateInit));
        CHECK(commands.empty());
    } else if (mode == "cycle" || mode == "usb-refusal") {
        refuseUsb = mode == "usb-refusal";
        for (unsigned n = 0; n < 2; ++n) {
            CHECK(requestBleTrialDevice(BleTrialCommand::Start, session));
            CHECK(!requestBleTrialDevice(BleTrialCommand::Start, session));
            until(BleTrialPhase::On);
            CHECK(requestBleTrialDevice(BleTrialCommand::Scan, session));
            until(BleTrialPhase::Scanning);
            now += 15000;
            until(BleTrialPhase::On);
            CHECK(bleTrialDeviceStatus().scanCompleted);
            serviceBleTrialDevice(session, false);
            pump(3);
            CHECK(bleTrialDeviceStatus().phase == BleTrialPhase::Off &&
                  sdk == ESP_BT_CONTROLLER_STATUS_IDLE);
            serviceBleTrialDevice(session, true);
        }
        CHECK(created == 1 && enabled == 2 && disabled == 2);
        CHECK(beforeInitSamples == 2);
        CHECK(lastWait == portMAX_DELAY);
        CHECK(refuseUsb ? log.empty() : log.find("B1 ") != std::string::npos);
    } else
        CHECK(false);
    CHECK(workerCore == 0 && workerPriority == 1);
    std::printf("PASS actual BLE worker/callback/SDK seam: %s\n", argv[1]);
}
