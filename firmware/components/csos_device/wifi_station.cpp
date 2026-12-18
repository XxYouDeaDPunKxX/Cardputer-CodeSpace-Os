#include "csos/wifi_station.hpp"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <cstring>

namespace csos {
namespace {
enum class Phase { Stopped, ScanOnly, Starting, Connecting, Online, Stopping, Failed };
struct Lock {
    portMUX_TYPE& mux;
    explicit Lock(portMUX_TYPE& value) : mux(value) { portENTER_CRITICAL(&mux); }
    ~Lock() { portEXIT_CRITICAL(&mux); }
};

class NativeStation final : public StationPort, public WifiScanPort {
public:
    bool initialize();
    bool stop(std::uint32_t attempt) override;
    bool start(const WifiProfile&, std::uint32_t attempt) override;
    StationObservation poll();
    bool start(std::uint32_t request, std::uint32_t now, const WifiScanKnown&) override;
    void cancel(std::uint32_t request) override;
    WifiScanSnapshot observe(std::uint32_t now) override;
    WifiStationDiagnostic diagnostic() { Lock lock(mux_); return diagnostic_; }
private:
    static void callback(void* self, esp_event_base_t base, std::int32_t id, void* data) {
        static_cast<NativeStation*>(self)->event(base, id, data);
    }
    void event(esp_event_base_t, std::int32_t, void*);
    void fail(std::uint32_t attempt, WifiStationOperation operation, esp_err_t error);
    bool initializationFailed(esp_err_t error);
    void launchScan();
    void scanWorker();
    void finishStop();
    static void scanTask(void* self) {
        static_cast<NativeStation*>(self)->scanWorker();
        vTaskDelete(nullptr);
    }
    void advanceLink() { if (++link_ == 0) ++link_; }
    portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
    esp_netif_t* netif_ = nullptr;
    esp_event_handler_instance_t wifiHandler_ = nullptr, ipHandler_ = nullptr;
    bool initialized_ = false, driverInitialized_ = false, broken_ = false;
    bool netifCoreReady_ = false, eventLoopReady_ = false;
    bool running_ = false, connectPending_ = false, ipPending_ = false, ipLostHint_ = false;
    Phase phase_ = Phase::Stopped;
    std::uint32_t attempt_ = 0, link_ = 0, eventAddress_ = 0, address_ = 0;
    std::int16_t rssi_=-128;
    std::uint8_t channel_=0;
    WifiProfile target_{};
    WifiStationDiagnostic diagnostic_{};
    WifiScanSnapshot scan_{};
    WifiScanKnown scanKnown_{};
    std::uint32_t scanAt_ = 0;
    esp_err_t scanStopError_ = ESP_OK;
    bool scanWorkerActive_ = false, scanCancelled_ = false, scanTimedOut_ = false;
    bool scanRadioReady_ = false, scanBroken_ = false, stopDeferred_ = false;
};

void NativeStation::fail(std::uint32_t attempt, WifiStationOperation operation, esp_err_t error) {
    {
        Lock lock(mux_);
        if (attempt != attempt_) return;
        if (phase_ == Phase::Online) advanceLink();
        phase_ = Phase::Failed;
        connectPending_ = ipPending_ = false;
        diagnostic_.operation = operation; diagnostic_.error = error;
    }
    ESP_LOGE("wifi_station", "operation=%u failed: %s", static_cast<unsigned>(operation), esp_err_to_name(error));
}

bool NativeStation::initializationFailed(esp_err_t error) {
    fail(0, WifiStationOperation::Initialize, error);
    // No start occurs during initialization; callbacks reference this
    // firmware-lifetime owner. Cleanup failures retain resources for safety.
    if (wifiHandler_) {
        const auto result = esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifiHandler_);
        if (result != ESP_OK) { broken_ = true; fail(0, WifiStationOperation::Cleanup, result); return false; }
        wifiHandler_ = nullptr;
    }
    if (ipHandler_) {
        const auto result = esp_event_handler_instance_unregister(IP_EVENT, ESP_EVENT_ANY_ID, ipHandler_);
        if (result != ESP_OK) { broken_ = true; fail(0, WifiStationOperation::Cleanup, result); return false; }
        ipHandler_ = nullptr;
    }
    if (driverInitialized_) {
        const auto result = esp_wifi_deinit();
        if (result != ESP_OK) { broken_ = true; fail(0, WifiStationOperation::Cleanup, result); return false; }
        driverInitialized_ = false;
    }
    if (netif_) {
        const auto result = esp_wifi_clear_default_wifi_driver_and_handlers(netif_);
        if (result != ESP_OK) { broken_ = true; fail(0, WifiStationOperation::Cleanup, result); return false; }
        esp_netif_destroy(netif_); netif_ = nullptr;
    }
    return false;
}

bool NativeStation::initialize() {
    if (initialized_) return true;
    if (broken_) return false;
    esp_err_t error;
    if (!netifCoreReady_) {
        error = esp_netif_init();
        if (error != ESP_OK) { broken_ = true; return initializationFailed(error); }
        netifCoreReady_ = true;
    }
    if (!eventLoopReady_) {
        error = esp_event_loop_create_default();
        if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) return initializationFailed(error);
        eventLoopReady_ = true;
    }
    // Same public composition as the official helper, with checked failures.
    esp_netif_config_t netifConfig = ESP_NETIF_DEFAULT_WIFI_STA();
    netif_ = esp_netif_new(&netifConfig);
    if (!netif_) return initializationFailed(ESP_ERR_NO_MEM);
    error = esp_netif_attach_wifi_station(netif_);
    if (error != ESP_OK) return initializationFailed(error);
    error = esp_wifi_set_default_wifi_sta_handlers();
    if (error != ESP_OK) return initializationFailed(error);
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    config.nvs_enable = 0; // Never load driver-stored credentials from the old product.
    error = esp_wifi_init(&config);
    if (error != ESP_OK) return initializationFailed(error);
    driverInitialized_ = true;
    error = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (error != ESP_OK) return initializationFailed(error);
    error = esp_wifi_set_mode(WIFI_MODE_STA);
    if (error != ESP_OK) return initializationFailed(error);
    error = esp_wifi_set_ps(WIFI_PS_NONE);
    if (error != ESP_OK) return initializationFailed(error);
    error = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, callback, this, &wifiHandler_);
    if (error != ESP_OK) return initializationFailed(error);
    error = esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID, callback, this, &ipHandler_);
    if (error != ESP_OK) return initializationFailed(error);
    {
        Lock lock(mux_);
        phase_ = Phase::Stopped; diagnostic_ = {};
    }
    initialized_ = true;
    return true;
}

