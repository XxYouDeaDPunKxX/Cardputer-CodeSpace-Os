#pragma once
#include "csos/blob_port.hpp"
namespace csos {
bool codespaceMatchesHost(const char* name,const char* configuredHost);
struct AccessSettings {
    char name[81]{},githubToken[256]{},serviceUser[65]{},servicePassword[129]{},desktopPin[65]{};
    bool valid() const;
    bool hasGithubCredentials() const;
    bool hasServiceCredentials() const;
    bool hasDesktopCredentials() const;
};
// Fresh product data only. Readiness here means field presence, not an
// authenticated endpoint, matching Codespace identity or running Linux.
class AccessSettingsStore {
public:
    explicit AccessSettingsStore(BlobPort& port) : port_(port) {}
    BlobResult load(AccessSettings&);
    // Application-task boot only, before any editor/worker can write storage.
    // A present record always wins, including an intentionally empty record.
    BlobResult loadInitial(AccessSettings&,const AccessSettings& preset,const char* configuredHost);
    BlobResult save(const AccessSettings&,SettingsSavePolicy=SettingsSavePolicy::PreserveInvalid);
private:
    BlobPort& port_;
};
} // namespace csos
