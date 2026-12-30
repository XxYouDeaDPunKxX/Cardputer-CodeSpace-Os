#pragma once
#include "csos/blob_port.hpp"

namespace csos {
struct WifiProfile { char ssid[33]{}, password[65]{}; };
bool wifiProfileValid(const WifiProfile&);
struct WifiProfiles {
    static constexpr unsigned Capacity = 8;
    std::uint8_t count = 0, preferred = 0;
    WifiProfile items[Capacity]{};
    bool valid() const;
    int find(const char* name) const;
    bool remember(const WifiProfile&);
    bool forget(unsigned index);
};
class WifiSettingsStore {
public:
    explicit WifiSettingsStore(BlobPort& port) : port_(port) {}
    BlobResult load(WifiProfiles&);
    // Caller owns draft acceptance and connection verification. No radio I/O.
    BlobResult save(const WifiProfiles&,SettingsSavePolicy=SettingsSavePolicy::PreserveInvalid);
private:
    BlobPort& port_;
};
} // namespace csos