bool NativeStation::stop(std::uint32_t attempt) {
    if (!initialized_ || attempt == 0) return false;
    bool running, alreadyStopping;
    {
        Lock lock(mux_);
        alreadyStopping = phase_ == Phase::Stopping;
        if (phase_ == Phase::Online) advanceLink();
        attempt_ = attempt; target_ = {};
        connectPending_ = ipPending_ = ipLostHint_ = false; address_ = eventAddress_ = 0;
        running = running_;
        phase_ = running ? Phase::Stopping : Phase::Stopped;
        diagnostic_ = {};
        scanRadioReady_ = false;
        if (scan_.phase == WifiScanPhase::Pending) {
            scanCancelled_ = true;
            if (!scanWorkerActive_) scan_.phase = WifiScanPhase::Cancelled;
        }
        if (scanWorkerActive_) {
            stopDeferred_ = running;
            return true; // Invalidate now; driver stop waits for worker cleanup.
        }
    }
    if (!running || alreadyStopping) return true;
    const auto error = esp_wifi_stop();
    if (error == ESP_OK) return true; // Wait for STA_STOP before accepting start.
    fail(attempt, WifiStationOperation::Stop, error);
    return false;
}

bool NativeStation::start(const WifiProfile& profile, std::uint32_t attempt) {
    if (!initialized_ || attempt == 0 || !wifiProfileValid(profile)) return false;
    {
        Lock lock(mux_);
        if (phase_ != Phase::Stopped || running_ || scanWorkerActive_) return false;
        attempt_ = attempt; target_ = profile;
        diagnostic_ = {}; phase_ = Phase::Starting;
        connectPending_ = ipPending_ = ipLostHint_ = false; address_ = eventAddress_ = 0;
    }
    wifi_config_t config{};
    std::memcpy(config.sta.ssid, profile.ssid, std::strlen(profile.ssid));
    std::memcpy(config.sta.password, profile.password, std::strlen(profile.password));
    auto error = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (error != ESP_OK) { fail(attempt, WifiStationOperation::Configure, error); return false; }
    error = esp_wifi_start();
    if (error != ESP_OK) { fail(attempt, WifiStationOperation::Start, error); return false; }
    { Lock lock(mux_); running_ = true; }
    return true;
}

