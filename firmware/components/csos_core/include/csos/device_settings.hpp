#pragma once
#include "csos/blob_port.hpp"
namespace csos {
// Durable preferences. Activation, blanking and input modes remain transient.
struct DeviceSettings {
    std::uint8_t hudBrightness=10,tftBrightness=10,quality=1,fpsCap=4;
    std::uint8_t volume=5,micDb=0,outputDb=10;
    bool valid() const;
};
const char* deviceQualityName(std::uint8_t value);
const char* deviceFpsName(std::uint8_t value);
class DeviceSettingsStore {
public:
    explicit DeviceSettingsStore(BlobPort& port):port_(port) {}
    BlobResult load(DeviceSettings&);
    BlobResult save(const DeviceSettings&,SettingsSavePolicy=SettingsSavePolicy::PreserveInvalid);
private:
    BlobPort& port_;
};
} // namespace csos
