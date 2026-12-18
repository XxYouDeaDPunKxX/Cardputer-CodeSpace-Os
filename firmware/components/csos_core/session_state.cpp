#include "csos/session_state.hpp"

namespace csos {

SessionToken SessionState::begin() {
    if (++attempt_ == 0) ++attempt_;
    phase_ = SessionPhase::Connecting;
    return {context_, attempt_};
}

bool SessionState::current(SessionToken token) const {
    return attempt_ != 0 && token.context == context_ && token.attempt == attempt_;
}

bool SessionState::transition(SessionToken token, SessionPhase from, SessionPhase to) {
    if (!current(token) || phase_ != from) return false;
    phase_ = to;
    return true;
}

bool SessionState::transportConnected(SessionToken token) {
    return transition(token, SessionPhase::Connecting, SessionPhase::Authenticating);
}

bool SessionState::authenticated(SessionToken token) {
    return transition(token, SessionPhase::Authenticating, SessionPhase::Negotiating);
}

bool SessionState::negotiated(SessionToken token) {
    return transition(token, SessionPhase::Negotiating, SessionPhase::AwaitingImage);
}

bool SessionState::imagePresented(SessionToken token) {
    if (phase_ == SessionPhase::Active) return current(token);
    return transition(token, SessionPhase::AwaitingImage, SessionPhase::Active);
}

bool SessionState::requestClose(SessionToken token) {
    if (!current(token) || phase_ == SessionPhase::Idle ||
        phase_ == SessionPhase::Failed || phase_ == SessionPhase::Closing) return false;
    phase_ = SessionPhase::Closing;
    return true;
}

bool SessionState::closed(SessionToken token) {
    return transition(token, SessionPhase::Closing, SessionPhase::Idle);
}

bool SessionState::failed(SessionToken token) {
    if (!current(token) || phase_ == SessionPhase::Idle || phase_ == SessionPhase::Failed)
        return false;
    phase_ = SessionPhase::Failed;
    return true;
}

void SessionState::invalidateContext() {
    ++context_;
    attempt_ = 0;
    if (phase_ != SessionPhase::Idle) phase_ = SessionPhase::Failed;
}

} // namespace csos
