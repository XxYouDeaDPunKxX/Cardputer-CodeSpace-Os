#include "csos/home_view.hpp"

#include <cstring>

namespace csos {

const char* homeText(HomeText text) {
    static constexpr const char* catalog[]{
        "CS OS", "Desktop access", "Wi-Fi", "Codespace", "Desktop", "Connected",
        "Disconnected", "Unknown", "Stopped", "Starting", "Running", "Stopping",
        "Unavailable", "Ready", "Access rejected", "Waiting for network", "Waiting for start",
        "Waiting for Codespace", "Checking request", "Needs check", "Choose network",
        "Start Codespace", "Connect", "Check status", "Check access", "Check desktop", "Manage",
        "Tab: choose  Enter: open", "R: check",
        "Cancel change", "Restoring network", "Disconnecting", "Opt / Esc: cancel", "Waiting for network cleanup", "Changing network",
        "Connecting", "Authenticating", "Closing connection", "Cancel connection",
    };
    static_assert(sizeof catalog / sizeof *catalog == static_cast<unsigned>(HomeText::Count));
    const auto index = static_cast<unsigned>(text);
    return index < static_cast<unsigned>(HomeText::Count) ? catalog[index] : catalog[static_cast<unsigned>(HomeText::Unknown)];
}

HomeView homeView(const HomeState& state, std::uint32_t now, const char* network, HomeFocus focus) {
    HomeView view;
    view.context = state.context();
    view.online = state.online();
    view.pending = state.lifecyclePending();
    view.host = state.host();
    view.desktop = state.desktop();
    view.hostFresh = state.hostObservationFresh(now);
    view.desktopFresh = state.desktopObservationFresh(now);
    view.focus = focus;
    if (network) std::strncpy(view.network, network, sizeof view.network - 1);
    view.primaryEnabled = true;
    if (!view.online) {
        view.phase = HomePhase::Offline;
        view.primary = HomeAction::ChooseNetwork;
    } else if (view.pending) {
        view.phase = HomePhase::RequestPending;
        view.primaryEnabled = false;
    } else if (state.canConnect(now)) {
        view.phase = HomePhase::Ready;
        view.primary = HomeAction::ConnectDesktop;
    } else if (state.canStart(now)) {
        view.phase = HomePhase::Stopped;
        view.primary = HomeAction::StartCodespace;
    } else if (view.hostFresh && (view.host == HostPhase::Starting || view.host == HostPhase::Stopping)) {
        view.phase = HomePhase::Starting;
        view.primaryEnabled = false;
    } else if (view.desktopFresh && view.desktop == DesktopPhase::AccessRejected) {
        view.phase = HomePhase::AccessRejected;
    } else if (view.hostFresh && view.host == HostPhase::Running) {
        view.phase = HomePhase::WaitingService;
    }
    return view;
}

HomeText homePrimaryText(const HomeView& view) {
    if(view.phase==HomePhase::ClosingDesktop) return HomeText::ClosingDesktop;
    if(view.phase==HomePhase::RestoringNetwork) return HomeText::RestoringNetwork;
    if(view.phase==HomePhase::DisconnectingNetwork) return HomeText::DisconnectingNetwork;
    if (view.phase == HomePhase::RequestPending) return HomeText::CheckingRequest;
    if (view.phase == HomePhase::Starting) return view.host == HostPhase::Stopping ? HomeText::Stopping : HomeText::Starting;
    switch (view.primary) {
    case HomeAction::ChooseNetwork: return HomeText::ChooseNetwork;
    case HomeAction::StartCodespace: return HomeText::StartCodespace;
    case HomeAction::ConnectDesktop: return HomeText::ConnectDesktop;
    case HomeAction::Manage: return HomeText::Manage;
    case HomeAction::CancelNetworkChange: return HomeText::CancelNetworkChange;
    case HomeAction::CancelDesktop:return HomeText::CancelDesktop;
    case HomeAction::CheckStatus:
        if (view.phase == HomePhase::AccessRejected) return HomeText::CheckAccess;
        return view.phase == HomePhase::WaitingService ? HomeText::CheckDesktop : HomeText::CheckStatus;
    }
    return HomeText::Unknown;
}

HomeText homeHostText(const HomeView& view) {
    if (!view.online) return HomeText::WaitingNetwork;
    if (view.pending) return HomeText::CheckingRequest;
    if (!view.hostFresh) return HomeText::Unknown;
    switch (view.host) {
    case HostPhase::Stopped: return HomeText::Stopped;
    case HostPhase::Starting: return HomeText::Starting;
    case HostPhase::Running: return HomeText::Running;
    case HostPhase::Stopping: return HomeText::Stopping;
    case HostPhase::Unavailable: return HomeText::Unavailable;
    case HostPhase::Unknown: return HomeText::Unknown;
    }
    return HomeText::Unknown;
}

HomeText homeDesktopText(const HomeView& view) {
    if(view.phase==HomePhase::ConnectingDesktop)return HomeText::ConnectingDesktop;
    if(view.phase==HomePhase::AuthenticatingDesktop)return HomeText::AuthenticatingDesktop;
    if(view.phase==HomePhase::ClosingDesktop)return HomeText::ClosingDesktop;
    if (!view.online) return HomeText::WaitingNetwork;
    if (view.pending) return HomeText::WaitingCodespace;
    if (view.desktopFresh) {
        if (view.desktop == DesktopPhase::Ready) return HomeText::Ready;
        if (view.desktop == DesktopPhase::AccessRejected) return HomeText::AccessRejected;
        if (view.desktop == DesktopPhase::Unavailable) return HomeText::Unavailable;
    }
    return view.hostFresh && view.host == HostPhase::Stopped ? HomeText::WaitingStart : HomeText::NeedsCheck;
}

bool homeActionAllowed(HomeAction action, std::uint32_t context, const HomeState& state, std::uint32_t now) {
    if (context != state.context()) return false;
    switch (action) {
    case HomeAction::ChooseNetwork: return !state.online();
    case HomeAction::StartCodespace: return state.canStart(now);
    case HomeAction::ConnectDesktop: return state.canConnect(now);
    case HomeAction::CheckStatus: return true;
    case HomeAction::Manage: return true;
    case HomeAction::CancelNetworkChange: return false; // Requires current NetworkRuntime identity, not just Home facts.
    case HomeAction::CancelDesktop:return false; // Current application session token owns cancellation.
    }
    return false;
}

HomeFocus homeNextFocus(HomeFocus focus) {
    return focus == HomeFocus::Primary ? HomeFocus::Manage : HomeFocus::Primary;
}

bool homeHit(int x, int y, HomeFocus& out) {
    if (y < 174 || y >= 214) return false;
    if (x >= 8 && x < 187) { out = HomeFocus::Primary; return true; }
    if (x >= 197 && x < 312) { out = HomeFocus::Manage; return true; }
    return false;
}

} // namespace csos
