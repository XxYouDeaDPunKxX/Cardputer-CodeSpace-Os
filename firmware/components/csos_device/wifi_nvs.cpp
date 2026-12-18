#include "csos/wifi_storage.hpp"
#include "nvs_blob.hpp"

namespace csos {
namespace {
NvsBlobPort port("csos2_wifi", "profiles");
WifiSettingsStore store(port);
}
WifiSettingsStore& wifiSettingsStorage() { return store; }
} // namespace csos
