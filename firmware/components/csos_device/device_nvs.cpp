#include "csos/device_storage.hpp"
#include "nvs_blob.hpp"
namespace csos {
namespace {
NvsBlobPort port("csos2_device","settings");
DeviceSettingsStore store(port);
}
DeviceSettingsStore& deviceSettingsStorage() { return store; }
} // namespace csos
