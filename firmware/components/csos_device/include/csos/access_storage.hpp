#pragma once
#include "csos/access_settings.hpp"
namespace csos {
// Obtaining this application-task store performs no I/O and seeds no secrets.
AccessSettingsStore& accessSettingsStorage();
BlobResult loadInitialAccessSettings(AccessSettings&);
} // namespace csos
