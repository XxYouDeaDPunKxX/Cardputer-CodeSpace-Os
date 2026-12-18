#pragma once
#include "csos/network_change.hpp"
#include "csos/session_state.hpp"
#include "csos/wifi_scan.hpp"

namespace csos {
enum class NetworkRuntimePhase : std::uint8_t { Offline, Paused, Connecting, Scanning, Waiting, Online, Changing };
class NetworkRuntime {
public:
    NetworkRuntime(StationPort& station, WifiScanPort& scan, WifiSettingsStore& store,
                   WifiProfiles& saved, HomeState& home, SessionState& session)
        : scan_(scan), saved_(saved), home_(home), session_(session), change_(station,store,saved,home) {}
    void tick(const StationObservation&, std::uint32_t now);
    void pause(bool value);
    bool automaticPaused() const { return paused_; }
    void retry();
    bool choose(const WifiProfile&, std::uint32_t now,SettingsSavePolicy=SettingsSavePolicy::PreserveInvalid);
    void cancelChange();
    bool forgottenActive(const char* name,bool inSession,std::uint32_t now);
    const char* networkName() const { return observedSsid_; }
    NetworkRuntimePhase phase() const;
    const WifiProfile& activeProfile() const { return active_; }
    const NetworkChange& change() const { return change_; }
    std::uint32_t failedScanRequest() const {return failedScan_;}
private:
    enum class Stage { Idle, Preferred, NeedScan, Scanning, Saved, Waiting };
    enum class Owner { None, Automatic, Manual };
    bool begin(const WifiProfile&, Owner, const WifiProfile& previous, std::uint32_t now,SettingsSavePolicy=SettingsSavePolicy::PreserveInvalid);
    void synchronize(const StationObservation&);
    bool scanOrder(const WifiScanSnapshot&);
    WifiScanPort& scan_;
    WifiProfiles& saved_;
    HomeState& home_;
    SessionState& session_;
    NetworkChange change_;
    WifiProfile active_{};
    char tried_[33]{},observedSsid_[33]{};
    std::uint8_t order_[WifiProfiles::Capacity]{};
    WifiScanKnown scanNames_{};
    unsigned count_ = 0, next_ = 0;
    std::uint32_t scanSequence_ = 0, scanRequest_ = 0, cycleAt_ = 0, link_ = 0;
    std::uint32_t failedScan_=0;
    Stage stage_ = Stage::Idle;
    Owner owner_ = Owner::None;
    bool paused_ = false, retry_ = false, scanBeforeNext_ = false;
};
} // namespace csos
