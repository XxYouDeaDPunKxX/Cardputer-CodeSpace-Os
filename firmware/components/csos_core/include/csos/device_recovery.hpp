#pragma once
#include "csos/device_settings.hpp"
#include "csos/local_interaction.hpp"

namespace csos {
struct DeviceRecoveryView {
    std::uint32_t revision=0;
    bool inSession=false;
    DeviceSettings candidate{};
    BlobResult result=BlobResult::Corrupt;
    char title[32]{},lines[3][48]{};
};
// App-task save/consent owner. Applied RAM preferences remain separate from
// durable success. The caller supplies only the correct display's completed view.
class DeviceRecovery {
public:
    DeviceRecovery(DeviceSettingsStore& store,DeviceSettings& applied):store_(store),applied_(applied) {}
    BlobResult save();
    void accept(const LocalKey&,const DeviceRecoveryView&);
    void cancel();
    bool active() const {return active_;}
    BlobResult result() const {return result_;}
    DeviceRecoveryView view(bool inSession=false) const;
private:
    void changed(){if(++revision_==0)++revision_;}
    DeviceSettingsStore& store_;
    DeviceSettings& applied_;
    DeviceSettings candidate_{};
    std::uint32_t revision_=0;
    BlobResult result_=BlobResult::Ok;
    bool active_=false;
};
} // namespace csos
