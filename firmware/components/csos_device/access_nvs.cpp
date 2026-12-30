#include "csos/access_storage.hpp"
#include "nvs_blob.hpp"
#include "sdkconfig.h"
#if CONFIG_CSOS_PRIVATE_ACCESS_PRESET
#include "csos/access_preset_private.h"
#endif
namespace csos {
namespace {
NvsBlobPort port("csos2_access","credentials");
AccessSettingsStore store(port);
}
AccessSettingsStore& accessSettingsStorage() { return store; }
BlobResult loadInitialAccessSettings(AccessSettings& out) {
#if CONFIG_CSOS_PRIVATE_ACCESS_PRESET
    return store.loadInitial(out,PrivateAccessPreset,CONFIG_CSOS_WSS_HOST);
#else
    return store.load(out);
#endif
}
} // namespace csos
