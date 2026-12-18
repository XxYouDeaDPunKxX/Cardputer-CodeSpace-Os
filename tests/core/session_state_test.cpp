#include "csos/session_state.hpp"
#include "csos/home_state.hpp"

#include <cstdlib>
#include <iostream>

#define CHECK(expression) do { \
    if (!(expression)) { \
        std::cerr << "FAIL line " << __LINE__ << ": " << #expression << '\n'; \
        std::exit(1); \
    } \
} while (false)

using csos::HostPhase;
using csos::SessionPhase;
using csos::SessionState;
using csos::SessionToken;

static SessionToken activate(SessionState& state) {
    const auto token = state.begin();
    CHECK(state.phase() == SessionPhase::Connecting);
    CHECK(state.transportConnected(token));
    CHECK(state.phase() == SessionPhase::Authenticating);
    CHECK(state.authenticated(token));
    CHECK(state.phase() == SessionPhase::Negotiating);
    CHECK(state.negotiated(token));
    CHECK(state.phase() == SessionPhase::AwaitingImage);
    CHECK(state.imagePresented(token));
    CHECK(state.phase() == SessionPhase::Active);
    return token;
}

static void complete_session_requires_verified_progress() {
    SessionState state;
    const auto token = activate(state);
    CHECK(state.imagePresented(token));
    CHECK(state.phase() == SessionPhase::Active);
}

static void early_images_cannot_activate_a_session() {
    SessionState state;
    const auto token = state.begin();
    CHECK(!state.imagePresented(token));
    CHECK(state.phase() == SessionPhase::Connecting);
    CHECK(state.transportConnected(token));
    CHECK(!state.imagePresented(token));
    CHECK(state.phase() == SessionPhase::Authenticating);
    CHECK(state.authenticated(token));
    CHECK(!state.imagePresented(token));
    CHECK(state.phase() == SessionPhase::Negotiating);
}

static void out_of_order_events_leave_the_current_phase_unchanged() {
    SessionState state;
    const auto token = state.begin();
    CHECK(!state.negotiated(token));
    CHECK(!state.authenticated(token));
    CHECK(state.phase() == SessionPhase::Connecting);
    CHECK(state.transportConnected(token));
    CHECK(!state.transportConnected(token));
    CHECK(!state.negotiated(token));
    CHECK(state.phase() == SessionPhase::Authenticating);
}

static void callbacks_from_an_old_attempt_do_not_affect_the_new_one() {
    SessionState state;
    const auto old = state.begin();
    const auto current = state.begin();
    CHECK(old.attempt != current.attempt);
    CHECK(!state.transportConnected(old));
    CHECK(!state.authenticated(old));
    CHECK(!state.requestClose(old));
    CHECK(!state.closed(old));
    CHECK(!state.failed(old));
    CHECK(state.phase() == SessionPhase::Connecting);
    CHECK(state.transportConnected(current));
    CHECK(state.phase() == SessionPhase::Authenticating);
}

static void context_invalidation_cannot_revive_or_poison_a_new_session() {
    SessionState state;
    const auto old = activate(state);
    state.invalidateContext();
    CHECK(state.phase() == SessionPhase::Failed);
    CHECK(!state.imagePresented(old));
    const auto current = state.begin();
    CHECK(old.context != current.context);
    CHECK(!state.failed(old));
    CHECK(!state.imagePresented(old));
    CHECK(!state.transportConnected(old));
    CHECK(state.phase() == SessionPhase::Connecting);
    CHECK(state.transportConnected(current));
}

static void cancellation_waits_for_close_and_rejects_late_progress() {
    SessionState state;
    const auto token = state.begin();
    CHECK(state.requestClose(token));
    CHECK(state.phase() == SessionPhase::Closing);
    CHECK(!state.transportConnected(token));
    CHECK(!state.imagePresented(token));
    CHECK(state.closed(token));
    CHECK(state.phase() == SessionPhase::Idle);
    CHECK(!state.closed(token));
    CHECK(!state.failed(token));
    CHECK(!state.imagePresented(token));
    CHECK(state.phase() == SessionPhase::Idle);
}

static void transport_failure_does_not_stop_the_linux_host() {
    SessionState state;
    csos::HomeState home;
    home.network(true);
    CHECK(home.observeHost(HostPhase::Running,1,home.context()));
    const auto token = activate(state);
    CHECK(state.failed(token));
    CHECK(state.phase() == SessionPhase::Failed);
    CHECK(home.host() == HostPhase::Running);
    state.invalidateContext();
    CHECK(home.host() == HostPhase::Running);
}

static void idle_context_changes_do_not_create_a_session_failure() {
    SessionState state;
    state.invalidateContext();
    CHECK(state.phase() == SessionPhase::Idle);
    CHECK(!state.failed({0, 0}));
    CHECK(!state.requestClose({0, 0}));
    CHECK(state.phase() == SessionPhase::Idle);
}

int main() {
    complete_session_requires_verified_progress();
    early_images_cannot_activate_a_session();
    out_of_order_events_leave_the_current_phase_unchanged();
    callbacks_from_an_old_attempt_do_not_affect_the_new_one();
    context_invalidation_cannot_revive_or_poison_a_new_session();
    cancellation_waits_for_close_and_rejects_late_progress();
    transport_failure_does_not_stop_the_linux_host();
    idle_context_changes_do_not_create_a_session_failure();
    std::cout << "Session lifecycle: 8 scenarios passed.\n";
}
