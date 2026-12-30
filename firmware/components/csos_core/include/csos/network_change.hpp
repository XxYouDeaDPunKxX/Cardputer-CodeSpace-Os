#pragma once
#include "csos/home_state.hpp"
#include "csos/wifi_settings.hpp"

namespace csos {
enum class StationPhase : std::uint8_t { Stopped, Starting, Online, Failed };
struct StationObservation {
    std::uint32_t attempt = 0;
    StationPhase phase = StationPhase::Stopped;
    char ssid[33]{};
    // Adapter-observed link identity changes on loss/reacquisition/IP change.
    // The app must invalidate old sessions even if SSID/online stay equal.
    std::uint32_t link = 0;
    std::int16_t rssi = -128; // Unknown unless copied with the verified current association.
    std::uint8_t channel = 0;
    std::uint32_t address = 0; // IPv4 in native esp_netif network byte order; zero offline.
};
class StationPort {
public:
    virtual ~StationPort() = default;
    virtual bool stop(std::uint32_t attempt) = 0;
    virtual bool start(const WifiProfile&, std::uint32_t attempt) = 0;
};
enum class NetworkChangePhase : std::uint8_t { Idle, Disconnecting, Testing, DisconnectingToRestore, Restoring, DisconnectingOnly };
enum class NetworkChangeOutcome : std::uint8_t { None, Pending, Connected, Cancelled, Failed, Disconnected };
enum class NetworkChangeFault : std::uint8_t {
    None, StopRejected, DisconnectTimeout, StartRejected, AssociationFailed,
    AssociationTimeout, RestoreStartRejected, RestoreFailed, RestoreTimeout,
};
enum class NetworkSaveState : std::uint8_t { NotAttempted, Saved, Full, Failed };

// Application-task owner. Adapter observations must carry their operation's
// identity; Online requires verified association/IP, not command acceptance.
class NetworkChange {
public:
    NetworkChange(StationPort& station, WifiSettingsStore& store, WifiProfiles& saved, HomeState& home)
        : station_(station), store_(store), saved_(saved), home_(home) {}
    bool begin(const WifiProfile& candidate, const WifiProfile& previousAccepted, std::uint32_t now,
               SettingsSavePolicy=SettingsSavePolicy::PreserveInvalid);
    bool disconnect(std::uint32_t now);
    bool forgetCompletedCredentials(const char* name);
    void cancel();
    void observe(const StationObservation&, std::uint32_t now);
    void tick(std::uint32_t now);
    NetworkChangePhase phase() const { return phase_; }
    NetworkChangeOutcome outcome() const { return outcome_; }
    NetworkChangeFault fault() const { return fault_; }
    NetworkSaveState saveState() const { return saveState_; }
    BlobResult saveResult() const { return saveResult_; }
    std::uint32_t attempt() const { return attempt_; }
    bool cancelling() const { return cancelled_; }
    const WifiProfile& activeProfile() const { return active_; }
private:
    std::uint32_t nextAttempt();
    void stopped(std::uint32_t now);
    void rollback(NetworkChangeFault, std::uint32_t now);
    void restore(std::uint32_t now);
    void connected();
    void finishOffline(NetworkChangeFault);
    StationPort& station_;
    WifiSettingsStore& store_;
    WifiProfiles& saved_;
    HomeState& home_;
    WifiProfile candidate_{}, previous_{}, active_{};
    NetworkChangePhase phase_ = NetworkChangePhase::Idle;
    NetworkChangeOutcome outcome_ = NetworkChangeOutcome::None;
    NetworkChangeFault fault_ = NetworkChangeFault::None;
    NetworkSaveState saveState_ = NetworkSaveState::NotAttempted;
    BlobResult saveResult_ = BlobResult::Ok;
    SettingsSavePolicy savePolicy_ = SettingsSavePolicy::PreserveInvalid;
    std::uint32_t attempt_ = 0, since_ = 0;
    bool cancelled_ = false;
};
} // namespace csos