void NativeStation::event(esp_event_base_t base, std::int32_t id, void* data) {
    Lock lock(mux_);
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_START && phase_ == Phase::Starting) connectPending_ = true;
        else if (id == WIFI_EVENT_STA_START && phase_ == Phase::ScanOnly) scanRadioReady_ = true;
        else if (id == WIFI_EVENT_STA_STOP) {
            running_ = false; connectPending_ = ipPending_ = false;
            scanRadioReady_ = false;
            if (scan_.phase == WifiScanPhase::Pending) {
                scanCancelled_ = true;
                if (!scanWorkerActive_) {
                    scan_.phase = WifiScanPhase::Failed;
                    scan_.error = ESP_ERR_WIFI_NOT_STARTED;
                }
            }
            if (phase_ == Phase::Stopping) phase_ = Phase::Stopped;
            else if (phase_ != Phase::Stopped) {
                if (phase_ == Phase::Online) advanceLink();
                phase_ = Phase::Failed;
                diagnostic_.operation = WifiStationOperation::Stop;
                diagnostic_.error = ESP_ERR_WIFI_NOT_STARTED;
            }
        } else if (id == WIFI_EVENT_STA_DISCONNECTED && (phase_ == Phase::Connecting || phase_ == Phase::Online)) {
            if (phase_ == Phase::Online) advanceLink();
            phase_ = Phase::Failed; ipPending_ = false;
            diagnostic_.operation = WifiStationOperation::Observe;
            diagnostic_.error = ESP_ERR_WIFI_NOT_CONNECT;
            if (data) diagnostic_.disconnectReason = static_cast<wifi_event_sta_disconnected_t*>(data)->reason;
        }
    } else if (base == IP_EVENT && data && (id == IP_EVENT_STA_GOT_IP || id == IP_EVENT_STA_LOST_IP)) {
        const auto& event = *static_cast<ip_event_got_ip_t*>(data);
        if (event.esp_netif != netif_) return;
        if (id == IP_EVENT_STA_GOT_IP && (phase_ == Phase::Connecting || phase_ == Phase::Online)) {
            eventAddress_ = event.ip_info.ip.addr; ipPending_ = true; ipLostHint_ = false;
        } else if (id == IP_EVENT_STA_LOST_IP && (phase_ == Phase::Connecting || phase_ == Phase::Online)) {
            // Queued IP events are hints. Current interface facts decide
            // readiness; a delayed loss hint cannot discard a recovered link.
            ipPending_ = true; ipLostHint_ = true;
        }
    }
}

StationObservation NativeStation::poll() {
    finishStop();
    bool connect, checkIp;
    bool recheck = false;
    Phase priorPhase;
    std::uint32_t attempt;
    WifiProfile expected;
    {
        Lock lock(mux_);
        connect = connectPending_ && phase_ == Phase::Starting;
        if (connect) { connectPending_ = false; phase_ = Phase::Connecting; }
        priorPhase = phase_; attempt = attempt_;
        checkIp = ipPending_ || phase_ == Phase::Online;
        ipPending_ = false; expected = target_;
    }
    if (connect) {
        const auto error = esp_wifi_connect();
        if (error != ESP_OK) fail(attempt, WifiStationOperation::Connect, error);
    }
    if (initialized_ && checkIp) {
        wifi_ap_record_t ap{}; esp_netif_ip_info_t ip{};
        const auto associated = esp_wifi_sta_get_ap_info(&ap);
        const auto addressed = esp_netif_get_ip_info(netif_, &ip);
        ap.ssid[32] = 0;
        const bool physical = associated == ESP_OK && addressed == ESP_OK && esp_netif_is_netif_up(netif_)
            && ip.ip.addr != 0
            && std::strcmp(reinterpret_cast<const char*>(ap.ssid), expected.ssid) == 0;
        Lock lock(mux_);
        if (attempt == attempt_ && phase_ == priorPhase) {
            if (ipPending_ && (ipLostHint_ || !physical || ip.ip.addr != eventAddress_)) {
                // A newer hint raced this query without a matching current
                // address. Retry next poll; never publish that old snapshot.
                ipPending_ = true; recheck = true;
            } else if (physical && (phase_ == Phase::Online || ip.ip.addr == eventAddress_)) {
                if (phase_ != Phase::Online || address_ != ip.ip.addr) advanceLink();
                address_ = ip.ip.addr; rssi_=ap.rssi; channel_=ap.primary; phase_ = Phase::Online; ipPending_ = false;
            } else if (phase_ == Phase::Online) {
                advanceLink(); phase_ = Phase::Failed;
                diagnostic_.operation = WifiStationOperation::Observe;
                diagnostic_.error = associated != ESP_OK ? associated : addressed != ESP_OK ? addressed : ESP_ERR_INVALID_STATE;
            }
        }
    }
    Lock lock(mux_);
    StationObservation out{};
    out.attempt = attempt_; out.link = link_;
    // A callback may run after verification releases its lock but before this
    // snapshot is copied. An unverified new/lost address cannot publish Online.
    recheck = recheck || (phase_ == Phase::Online && ipPending_ && (ipLostHint_ || eventAddress_ != address_));
    out.phase = recheck ? StationPhase::Starting : phase_ == Phase::Online ? StationPhase::Online : phase_ == Phase::Stopped ? StationPhase::Stopped
        : phase_ == Phase::Failed ? StationPhase::Failed : StationPhase::Starting;
    if (out.phase == StationPhase::Online) {
        std::memcpy(out.ssid, target_.ssid, sizeof out.ssid);out.rssi=rssi_;
        out.channel=channel_;out.address=address_;
    }
    return out;
}

