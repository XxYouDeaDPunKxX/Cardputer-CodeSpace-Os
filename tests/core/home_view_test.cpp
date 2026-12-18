#include "csos/home_view.hpp"

#include <cstdlib>
#include <cstring>
#include <iostream>

#define CHECK(expression) do { if (!(expression)) { \
    std::cerr << "FAIL line " << __LINE__ << ": " << #expression << '\n'; \
    std::exit(1); } } while (false)

using namespace csos;

static void offline_view_keeps_network_setup_and_manage_separate() {
    HomeState state;
    const auto view = homeView(state, 0, nullptr, HomeFocus::Primary);
    CHECK(view.phase == HomePhase::Offline);
    CHECK(view.primary == HomeAction::ChooseNetwork && view.primaryEnabled);
    CHECK(homePrimaryText(view) == HomeText::ChooseNetwork);
    CHECK(homeHostText(view) == HomeText::WaitingNetwork);
    CHECK(homeDesktopText(view) == HomeText::WaitingNetwork);
    CHECK(homeActionAllowed(HomeAction::Manage, view.context, state, 0));
    CHECK(!homeActionAllowed(HomeAction::ConnectDesktop, view.context, state, 0));
}

static void snapshots_preserve_explicit_start_wait_then_connect() {
    HomeState state;
    state.network(true);
    CHECK(state.observeHost(HostPhase::Stopped, 1, state.context()));
    auto view = homeView(state, 1, "test-network", HomeFocus::Primary);
    CHECK(view.phase == HomePhase::Stopped && view.primary == HomeAction::StartCodespace);
    CHECK(homePrimaryText(view) == HomeText::StartCodespace);
    CHECK(homeDesktopText(view) == HomeText::WaitingStart);
    CHECK(homeActionAllowed(view.primary, view.context, state, 1));
    CHECK(state.requestStart(2));
    view = homeView(state, 2, "test-network", HomeFocus::Primary);
    CHECK(view.phase == HomePhase::RequestPending && !view.primaryEnabled);
    CHECK(homeHostText(view) == HomeText::CheckingRequest);
    CHECK(homeDesktopText(view) == HomeText::WaitingCodespace);
    CHECK(state.observeHost(HostPhase::Starting, 3, state.context()));
    view = homeView(state, 3, "test-network", HomeFocus::Primary);
    CHECK(view.phase == HomePhase::Starting && !view.primaryEnabled);
    CHECK(state.observeHost(HostPhase::Running, 4, state.context()));
    view = homeView(state, 4, "test-network", HomeFocus::Primary);
    CHECK(view.phase == HomePhase::WaitingService);
    CHECK(view.primary == HomeAction::CheckStatus && view.primaryEnabled);
    CHECK(homePrimaryText(view) == HomeText::CheckDesktop);
    CHECK(state.observeDesktop(DesktopPhase::Ready, 5, state.context()));
    view = homeView(state, 5, "test-network", HomeFocus::Primary);
    CHECK(view.phase == HomePhase::Ready && view.primary == HomeAction::ConnectDesktop);
    CHECK(homePrimaryText(view) == HomeText::ConnectDesktop);
}

static void expired_facts_are_not_presented_as_current_verified_status() {
    HomeState state;
    state.network(true);
    CHECK(state.observeHost(HostPhase::Running, 0, state.context()));
    CHECK(state.observeDesktop(DesktopPhase::Ready, 0, state.context()));
    const auto view = homeView(state, 30001, "test-network", HomeFocus::Primary);
    CHECK(!view.hostFresh && !view.desktopFresh);
    CHECK(homeHostText(view) == HomeText::Unknown);
    CHECK(homeDesktopText(view) == HomeText::NeedsCheck);
    CHECK(view.primary == HomeAction::CheckStatus);
}

