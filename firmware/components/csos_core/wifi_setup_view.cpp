#include "csos/text_copy.hpp"
#include "csos/wifi_setup_view.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace csos {
const char* wifiText(WifiText text) {
    static constexpr const char* catalog[]{
        "", "Wi-Fi networks", "Network name", "Network password", "Forget network", "Forget network?",
        "Network prepared", "Enter network name", "Forget a saved network", "Network name", "Saved",
        "Scanning for networks", "Enter: continue  Opt: cancel", "Enter: continue  Opt: cancel",
        "Tab: next  ;: previous  Enter: select", "Enter: forget  Opt: cancel",
        "Enter a network name", "Profiles full: forget a network", "No saved networks",
        "Profile save failed", "Scan failed: saved/manual available", "More APs: enter name manually",
        "Ready for a connection attempt", "Opt: cancel",
        "Change network later?", "Enter: queue change  Opt: cancel",
        "Replace Wi-Fi archive?", "Wi-Fi data is damaged.", "Other archives kept.", "Enter: confirm  Opt: cancel",
    };
    static_assert(sizeof catalog / sizeof *catalog == static_cast<unsigned>(WifiText::Count));
    const auto i = static_cast<unsigned>(text);
    return i < static_cast<unsigned>(WifiText::Count) ? catalog[i] : catalog[0];
}
WifiSetupView wifiSetupView(const WifiSetup& setup,bool inSession) {
    WifiSetupView view;
    view.request=setup.scanRequest(); view.inSession=inSession;
    view.page = setup.page(); view.truncated = setup.truncated();
    view.position = setup.selection();
    view.help = WifiText::ListHelp;
    if (view.page == WifiSetupPage::Scanning) view.help = WifiText::CancelHelp;
    switch (setup.notice()) {
    case WifiSetupNotice::None: break;
    case WifiSetupNotice::EmptyName: view.notice = WifiText::EmptyName; break;
    case WifiSetupNotice::ProfilesFull: view.notice = WifiText::ProfilesFull; break;
    case WifiSetupNotice::NoSavedNetworks: view.notice = WifiText::NoSavedNetworks; break;
    case WifiSetupNotice::SaveFailed: view.notice = WifiText::SaveFailed; break;
    case WifiSetupNotice::ScanFailed: view.notice = WifiText::ScanFailed; break;
    }
    if (view.page == WifiSetupPage::Name || view.page == WifiSetupPage::Password) {
        view.secret = view.page == WifiSetupPage::Password;
        view.title = view.secret ? WifiText::Password : WifiText::Name;
        view.help = view.secret ? WifiText::SecretHelp : WifiText::ContinueCancel;
        copyText(view.label, view.secret ? setup.candidate().ssid : wifiText(WifiText::NameLabel));
        view.revealed = setup.editor().visible();
        const auto value = setup.editor().value();
        for (unsigned i = 0; i < sizeof view.value - 1 && value[i]; ++i)
            view.value[i] = value[i];
    } else if (view.page == WifiSetupPage::ConfirmForget) {
        view.forgetRequest=setup.forgetRequest();
        view.title = WifiText::ConfirmForget; view.help = WifiText::ConfirmHelp;
        copyText(view.label, setup.forgetName());
    } else if(view.page==WifiSetupPage::ConfirmRecovery) {
        view.title=WifiText::ReplaceArchive;view.help=WifiText::RecoveryHelp;
        copyText(view.label,setup.candidate().ssid);
    } else if (view.page == WifiSetupPage::CandidateReady) {
        view.title = WifiText::Prepared; view.help = WifiText::RequestReady;
        copyText(view.label, setup.candidate().ssid);
    } else if (view.page == WifiSetupPage::Networks || view.page == WifiSetupPage::Forget) {
        const bool forgetting = view.page == WifiSetupPage::Forget;
        view.title = forgetting ? WifiText::Forget : WifiText::Networks;
        view.total = forgetting ? setup.savedCount() : setup.count() + 2;
        const unsigned first = std::min(view.position ? view.position - 1 : 0, view.total > 4 ? view.total - 4 : 0);
        for (unsigned index = first; index < view.total && view.rowCount < 4; ++index) {
            auto& row = view.rows[view.rowCount++]; row.selected = index == view.position;
            if (forgetting) copyText(row.label, setup.savedName(index));
            else if (const auto choice = setup.choice(index)) {
                copyText(row.label, choice->network.ssid);
                if (choice->detected) std::snprintf(row.detail, sizeof row.detail, "%d dBm", choice->network.rssi);
                else copyText(row.detail, wifiText(WifiText::Saved));
            } else copyText(row.label, wifiText(index == setup.count() ? WifiText::Manual : WifiText::ForgetAction));
        }
    }
    return view;
}
} // namespace csos