bool NativeStation::start(std::uint32_t request, std::uint32_t now, const WifiScanKnown& known) {
    if (!initialized_ || request == 0) return false;
    if (known.count>WifiProfiles::Capacity) return false;
    for(unsigned i=0;i<known.count;++i)
        if (!known.ssids[i][0] || !std::memchr(known.ssids[i],0,sizeof known.ssids[i])) return false;
    bool startRadio = false;
    {
        Lock lock(mux_);
        if (scanWorkerActive_ || scan_.phase == WifiScanPhase::Pending) return false;
        if (phase_ == Phase::Stopped && !running_) {
            startRadio = true; phase_ = Phase::ScanOnly; scanRadioReady_ = false;
        } else if(phase_==Phase::Failed && running_) {
            // A disconnected station can scan without another start event.
            // Do not connect cached credentials; propagate any SDK state error.
            phase_=Phase::ScanOnly; scanRadioReady_=true;
        } else if (phase_ != Phase::Online && phase_ != Phase::ScanOnly) return false;
        scan_ = {}; scan_.request = request; scanAt_ = now;
        scanKnown_ = known;
        scanStopError_ = ESP_OK;
        scanCancelled_ = scanTimedOut_ = false;
        if (scanBroken_) {
            scan_.phase = WifiScanPhase::Failed;
            scan_.cleanupError = ESP_ERR_INVALID_STATE;
            return true;
        }
        scan_.phase = WifiScanPhase::Pending;
    }
    if (startRadio) {
        const auto error = esp_wifi_start();
        Lock lock(mux_);
        if (error != ESP_OK) {
            scan_.phase = WifiScanPhase::Failed; scan_.error = error;
            phase_ = Phase::Stopped;
        } else running_ = true;
    }
    launchScan();
    return true;
}

void NativeStation::cancel(std::uint32_t request) {
    Lock lock(mux_);
    if (request == 0 || request != scan_.request || scan_.phase != WifiScanPhase::Pending) return;
    scanCancelled_ = true;
    if (!scanWorkerActive_) scan_.phase = WifiScanPhase::Cancelled;
}

void NativeStation::launchScan() {
    {
        Lock lock(mux_);
        if (scan_.phase != WifiScanPhase::Pending || scanWorkerActive_ || scanCancelled_ || scanTimedOut_)
            return;
        if (!running_ || (phase_ != Phase::Online && !(phase_ == Phase::ScanOnly && scanRadioReady_)))
            return;
        scanWorkerActive_ = true;
    }
    // ESP-IDF stack size is bytes. Temporary task, not a UI/event-loop wait;
    // this initial size/priority still needs combined-load device measurement.
    if (xTaskCreate(scanTask, "wifi_scan", 4096, this, tskIDLE_PRIORITY + 1, nullptr) != pdPASS) {
        Lock lock(mux_);
        scanWorkerActive_ = false; scan_.phase = WifiScanPhase::Failed;
        scan_.error = ESP_ERR_NO_MEM;
    }
}

