#pragma once
#include "csos/wifi_setup.hpp"

namespace csos {
enum class WifiText : std::uint8_t {
    None, Networks, Name, Password, Forget, ConfirmForget, Prepared, Manual, ForgetAction,
    NameLabel, Saved, ScanWait, ContinueCancel, SecretHelp, ListHelp, ConfirmHelp,
    EmptyName, ProfilesFull, NoSavedNetworks, SaveFailed, ScanFailed, Limited, RequestReady, CancelHelp,
    ConfirmChange, ChangeHelp, ReplaceArchive, DamagedArchive, OtherArchivesKept, RecoveryHelp, Count,
};
struct WifiViewRow { char label[33]{}, detail[20]{}; bool selected = false; };
struct WifiSetupView {
    std::uint32_t request = 0;
    std::uint32_t candidateRequest = 0;
    std::uint32_t forgetRequest = 0;
    bool confirmCandidate = false;
    bool inSession = false;
    WifiSetupPage page = WifiSetupPage::Closed;
    WifiText title = WifiText::Networks, notice = WifiText::None, help = WifiText::None;
    WifiViewRow rows[4]{};
    unsigned rowCount = 0, position = 0, total = 0;
    char label[33]{}, value[65]{};
    bool secret = false, revealed = false, truncated = false;
};
const char* wifiText(WifiText);
WifiSetupView wifiSetupView(const WifiSetup&,bool inSession=false);
} // namespace csos
