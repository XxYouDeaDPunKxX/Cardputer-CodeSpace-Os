#pragma once
#include "csos/access_settings.hpp"
#include "csos/local_interaction.hpp"
namespace csos {
enum class AccessGroup : std::uint8_t { Github,Service,Desktop };
enum class AccessField : std::uint8_t { None,CodespaceName,GithubToken,ServiceUser,ServicePassword,DesktopPin };
enum class AccessPage : std::uint8_t { Closed,Editing,Confirm,Result };
enum class AccessOutcome : std::uint8_t { None,Saved,Unchanged,Cancelled,Required,HostMismatch,SaveFailed,Stale };
struct AccessIdentity {
    std::uint32_t revision=0;
    AccessPage page=AccessPage::Closed;
    AccessField field=AccessField::None;
};
struct AccessView {
    AccessIdentity identity{};
    char title[32]{},label[81]{},value[66]{};
    bool secret=false,revealed=false,inSession=false;
    bool recovery=false;
    char recoveryLines[3][32]{};
    AccessOutcome outcome=AccessOutcome::None;
};
class AccessSetup {
public:
    AccessSetup(AccessSettingsStore& store,AccessSettings& live) : store_(store),live_(live) {}
    bool open(AccessGroup,const char* configuredHost,bool lifecyclePending=false);
    void accept(const LocalKey&,const AccessIdentity& displayed);
    AccessView view(bool inSession=false) const;
    AccessPage page() const { return identity_.page; }
    AccessOutcome outcome() const { return outcome_; }
    BlobResult saveResult() const { return saveResult_; }
    std::uint32_t changeGeneration() const { return changeGeneration_; }
private:
    void edit(AccessField);
    void finish(AccessOutcome);
    void advancePage();
    AccessSettingsStore& store_;
    AccessSettings& live_;
    AccessSettings baseline_{},draft_{};
    TextEditor editor_;
    char buffer_[256]{},host_[128]{};
    AccessGroup group_=AccessGroup::Github;
    AccessIdentity identity_{};
    AccessOutcome outcome_=AccessOutcome::None;
    BlobResult saveResult_=BlobResult::Ok;
    std::uint32_t changeGeneration_=0;
    bool recovery_=false;
};
} // namespace csos
