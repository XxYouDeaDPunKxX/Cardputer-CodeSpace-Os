#pragma once
#include "csos/local_interaction.hpp"
#include "csos/wifi_settings.hpp"
#include "csos/wifi_scan.hpp"

namespace csos {
struct WifiChoice { WifiScanEntry network{}; bool detected = false, saved = false; };
enum class WifiSetupPage : std::uint8_t { Closed, Scanning, Networks, Name, Password, Forget, ConfirmForget, CandidateReady, ConfirmRecovery };
enum class WifiSetupNotice : std::uint8_t { None, EmptyName, ProfilesFull, NoSavedNetworks, SaveFailed, ScanFailed };
class WifiSetup {
public:
    static constexpr unsigned ScanCapacity = WifiScanCapacity, ChoiceCapacity = ScanCapacity + WifiProfiles::Capacity;
    WifiSetup(WifiSettingsStore& store, WifiProfiles& saved) : store_(store), saved_(saved) {}
    WifiSetup(const WifiSetup&) = delete;
    WifiSetup& operator=(const WifiSetup&) = delete;
    bool open(const WifiProfile& active = {});
    // Actual boot-read/completed-save classification, never inferred from defaults.
    void observeArchive(BlobResult result) { archive_=result; }
    SettingsSavePolicy savePolicy() const { return recoveryConfirmed_?SettingsSavePolicy::ReplaceDamaged:SettingsSavePolicy::PreserveInvalid; }
    void close();
    std::uint32_t scanRequest() const { return request_; }
    std::uint32_t forgetRequest() const { return forgetRequest_; }
    bool scanned(std::uint32_t request, const WifiScanEntry*, std::size_t count, std::uint16_t total, bool success);
    void accept(const LocalKey&);
    bool choose(unsigned index,WifiSetupPage displayedPage,std::uint32_t displayedRequest);
    WifiSetupPage page() const { return page_; }
    WifiSetupNotice notice() const { return notice_; }
    unsigned count() const { return count_; }
    const WifiChoice* choice(unsigned i) const { return i < count_ ? &choices_[i] : nullptr; }
    unsigned selection() const { return selected_; }
    const TextEditor& editor() const { return editor_; }
    const WifiProfile& candidate() const { return candidate_; }
    BlobResult saveResult() const { return saveResult_; }
    bool forgottenActive() const { return forgottenActive_; }
    bool truncated() const { return total_ > scanCount_; }
    unsigned savedCount() const { return saved_.valid() ? saved_.count : 0; }
    const char* savedName(unsigned i) const { return i < savedCount() ? saved_.items[i].ssid : nullptr; }
    const char* forgetName() const { return forgetName_; }
private:
    void requestScan();
    void rebuild();
    void selectNetwork();
    void activateSelection();
    void editPassword();
    void completeCandidate();
    void confirmForget();
    WifiSettingsStore& store_;
    WifiProfiles& saved_;
    WifiProfile active_{}, candidate_{};
    WifiChoice choices_[ChoiceCapacity]{};
    WifiScanEntry scan_[ScanCapacity]{};
    TextEditor editor_;
    char draft_[65]{}, forgetName_[33]{};
    std::uint32_t request_ = 0;
    std::uint32_t forgetRequest_ = 0;
    unsigned count_ = 0, selected_ = 0, scanCount_ = 0;
    std::uint16_t total_ = 0;
    WifiSetupPage page_ = WifiSetupPage::Closed;
    WifiSetupNotice notice_ = WifiSetupNotice::None;
    BlobResult saveResult_ = BlobResult::Ok;
    bool forgottenActive_ = false;
    BlobResult archive_ = BlobResult::Missing;
    bool recoveryConfirmed_ = false;
};
} // namespace csos
