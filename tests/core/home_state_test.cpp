#include "csos/home_state.hpp"

#include <cstdlib>
#include <iostream>
#include <limits>

#define CHECK(expression) do { if (!(expression)) { \
    std::cerr << "FAIL line " << __LINE__ << ": " << #expression << '\n'; \
    std::exit(1); } } while (false)

using namespace csos;

static void unknown_and_offline_cannot_enable_lifecycle_actions() {
    HomeState home;
    CHECK(!home.online());
    CHECK(home.host() == HostPhase::Unknown && home.desktop() == DesktopPhase::Unknown);
    CHECK(!home.observeHost(HostPhase::Stopped, 0, home.context()));
    CHECK(!home.canStart(0) && !home.canStop(0) && !home.canConnect(0));
    home.network(true);
    CHECK(!home.canStart(0) && !home.canConnect(0));
    CHECK(home.observeHost(HostPhase::Stopped, 0, home.context()));
    CHECK(home.canStart(0));
    CHECK(!home.lifecyclePending()); // Observation does not dispatch Start.
}

static void start_and_connect_remain_separate_verified_steps() {
    HomeState home;
    home.network(true);
    CHECK(home.observeHost(HostPhase::Stopped, 100, home.context()));
    CHECK(home.canStart(100));
    CHECK(home.requestStart(100));
    CHECK(home.lifecyclePending());
    CHECK(home.host() == HostPhase::Stopped); // Intent is not successful startup.
    CHECK(!home.canStart(100) && !home.canConnect(100));
    CHECK(!home.observeDesktop(DesktopPhase::Ready, 101, home.context()));
    CHECK(home.observeHost(HostPhase::Starting, 102, home.context()));
    CHECK(!home.lifecyclePending());
    CHECK(!home.canConnect(102));
    CHECK(home.observeHost(HostPhase::Running, 103, home.context()));
    CHECK(!home.canConnect(103)); // Running host does not establish service readiness.
    CHECK(home.observeDesktop(DesktopPhase::Ready, 104, home.context()));
    CHECK(home.canConnect(104));
    CHECK(!home.lifecyclePending()); // Availability does not itself connect.
}

static void old_probe_cannot_reenable_connection_after_a_lifecycle_command() {
    HomeState home;
    home.network(true);
    const auto old = home.context();
    CHECK(home.observeHost(HostPhase::Stopped, 1, old));
    CHECK(home.requestStart(2));
    CHECK(home.context() != old);
    CHECK(!home.observeDesktop(DesktopPhase::Ready, 3, old));
    CHECK(home.observeHost(HostPhase::Starting, 4, home.context()));
    CHECK(!home.observeDesktop(DesktopPhase::Ready, 5, old));
    CHECK(!home.canConnect(5));
}

static void stopping_requires_confirmation_and_invalidates_desktop_readiness() {
    HomeState home;
    home.network(true);
    CHECK(home.observeHost(HostPhase::Running, 10, home.context()));
    CHECK(home.observeDesktop(DesktopPhase::Ready, 10, home.context()));
    CHECK(home.canStop(10) && home.canConnect(10));
    CHECK(!home.requestStop(10, false));
    CHECK(home.canConnect(10));
    CHECK(home.requestStop(10, true));
    CHECK(home.lifecyclePending() && !home.canConnect(10));
    CHECK(home.desktop() == DesktopPhase::Unknown);
    CHECK(home.observeHost(HostPhase::Stopping, 11, home.context()));
    CHECK(home.lifecyclePending());
    CHECK(home.observeHost(HostPhase::Stopped, 12, home.context()));
    CHECK(!home.lifecyclePending() && home.canStart(12));
    CHECK(!home.canConnect(12));
}

static void network_and_configuration_changes_discard_old_results_and_pending_work() {
    HomeState home;
    home.network(true);
    auto old = home.context();
    CHECK(home.observeHost(HostPhase::Stopped, 1, old));
    CHECK(home.requestStart(2));
    old = home.context();
    home.network(false);
    CHECK(!home.lifecyclePending());
    home.network(true);
    CHECK(!home.observeHost(HostPhase::Running, 3, old));
    CHECK(!home.observeDesktop(DesktopPhase::Ready, 3, old));
    CHECK(!home.canConnect(3));
    CHECK(home.observeDesktop(DesktopPhase::Ready, 4, home.context()));
    old = home.context();
    home.invalidate(); // Same online network, changed access/network identity.
    CHECK(home.online());
    CHECK(!home.canConnect(4));
    CHECK(!home.observeDesktop(DesktopPhase::Ready, 5, old));
}

static void freshness_handles_zero_timestamp_and_clock_wraparound() {
    HomeState home;
    home.network(true);
    CHECK(home.observeHost(HostPhase::Stopped, 0, home.context()));
    CHECK(home.canStart(30000));
    CHECK(!home.canStart(30001));
    const auto beforeWrap = std::numeric_limits<std::uint32_t>::max() - 10;
    CHECK(home.observeDesktop(DesktopPhase::Ready, beforeWrap, home.context()));
    CHECK(home.canConnect(10));
    CHECK(!home.canConnect(30000));
}

static void service_loss_or_access_rejection_does_not_claim_host_stopped() {
    HomeState home;
    home.network(true);
    CHECK(home.observeHost(HostPhase::Running, 1, home.context()));
    CHECK(home.observeDesktop(DesktopPhase::Ready, 1, home.context()));
    CHECK(home.canConnect(1));
    CHECK(home.observeDesktop(DesktopPhase::Unavailable, 2, home.context()));
    CHECK(!home.canConnect(2));
    CHECK(home.host() == HostPhase::Running);
    CHECK(home.observeDesktop(DesktopPhase::AccessRejected, 3, home.context()));
    CHECK(!home.canConnect(3) && home.host() == HostPhase::Running);
}

static void verified_service_can_work_without_a_github_lifecycle_observation() {
    HomeState home;
    home.network(true);
    CHECK(home.observeDesktop(DesktopPhase::Ready, 1, home.context()));
    CHECK(home.host() == HostPhase::Unknown);
    CHECK(home.canConnect(1));
    CHECK(!home.canStart(1) && !home.canStop(1));
    CHECK(home.observeHost(HostPhase::Unavailable, 2, home.context()));
    CHECK(home.canConnect(2));
}

static void failed_request_requires_recheck_without_inventing_success() {
    HomeState home;
    home.network(true);
    CHECK(home.observeHost(HostPhase::Stopped, 1, home.context()));
    const auto old = home.context();
    CHECK(home.requestStart(2));
    CHECK(!home.requestFailed(old));
    CHECK(home.lifecyclePending());
    CHECK(home.requestFailed(home.context()));
    CHECK(!home.lifecyclePending());
    CHECK(home.host() == HostPhase::Unknown && !home.canStart(3));
    CHECK(!home.requestFailed(home.context()));
}

int main() {
    unknown_and_offline_cannot_enable_lifecycle_actions();
    start_and_connect_remain_separate_verified_steps();
    old_probe_cannot_reenable_connection_after_a_lifecycle_command();
    stopping_requires_confirmation_and_invalidates_desktop_readiness();
    network_and_configuration_changes_discard_old_results_and_pending_work();
    freshness_handles_zero_timestamp_and_clock_wraparound();
    service_loss_or_access_rejection_does_not_claim_host_stopped();
    verified_service_can_work_without_a_github_lifecycle_observation();
    failed_request_requires_recheck_without_inventing_success();
    std::cout << "Home readiness: 9 reference-flow scenarios passed.\n";
}
