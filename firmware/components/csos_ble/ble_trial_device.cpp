#include "csos/ble_trial_device.hpp"
#include "csos/ble_controller.hpp"
#include "csos/diagnostic_usb_console.hpp"
#include "csos/admission_probe_device.hpp"
#include "esp_bt.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <atomic>
#include <cstdio>
#include <cinttypes>

namespace csos {
namespace {
constexpr std::uint32_t CompletionValid = 1u << 24;
constexpr unsigned HeapCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
constexpr unsigned WorkerStackBytes = 4096;
static_assert(std::atomic<std::uint32_t>::is_always_lock_free &&
              std::atomic<bool>::is_always_lock_free);
bool same(SessionToken a, SessionToken b) {
    return a.context == b.context && a.attempt == b.attempt;
}
std::uint32_t milliseconds() {
    return std::uint32_t(esp_timer_get_time() / 1000);
}

struct ControllerPort final : BleTrialPort {
    std::atomic<std::uint32_t> epoch{0}, inFlight{0}, completion{0}, reportCount{0};
    std::atomic<bool> invalid{false};
    std::int32_t nativeError = 0;
    bool bound = false;
    bool begin(std::uint32_t run) override;
    bool close() override;
    bool retained() const override { return bleController().state() != BleControllerState::Off; }
    std::int32_t error() const override { return nativeError; }
    bool available() override { return esp_vhci_host_check_send_available(); }
    void send(const std::uint8_t *data, std::size_t size) override {
        esp_vhci_host_send_packet(const_cast<std::uint8_t *>(data), std::uint16_t(size));
    }
    bool receive(BleTrialEvent &event) override {
        event = {};
        event.run = epoch.load(std::memory_order_acquire);
        if (invalid.exchange(false)) {
            event.malformed = true;
            return true;
        }
        const auto value = completion.exchange(0, std::memory_order_acq_rel);
        if (!value)
            return false;
        event.opcode = std::uint16_t(value);
        event.status = std::uint8_t(value >> 16);
        return true;
    }
    std::uint32_t reports() const override { return reportCount.load(std::memory_order_relaxed); }
};
ControllerPort controller;
void readyCallback() {
}
int discardCallback(std::uint8_t *, std::uint16_t) {
    return 0;
}
int receiveCallback(std::uint8_t *data, std::uint16_t size) {
    controller.inFlight.fetch_add(1, std::memory_order_acq_rel);
    const auto run = controller.epoch.load(std::memory_order_acquire);
    if (run) {
        const auto packet = decodeBleTrialPacket(data, size);
        if (controller.epoch.load(std::memory_order_acquire) == run) {
            if (packet.malformed)
                controller.invalid.store(true, std::memory_order_release);
            controller.reportCount.fetch_add(packet.reports, std::memory_order_relaxed);
            if (packet.hasCompletion) {
                std::uint32_t empty = 0;
                const auto value = CompletionValid | std::uint32_t(packet.completion.status) << 16 |
                                   packet.completion.opcode;
                if (!controller.completion.compare_exchange_strong(empty, value,
                                                                   std::memory_order_release))
                    controller.invalid.store(true, std::memory_order_release);
            }
        }
    }
    controller.inFlight.fetch_sub(1, std::memory_order_release);
    return 0;
}
const esp_vhci_host_callback_t callbackTable{readyCallback, receiveCallback};
const esp_vhci_host_callback_t detachedCallbacks{readyCallback, discardCallback};

bool ControllerPort::begin(std::uint32_t run) {
    nativeError = 0;
    completion = 0;
    reportCount = 0;
    invalid = false;
    if (!bleController().begin()) {
        nativeError = bleController().lastError();
        return false;
    }
    epoch.store(run, std::memory_order_release);
    nativeError = esp_vhci_host_register_callback(&callbackTable);
    bound = nativeError == ESP_OK;
    if (!bound)
        epoch.store(0, std::memory_order_release);
    return bound;
}
bool ControllerPort::close() {
    epoch.store(0, std::memory_order_release);
    if (bound) {
        nativeError = esp_vhci_host_register_callback(&detachedCallbacks);
        if (nativeError != ESP_OK)
            return false;
        bound = false;
    }
    // Both callback tables/storage have firmware lifetime. Never free them or
    // deinit while an already-entered callback still accesses this owner.
    const auto started = milliseconds();
    while (inFlight.load(std::memory_order_acquire) != 0 && milliseconds() - started < 100)
        vTaskDelay(pdMS_TO_TICKS(1));
    if (inFlight.load(std::memory_order_acquire) != 0) {
        nativeError = ESP_ERR_TIMEOUT;
        return false;
    }
    if (!bleController().close()) {
        nativeError = bleController().lastError();
        return false;
    }
    completion = 0;
    invalid = false;
    return true;
}

portMUX_TYPE gate = portMUX_INITIALIZER_UNLOCKED;
TaskHandle_t worker = nullptr;
BleTrial trial{controller};
BleTrialSnapshot published{};
SessionToken current{}, queuedSession{}, stopSession{};
BleTrialCommand queued = BleTrialCommand::Start;
bool sessionReady = false, pending = false, stopping = false;
std::uint32_t usbDrops = 0;
std::uint32_t phaseAt = 0;
std::atomic<std::uint32_t> lateOperations{0};
bool lateRecorded = false;

void publish(BleTrialSnapshot view) {
    portENTER_CRITICAL(&gate);
    const bool changed=view.status.phase != published.status.phase || view.run != published.run;
    if (changed) {
        phaseAt = milliseconds();
        lateRecorded = false;
    }
    published = view;
    portEXIT_CRITICAL(&gate);
    if(changed)admissionProbePhase(view.run,static_cast<std::uint8_t>(view.status.phase));
}

void observation(const BleTrialSnapshot &view, unsigned point = 0) {
    char line[384];
    const auto count =
        std::snprintf(line, sizeof line,
                      "B1 ms=%" PRIu32 " ctx=%" PRIu32 " try=%" PRIu32 " run=%" PRIu32
                      " phase=%u point=%u err=%" PRId32 " op=%u hci=%u reports=%" PRIu32
                      " malformed=%" PRIu32 " timeouts=%" PRIu32 " free=%zu min=%zu largest=%zu"
                      " dma=%zu stack=%u worker_bytes=%u usb_drop=%" PRIu32 " late=%" PRIu32 "\n",
                      milliseconds(), view.session.context, view.session.attempt, view.run,
                      unsigned(view.status.phase), point, view.nativeError, unsigned(view.opcode),
                      unsigned(view.hciStatus), view.status.reports, view.malformed, view.timeouts,
                      heap_caps_get_free_size(HeapCaps), heap_caps_get_minimum_free_size(HeapCaps),
                      heap_caps_get_largest_free_block(HeapCaps),
                      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
                      worker ? unsigned(uxTaskGetStackHighWaterMark(worker)) : 0u, WorkerStackBytes,
                      usbDrops, lateOperations.load(std::memory_order_relaxed));
    if (count <= 0 || std::size_t(count) >= sizeof line ||
        !tryWriteDiagnosticUsb(line, std::size_t(count)))
        ++usbDrops;
}
void run(void *) {
    std::uint32_t observedAt = 0;
    auto observedPhase = BleTrialPhase::Off;
    for (;;) {
        BleTrialCommand command{};
        SessionToken requested{}, active{}, cancelled{};
        bool have = false, stop = false, ready = false;
        portENTER_CRITICAL(&gate);
        active = current;
        ready = sessionReady;
        have = pending;
        command = queued;
        requested = queuedSession;
        pending = false;
        stop = stopping;
        cancelled = stopSession;
        stopping = false;
        portEXIT_CRITICAL(&gate);
        const auto now = milliseconds();
        bool newRun = false;
        if (have && ready && same(active, requested))
            newRun = trial.request(command, requested, now) && command == BleTrialCommand::Start;
        auto view = trial.snapshot();
        if (!ready || !same(active, view.session) || (stop && same(cancelled, view.session)))
            trial.sessionClosed(view.session);
        publish(trial.snapshot());
        if (newRun)
            observation(trial.snapshot(), 1); // Worker allocated; SDK init has not run.
        trial.tick(now);
        view = trial.snapshot();
        publish(view);
        if (view.run && (view.status.phase != observedPhase || now - observedAt >= 2000)) {
            observation(view);
            observedAt = now;
            observedPhase = view.status.phase;
        }
        const auto phase = view.status.phase;
        const bool idle = phase == BleTrialPhase::Off || phase == BleTrialPhase::StartFailed ||
                          phase == BleTrialPhase::RestartRequired;
        // Native task notification wakes explicit requests without polling an
        // inactive controller or reserving a separate command queue.
        ulTaskNotifyTake(pdTRUE, idle ? portMAX_DELAY : pdMS_TO_TICKS(10));
    }
}
} // namespace

void serviceBleTrialDevice(SessionToken session, bool ready) {
    portENTER_CRITICAL(&gate);
    current = session;
    sessionReady = ready;
    const bool late = (published.status.phase == BleTrialPhase::Starting ||
                       published.status.phase == BleTrialPhase::Stopping) &&
                      milliseconds() - phaseAt >= 5000;
    if (late) {
        stopping = true;
        stopSession = published.session;
        if (!lateRecorded) {
            ++lateOperations;
            lateRecorded = true;
        }
    }
    if (published.run && milliseconds() - published.startedAt >= 180000 &&
        published.status.phase != BleTrialPhase::Off &&
        published.status.phase != BleTrialPhase::StartFailed) {
        stopping = true;
        stopSession = published.session;
    }
    portEXIT_CRITICAL(&gate);
}
BleTrialStatus bleTrialDeviceStatus() {
    portENTER_CRITICAL(&gate);
    auto status = published.status;
    if ((status.phase == BleTrialPhase::Starting || status.phase == BleTrialPhase::Stopping) &&
        milliseconds() - phaseAt >= 5000)
        status.phase = BleTrialPhase::RestartRequired;
    portEXIT_CRITICAL(&gate);
    return status;
}
bool requestBleTrialDevice(BleTrialCommand command, SessionToken session) {
    portENTER_CRITICAL(&gate);
    const bool ready = sessionReady && same(current, session);
    const auto phase = published.status.phase;
    const bool start = command == BleTrialCommand::Start;
    const bool stop = command == BleTrialCommand::Stop;
    const bool admitted =
        ready && (!pending || stop) &&
        (start ? (phase == BleTrialPhase::Off || phase == BleTrialPhase::StartFailed)
         : command == BleTrialCommand::Scan
             ? phase == BleTrialPhase::On
             : phase != BleTrialPhase::Off && phase != BleTrialPhase::StartFailed &&
                   phase != BleTrialPhase::RestartRequired);
    portEXIT_CRITICAL(&gate);
    if (!admitted)
        return false;
    if (!worker) {
        // App is the sole request producer. The worker remains dormant after
        // Stop, including its measured stack; never delete an SDK call's task.
        // Keep even a slow SDK operation off the core1 App/HUD owner. Existing
        // core0 radio/RX/audio tasks retain priority over this diagnostic work.
        if (xTaskCreatePinnedToCore(run, "csos_ble_trial", WorkerStackBytes, nullptr, 1, &worker,
                                    0) != pdPASS) {
            portENTER_CRITICAL(&gate);
            published.status.phase = BleTrialPhase::StartFailed;
            published.nativeError = ESP_ERR_NO_MEM;
            published.session = session;
            published.startedAt = milliseconds();
            portEXIT_CRITICAL(&gate);
            observation(published);
            return false;
        }
    }
    portENTER_CRITICAL(&gate);
    if (!stop) {
        queued = command;
        queuedSession = session;
        pending = true;
    }
    if (start) {
        published.status.phase = BleTrialPhase::Starting;
        phaseAt = milliseconds();
        lateRecorded = false;
    }
    if (stop) {
        stopping = true;
        stopSession = session;
    }
    portEXIT_CRITICAL(&gate);
    xTaskNotifyGive(worker);
    return true;
}
} // namespace csos
