#include "csos/access_setup.hpp"
#include <cstring>
namespace csos {
namespace {
struct FieldInfo { const char* title; const char* label; std::size_t capacity; bool secret; };
FieldInfo info(AccessField field) {
    switch(field) {
    case AccessField::CodespaceName: return {"Codespace","Codespace name",81,false};
    case AccessField::GithubToken: return {"GitHub token","Local GitHub token",256,true};
    case AccessField::ServiceUser: return {"Remote service","User name",65,false};
    case AccessField::ServicePassword: return {"Service password","Bridge password",129,true};
    case AccessField::DesktopPin: return {"Desktop code","Desktop access code",65,true};
    default: return {"","",0,false};
    }
}
char* value(AccessSettings& settings,AccessField field) {
    switch(field) {
    case AccessField::CodespaceName: return settings.name;
    case AccessField::GithubToken: return settings.githubToken;
    case AccessField::ServiceUser: return settings.serviceUser;
    case AccessField::ServicePassword: return settings.servicePassword;
    case AccessField::DesktopPin: return settings.desktopPin;
    default: return nullptr;
    }
}
bool equal(const AccessSettings& a,const AccessSettings& b) {
    return a.valid() && b.valid() && std::strcmp(a.name,b.name)==0 && std::strcmp(a.githubToken,b.githubToken)==0
        && std::strcmp(a.serviceUser,b.serviceUser)==0 && std::strcmp(a.servicePassword,b.servicePassword)==0
        && std::strcmp(a.desktopPin,b.desktopPin)==0;
}
bool same(AccessIdentity a,AccessIdentity b) { return a.revision==b.revision && a.page==b.page && a.field==b.field; }
}
void AccessSetup::advancePage() { if(++identity_.revision==0) ++identity_.revision; }
void AccessSetup::edit(AccessField field) {
    identity_.field=field; identity_.page=AccessPage::Editing; advancePage();
    std::memset(buffer_,0,sizeof buffer_);
    const auto metadata=info(field); editor_.begin(value(draft_,field),buffer_,metadata.capacity,metadata.secret);
}
void AccessSetup::finish(AccessOutcome outcome) {
    recovery_=false;
    outcome_=outcome; identity_.page=AccessPage::Result; identity_.field=AccessField::None; advancePage();
    editor_={}; baseline_={}; draft_={}; std::memset(buffer_,0,sizeof buffer_);
}
bool AccessSetup::open(AccessGroup group,const char* configuredHost,bool lifecyclePending) {
    if(identity_.page!=AccessPage::Closed || !live_.valid() || (group==AccessGroup::Github && lifecyclePending)) return false;
    if(group!=AccessGroup::Github && group!=AccessGroup::Service && group!=AccessGroup::Desktop) return false;
    host_[0]=0;
    if(configuredHost) {
        unsigned i=0; while(i<sizeof host_-1 && configuredHost[i]) { host_[i]=configuredHost[i]; ++i; }
        host_[i]=0; if(configuredHost[i]) return false;
    }
    group_=group; baseline_=live_; draft_=live_; outcome_=AccessOutcome::None; saveResult_=BlobResult::Ok; recovery_=false;
    edit(group==AccessGroup::Github?AccessField::CodespaceName:group==AccessGroup::Service?AccessField::ServiceUser:AccessField::DesktopPin);
    return true;
}
void AccessSetup::accept(const LocalKey& key,const AccessIdentity& displayed) {
    if(identity_.page==AccessPage::Closed) return;
    const bool cancel=key.event.edge==KeyEdge::Reset || (key.event.edge==KeyEdge::Down &&
        (key.event.key==Key::Option || (key.event.key==Key::Grave && key.fn)));
    if(cancel || (identity_.page==AccessPage::Result && key.event.edge==KeyEdge::Down && same(displayed,identity_))) {
        if(identity_.page!=AccessPage::Result) outcome_=AccessOutcome::Cancelled;
        identity_.page=AccessPage::Closed; identity_.field=AccessField::None; advancePage();
        recovery_=false;
        editor_={}; baseline_={}; draft_={}; std::memset(buffer_,0,sizeof buffer_);
        return;
    }
    if(identity_.page==AccessPage::Editing) {
        editor_.accept(key);
        if(editor_.status()!=TextEditStatus::Accepted) return;
        const auto field=identity_.field; const auto metadata=info(field);
        auto* target=value(draft_,field); std::memset(target,0,metadata.capacity);
        std::memcpy(target,buffer_,std::strlen(buffer_));
        if(field==AccessField::CodespaceName) {
            if(!draft_.name[0]) finish(AccessOutcome::Required);
            else if(!codespaceMatchesHost(draft_.name,host_)) finish(AccessOutcome::HostMismatch);
            else edit(AccessField::GithubToken);
            return;
        }
        if(field==AccessField::ServiceUser) { edit(AccessField::ServicePassword); return; }
        const bool complete=group_==AccessGroup::Github?draft_.hasGithubCredentials():
            group_==AccessGroup::Service?draft_.hasServiceCredentials():draft_.hasDesktopCredentials();
        if(!complete) { finish(AccessOutcome::Required); return; }
        if(equal(draft_,baseline_)) { finish(AccessOutcome::Unchanged); return; }
        editor_={}; std::memset(buffer_,0,sizeof buffer_);
        identity_.page=AccessPage::Confirm; identity_.field=AccessField::None; advancePage();
    } else if(identity_.page==AccessPage::Confirm && key.event.edge==KeyEdge::Down
              && key.event.key==Key::Enter && same(displayed,identity_)) {
        if(!equal(live_,baseline_)) { finish(AccessOutcome::Stale); return; }
        saveResult_=store_.save(draft_,recovery_?SettingsSavePolicy::ReplaceDamaged:SettingsSavePolicy::PreserveInvalid);
        if(saveResult_==BlobResult::Corrupt && !recovery_) {
            // A normal confirmation cannot authorize damaged-archive recovery.
            // Retain the validated draft, but require a new fully shown warning.
            recovery_=true; advancePage(); return;
        }
        if(saveResult_!=BlobResult::Ok) { finish(AccessOutcome::SaveFailed); return; }
        live_=draft_; if(++changeGeneration_==0) ++changeGeneration_;
        finish(AccessOutcome::Saved);
    }
}
AccessView AccessSetup::view(bool inSession) const {
    AccessView out; out.identity=identity_; out.outcome=outcome_; out.inSession=inSession;
    if(identity_.page==AccessPage::Editing) {
        const auto metadata=info(identity_.field);
        std::strncpy(out.title,metadata.title,sizeof out.title-1); std::strncpy(out.label,metadata.label,sizeof out.label-1);
        out.secret=metadata.secret; out.revealed=editor_.visible();
        const auto length=std::strlen(buffer_); const auto count=length<65?length:65;
        for(unsigned i=0;i<count;++i) out.value[i]=buffer_[length-count+i];
    } else if(identity_.page==AccessPage::Confirm) {
        if(recovery_) {
            out.recovery=true;
            std::strcpy(out.title,"Replace access archive?");
            std::strcpy(out.recoveryLines[0],"Access data is damaged.");
            std::strcpy(out.recoveryLines[1],group_==AccessGroup::Github?"Save new GitHub access?":
                group_==AccessGroup::Service?"Save new service access?":"Save new desktop code?");
            std::strcpy(out.recoveryLines[2],"Other archives kept.");
            return out;
        }
        const char* title=group_==AccessGroup::Github?"Save GitHub access?":group_==AccessGroup::Service?"Save service access?":"Save desktop code?";
        std::strncpy(out.title,title,sizeof out.title-1);
        std::strncpy(out.label,group_==AccessGroup::Github?"Codespace name and token":group_==AccessGroup::Service?"Service user and password":"Used on the next connection",sizeof out.label-1);
    } else if(identity_.page==AccessPage::Result) {
        const char* title="Access settings"; const char* label="Previous credentials kept";
        switch(outcome_) {
        case AccessOutcome::Saved: title="Access saved"; label="Used on the next connection"; break;
        case AccessOutcome::Unchanged: title="No changes"; break;
        case AccessOutcome::Required: title="Required field missing"; label="Complete the required fields"; break;
        case AccessOutcome::HostMismatch: title="Codespace name mismatch"; label="Check the configured endpoint"; break;
        case AccessOutcome::Stale: title="Settings changed"; label="Open the editor again"; break;
        case AccessOutcome::SaveFailed:
            label="Current access unchanged; save not confirmed";
            switch(saveResult_) {
            case BlobResult::Corrupt: title="Stored record corrupt"; break;
            case BlobResult::Incompatible: title="Unknown record version"; break;
            case BlobResult::NoMemory: title="Not enough memory"; break;
            case BlobResult::WriteFailed: title="Write failed"; break;
            case BlobResult::CommitFailed: title="Commit failed"; break;
            case BlobResult::VerifyFailed: title="Readback failed"; break;
            default: title="Storage failed"; break;
            }
            break;
        default: break;
        }
        std::strncpy(out.title,title,sizeof out.title-1); std::strncpy(out.label,label,sizeof out.label-1);
    }
    return out;
}
} // namespace csos
