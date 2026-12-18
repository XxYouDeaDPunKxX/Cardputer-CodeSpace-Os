#pragma once
#include "csos/network_runtime.hpp"
namespace csos {
class SessionNetworkSetup {
public:
    explicit SessionNetworkSetup(NetworkRuntime& runtime) : runtime_(runtime) {}
    std::uint32_t prepare(const WifiProfile&,bool inSession,SessionToken current,SettingsSavePolicy=SettingsSavePolicy::PreserveInvalid);
    bool confirm(std::uint32_t request,SessionToken current);
    void cancelEdit(std::uint32_t request);
    // Session-owner cleanup barrier; intent/failure/requestClose is insufficient.
    void sessionReleased(SessionToken ended);
    void tick(std::uint32_t now);
    bool confirmationPending() const { return request_!=0; }
    bool deferred() const { return pending_.ssid[0] && !released_; }
    const char* pendingName() const { return pending_.ssid; }
private:
    NetworkRuntime& runtime_;
    WifiProfile draft_{},pending_{};
    SessionToken draftSession_{},pendingSession_{};
    std::uint32_t sequence_=0,request_=0;
    bool released_=false;
    SettingsSavePolicy draftPolicy_=SettingsSavePolicy::PreserveInvalid,pendingPolicy_=SettingsSavePolicy::PreserveInvalid;
};
} // namespace csos