static void rejected_access_and_independent_ready_service_have_distinct_views() {
    HomeState state;
    state.network(true);
    CHECK(state.observeDesktop(DesktopPhase::AccessRejected, 1, state.context()));
    auto view = homeView(state, 1, "test-network", HomeFocus::Primary);
    CHECK(view.phase == HomePhase::AccessRejected);
    CHECK(homeDesktopText(view) == HomeText::AccessRejected);
    CHECK(homePrimaryText(view) == HomeText::CheckAccess);
    CHECK(state.observeDesktop(DesktopPhase::Ready, 2, state.context()));
    view = homeView(state, 2, "test-network", HomeFocus::Primary);
    CHECK(view.primary == HomeAction::ConnectDesktop && view.primaryEnabled);
    CHECK(homeHostText(view) == HomeText::Unknown);
}

static void copied_network_name_is_bounded_and_does_not_keep_a_caller_pointer() {
    HomeState state;
    state.network(true);
    char name[] = "sample-network";
    auto view = homeView(state, 0, name, HomeFocus::Manage);
    name[0] = 'X';
    CHECK(std::strcmp(view.network, "sample-network") == 0);
    view = homeView(state, 0, "12345678901234567890123456789012MORE", HomeFocus::Primary);
    CHECK(std::strlen(view.network) == 32 && view.network[32] == 0);
    CHECK(view.focus == HomeFocus::Primary);
}

static void old_displayed_action_is_never_reinterpreted_as_a_new_current_action() {
    HomeState state;
    state.network(true);
    CHECK(state.observeHost(HostPhase::Stopped, 1, state.context()));
    const auto old = homeView(state, 1, "network", HomeFocus::Primary);
    CHECK(state.observeHost(HostPhase::Running, 2, state.context()));
    CHECK(state.observeDesktop(DesktopPhase::Ready, 2, state.context()));
    CHECK(!homeActionAllowed(old.primary, old.context, state, 2));
    CHECK(homeActionAllowed(HomeAction::ConnectDesktop, old.context, state, 2));
    CHECK(!homeActionAllowed(HomeAction::ConnectDesktop, old.context, state, 30003));
    state.invalidate();
    CHECK(!homeActionAllowed(HomeAction::Manage, old.context, state, 3));
}

static void focus_and_hits_use_the_reference_control_geometry() {
    CHECK(homeNextFocus(HomeFocus::Primary) == HomeFocus::Manage);
    CHECK(homeNextFocus(HomeFocus::Manage) == HomeFocus::Primary);
    HomeFocus focus = HomeFocus::Manage;
    CHECK(homeHit(8,174,focus) && focus == HomeFocus::Primary);
    CHECK(homeHit(186,213,focus) && focus == HomeFocus::Primary);
    CHECK(homeHit(197,174,focus) && focus == HomeFocus::Manage);
    CHECK(homeHit(311,213,focus) && focus == HomeFocus::Manage);
    CHECK(!homeHit(187,190,focus));
    CHECK(!homeHit(312,190,focus));
    CHECK(!homeHit(200,214,focus));
    CHECK(!homeHit(-1,174,focus));
}

static void catalog_copy_is_english_without_becoming_command_identity() {
    CHECK(std::strcmp(homeText(HomeText::Title), "Desktop access") == 0);
    CHECK(std::strcmp(homeText(HomeText::StartCodespace), "Start Codespace") == 0);
    CHECK(std::strcmp(homeText(HomeText::ConnectDesktop), "Connect") == 0);
    CHECK(std::strcmp(homeText(HomeText::Manage), "Manage") == 0);
    CHECK(homeText(HomeText::Unknown)[0] != 0);
}

int main() {
    offline_view_keeps_network_setup_and_manage_separate();
    snapshots_preserve_explicit_start_wait_then_connect();
    expired_facts_are_not_presented_as_current_verified_status();
    rejected_access_and_independent_ready_service_have_distinct_views();
    copied_network_name_is_bounded_and_does_not_keep_a_caller_pointer();
    old_displayed_action_is_never_reinterpreted_as_a_new_current_action();
    focus_and_hits_use_the_reference_control_geometry();
    catalog_copy_is_english_without_becoming_command_identity();
    std::cout << "Home presentation: 8 typed-state scenarios passed.\n";
}