void NativeStation::scanWorker() {
    WifiScanSnapshot result;
    WifiScanKnown known;
    bool allowed;
    {
        Lock lock(mux_);
        result.request = scan_.request;
        known = scanKnown_;
        allowed = !scanCancelled_ && !scanTimedOut_;
    }
    if (allowed) {
        result.error = esp_wifi_scan_start(nullptr, true);
        bool discard;
        { Lock lock(mux_); discard = scanCancelled_ || scanTimedOut_; }
        if (result.error == ESP_OK && !discard) {
            result.error = esp_wifi_scan_get_ap_num(&result.total);
            if (result.error == ESP_OK) {
                for (unsigned n=0;n<result.total;++n) {
                    { Lock lock(mux_); discard = scanCancelled_ || scanTimedOut_; }
                    if (discard) break;
                    wifi_ap_record_t record{};
                    result.error = esp_wifi_scan_get_ap_record(&record);
                    if (result.error != ESP_OK) break;
                    WifiScanEntry entry{};
                    std::memcpy(entry.ssid,record.ssid,32); entry.ssid[32]=0;
                    entry.rssi=record.rssi; entry.open=record.authmode==WIFI_AUTH_OPEN;
                    for(unsigned k=0;k<known.count;++k)
                        if(std::strcmp(known.ssids[k],entry.ssid)==0)
                            result.knownPresent |= static_cast<std::uint8_t>(1u<<k);
                    // Keep the strongest bounded AP window without assuming
                    // the one-record SDK API promises a particular order.
                    unsigned position=0;
                    while(position<result.count && result.entries[position].rssi>=entry.rssi) ++position;
                    if(position<WifiScanCapacity) {
                        for(unsigned j=std::min<unsigned>(result.count,WifiScanCapacity-1);j>position;--j)
                            result.entries[j]=result.entries[j-1];
                        result.entries[position]=entry;
                        if(result.count<WifiScanCapacity) ++result.count;
                    }
                }
                result.knownComplete = result.error==ESP_OK && !discard;
            }
        }
        // Each successful get_ap_record frees that record. On error/cancel,
        // clear the remaining driver list before allowing any reuse.
        if (result.error != ESP_OK || discard) result.cleanupError = esp_wifi_clear_ap_list();
    }
    {
        Lock lock(mux_);
        if (result.cleanupError != ESP_OK) scanBroken_ = true;
        if (result.error == ESP_OK) result.error = scanStopError_;
        if (scanTimedOut_) { result.phase = WifiScanPhase::Failed; result.error = ESP_ERR_TIMEOUT; }
        else if (result.cleanupError != ESP_OK || (result.error != ESP_OK && !scanCancelled_))
            result.phase = WifiScanPhase::Failed;
        else result.phase = scanCancelled_ ? WifiScanPhase::Cancelled : WifiScanPhase::Ready;
        if (result.phase != WifiScanPhase::Ready) {
            result.count = result.total = 0;
            result.knownComplete = false; result.knownPresent = 0;
            for (auto& entry : result.entries) entry = {};
        }
        scan_ = result;
        // The worker performs no owner/driver access after publishing inactive.
        // A following scan may reuse the radio/list even before task deletion.
        scanWorkerActive_ = false;
    }
}

WifiScanSnapshot NativeStation::observe(std::uint32_t now) {
    bool interrupt;
    {
        Lock lock(mux_);
        if (scan_.phase == WifiScanPhase::Pending && !scanCancelled_ && now - scanAt_ >= 12000u) {
            scanTimedOut_ = true;
            if (!scanWorkerActive_) { scan_.phase = WifiScanPhase::Failed; scan_.error = ESP_ERR_TIMEOUT; }
        }
        interrupt = scanWorkerActive_ && (scanCancelled_ || scanTimedOut_);
    }
    if (interrupt) {
        // Retry on later polls while the worker remains active: cancellation
        // can race the interval immediately BEFORE its blocking scan call.
        const auto error = esp_wifi_scan_stop();
        if (error != ESP_OK) {
            Lock lock(mux_);
            if (scanWorkerActive_) scanStopError_ = scan_.error = error;
        }
    }
    launchScan();
    Lock lock(mux_);
    return scan_;
}

void NativeStation::finishStop() {
    std::uint32_t attempt;
    {
        Lock lock(mux_);
        if (!stopDeferred_ || scanWorkerActive_) return;
        stopDeferred_ = false;
        if (!running_) return;
        attempt = attempt_;
    }
    const auto error = esp_wifi_stop();
    if (error != ESP_OK) fail(attempt, WifiStationOperation::Stop, error);
}

NativeStation station;
} // namespace
bool initializeWifiStation() { return station.initialize(); }
StationPort& wifiStation() { return station; }
WifiScanPort& wifiScan() { return station; }
StationObservation wifiStationObservation() { return station.poll(); }
WifiStationDiagnostic wifiStationDiagnostic() { return station.diagnostic(); }
} // namespace csos
