#include "csos/wifi_setup.hpp"
#include <cstring>

namespace csos {
void WifiSetup::requestScan() {
    if (++request_ == 0) ++request_;
    notice_ = WifiSetupNotice::None;
    page_ = WifiSetupPage::Scanning;
    selected_ = 0;
}
bool WifiSetup::open(const WifiProfile& active) {
    if (!saved_.valid() || (active.ssid[0] && !wifiProfileValid(active))) return false;
    active_ = active.ssid[0] ? active : WifiProfile{};
    candidate_ = {}; editor_ = {};
    recoveryConfirmed_=false;
    std::memset(draft_, 0, sizeof draft_);
    std::memset(forgetName_, 0, sizeof forgetName_);
    count_ = scanCount_ = total_ = 0;
    saveResult_ = BlobResult::Ok; forgottenActive_ = false;
    requestScan();
    return true;
}
void WifiSetup::rebuild() {
    count_ = selected_ = 0;
    for (auto& choice : choices_) choice = {};
    for (unsigned i = 0; i < scanCount_; ++i) {
        const auto& entry = scan_[i];
        if (!entry.ssid[0]) continue;
        bool duplicate = false;
        for (unsigned j = 0; j < count_; ++j)
            if (std::strcmp(choices_[j].network.ssid, entry.ssid) == 0) duplicate = true;
        if (!duplicate) choices_[count_++] = {entry, true, saved_.find(entry.ssid) >= 0};
    }
    for (unsigned i = 0; i < saved_.count; ++i) {
        const auto& profile = saved_.items[i];
        bool present = false;
        for (unsigned j = 0; j < count_; ++j)
            if (std::strcmp(choices_[j].network.ssid, profile.ssid) == 0) present = true;
        if (!present) {
            auto& choice = choices_[count_++];
            std::memcpy(choice.network.ssid, profile.ssid, sizeof profile.ssid);
            choice.network.open = profile.password[0] == 0;
            choice.saved = true;
        }
    }
}
bool WifiSetup::scanned(std::uint32_t request, const WifiScanEntry* entries, std::size_t count,
                       std::uint16_t total, bool success) {
    if (page_ != WifiSetupPage::Scanning || request != request_ || !saved_.valid()) return false;
    if (success) {
        if (count > ScanCapacity || count > total || (count && !entries)) return false;
        for (std::size_t i = 0; i < count; ++i)
            if (!std::memchr(entries[i].ssid, '\0', sizeof entries[i].ssid)) return false;
    }
    scanCount_ = success ? static_cast<unsigned>(count) : 0;
    total_ = success ? total : 0;
    for (unsigned i = 0; i < ScanCapacity; ++i) scan_[i] = i < scanCount_ ? entries[i] : WifiScanEntry{};
    rebuild();
    notice_ = success ? WifiSetupNotice::None : WifiSetupNotice::ScanFailed;
    page_ = WifiSetupPage::Networks;
    return true;
}
void WifiSetup::close() {
    if (++request_ == 0) ++request_;
    page_ = WifiSetupPage::Closed;
    active_=candidate_ = {}; editor_ = {};
    recoveryConfirmed_=false;
    std::memset(draft_, 0, sizeof draft_);
}
void WifiSetup::editPassword() {
    const int known = saved_.find(candidate_.ssid);
    const char* initial = known >= 0 ? saved_.items[known].password
        : std::strcmp(active_.ssid, candidate_.ssid) == 0 ? active_.password : "";
    if (editor_.begin(initial, draft_, sizeof candidate_.password, true)) page_ = WifiSetupPage::Password;
}
void WifiSetup::completeCandidate() {
    if (saved_.find(candidate_.ssid) < 0 && saved_.count == WifiProfiles::Capacity) {
        notice_ = WifiSetupNotice::ProfilesFull;
        page_ = WifiSetupPage::Networks;
    } else if (wifiProfileValid(candidate_)) {
        if(archive_==BlobResult::Corrupt && !recoveryConfirmed_) {
            if(++request_==0)++request_;
            page_=WifiSetupPage::ConfirmRecovery;
        }else page_ = WifiSetupPage::CandidateReady;
    }
}
void WifiSetup::selectNetwork() {
    candidate_ = {};
    recoveryConfirmed_=false;
    if (selected_ < count_) {
        const auto& choice = choices_[selected_];
        std::memcpy(candidate_.ssid, choice.network.ssid, sizeof candidate_.ssid);
        if (choice.network.open) completeCandidate();
        else editPassword();
    } else if (selected_ == count_) {
        if (editor_.begin("", draft_, sizeof candidate_.ssid, false)) page_ = WifiSetupPage::Name;
    } else if (saved_.count) {
        selected_ = 0; page_ = WifiSetupPage::Forget;
    } else notice_ = WifiSetupNotice::NoSavedNetworks;
}
void WifiSetup::confirmForget() {
    // Resolve the selected name afresh: saved indexes can move during a dialog.
    const int index = saved_.find(forgetName_);
    if (index < 0) { rebuild(); page_ = WifiSetupPage::Networks; return; }
    auto draft = saved_;
    if (!draft.forget(static_cast<unsigned>(index))) return;
    saveResult_ = store_.save(draft);
    observeArchive(saveResult_);
    if (saveResult_ != BlobResult::Ok) {
        notice_ = WifiSetupNotice::SaveFailed; selected_ = 0; page_ = WifiSetupPage::Forget;
        return;
    }
    saved_ = draft;
    if (std::strcmp(active_.ssid, forgetName_) == 0) {forgottenActive_ = true;active_={};}
    candidate_={};editor_={};std::memset(draft_,0,sizeof draft_);
    rebuild(); page_ = WifiSetupPage::Networks;
}
void WifiSetup::activateSelection() {
    if(page_==WifiSetupPage::Networks)selectNetwork();
    else if(page_==WifiSetupPage::Forget && selected_<saved_.count) {
        std::memcpy(forgetName_,saved_.items[selected_].ssid,sizeof forgetName_);
        if(++forgetRequest_==0)++forgetRequest_;
        page_=WifiSetupPage::ConfirmForget;
    }
}
bool WifiSetup::choose(unsigned index,WifiSetupPage page,std::uint32_t request) {
    if(!saved_.valid() || page!=page_ || request!=request_ ||
       (page!=WifiSetupPage::Networks && page!=WifiSetupPage::Forget) ||
       index>=(page==WifiSetupPage::Networks?count_+2:saved_.count))return false;
    selected_=index;notice_=WifiSetupNotice::None;activateSelection();return true;
}
void WifiSetup::accept(const LocalKey& key) {
    if (page_ == WifiSetupPage::Closed || page_ == WifiSetupPage::CandidateReady) return;
    if (key.event.edge == KeyEdge::Reset) { close(); return; }
    if (key.event.edge != KeyEdge::Down || !saved_.valid()) return;
    if (page_ == WifiSetupPage::Name || page_ == WifiSetupPage::Password) {
        editor_.accept(key);
        if (editor_.status() == TextEditStatus::Cancelled) {
            candidate_ = {}; notice_ = WifiSetupNotice::None; page_ = WifiSetupPage::Networks;
        } else if (editor_.status() == TextEditStatus::Accepted) {
            if (page_ == WifiSetupPage::Name) {
                if (!draft_[0]) {
                    notice_ = WifiSetupNotice::EmptyName;
                    editor_.begin("", draft_, sizeof candidate_.ssid, false);
                } else {
                    std::memcpy(candidate_.ssid, draft_, sizeof candidate_.ssid);
                    notice_ = WifiSetupNotice::None; editPassword();
                }
            } else {
                std::memcpy(candidate_.password, draft_, sizeof candidate_.password);
                completeCandidate();
            }
        }
        return;
    }
    if (key.event.key == Key::Option || key.event.key == Key::Grave) {
        if(page_==WifiSetupPage::ConfirmRecovery) {candidate_={};recoveryConfirmed_=false;page_=WifiSetupPage::Networks;}
        else if (page_ == WifiSetupPage::ConfirmForget) page_ = WifiSetupPage::Forget;
        else if (page_ == WifiSetupPage::Forget) { page_ = WifiSetupPage::Networks; selected_ = 0; }
        else close();
        return;
    }
    if (page_ == WifiSetupPage::Scanning) return;
    if (page_ == WifiSetupPage::Networks && key.event.key == Key::R) { requestScan(); return; }
    notice_ = WifiSetupNotice::None;
    if(page_==WifiSetupPage::ConfirmRecovery) {
        if(key.event.key==Key::Enter){recoveryConfirmed_=true;page_=WifiSetupPage::CandidateReady;}
        return;
    }
    if (page_ == WifiSetupPage::ConfirmForget) {
        if (key.event.key == Key::Enter) confirmForget();
        return;
    }
    const unsigned last = page_ == WifiSetupPage::Networks ? count_ + 1 : saved_.count ? saved_.count - 1 : 0;
    if ((key.event.key == Key::Tab || key.event.key == Key::Period) && selected_ < last) ++selected_;
    else if (key.event.key == Key::Semicolon && selected_) --selected_;
    else if (key.event.key == Key::Enter) activateSelection();
}
} // namespace csos
