#pragma once

#include "csos/home_state.hpp"

namespace csos {

enum class HomeAction : std::uint8_t { ChooseNetwork, StartCodespace, ConnectDesktop, CheckStatus, Manage, CancelNetworkChange,CancelDesktop };
enum class HomeFocus : std::uint8_t { Primary, Manage };
enum class HomePhase : std::uint8_t { Offline, Checking, Stopped, Starting, WaitingService, Ready, AccessRejected, RequestPending,
    ChangingNetwork,RestoringNetwork,DisconnectingNetwork,ConnectingDesktop,AuthenticatingDesktop,ClosingDesktop };
enum class HomeText : std::uint8_t {
    Brand, Title, Wifi, Codespace, Desktop, Connected, Offline, Unknown, Stopped,
    Starting, Running, Stopping, Unavailable, Ready, AccessRejected, WaitingNetwork,
    WaitingStart, WaitingCodespace, CheckingRequest, NeedsCheck, ChooseNetwork,
    StartCodespace, ConnectDesktop, CheckStatus, CheckAccess, CheckDesktop, Manage,
    Footer, Refresh, CancelNetworkChange, RestoringNetwork, DisconnectingNetwork, CancelNetworkHelp, WaitNetworkHelp, ChangingNetwork,
    ConnectingDesktop,AuthenticatingDesktop,ClosingDesktop,CancelDesktop,Count,
};

struct HomeView {
    HomePhase phase = HomePhase::Checking;
    HomeAction primary = HomeAction::CheckStatus;
    HomeFocus focus = HomeFocus::Primary;
    std::uint32_t context = 0;
    std::uint32_t networkAttempt = 0;
    HostPhase host = HostPhase::Unknown;
    DesktopPhase desktop = DesktopPhase::Unknown;
    bool primaryEnabled = false, online = false, pending = false;
    bool hostFresh = false, desktopFresh = false;
    bool manageEnabled = true;
    char network[33]{};
    char notice[64]{};
};

HomeView homeView(const HomeState&, std::uint32_t now, const char* network, HomeFocus);
const char* homeText(HomeText);
HomeText homePrimaryText(const HomeView&);
HomeText homeHostText(const HomeView&);
HomeText homeDesktopText(const HomeView&);
bool homeActionAllowed(HomeAction, std::uint32_t viewContext, const HomeState&, std::uint32_t now);
HomeFocus homeNextFocus(HomeFocus);
// Coordinates must already be mapped by an accepted calibration at the caller.
bool homeHit(int x, int y, HomeFocus& out);

} // namespace csos
