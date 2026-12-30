#pragma once

#include <cstdint>

namespace csos {

enum class SessionPhase : std::uint8_t {
    Idle, Connecting, Authenticating, Negotiating, AwaitingImage,
    Active, Closing, Failed,
};

struct SessionToken {
    std::uint32_t context;
    std::uint32_t attempt;
};

class SessionState {
public:
    SessionToken begin();
    bool transportConnected(SessionToken token);
    bool authenticated(SessionToken token);
    bool negotiated(SessionToken token);
    bool imagePresented(SessionToken token);
    bool requestClose(SessionToken token);
    bool closed(SessionToken token);
    bool failed(SessionToken token);
    void invalidateContext();

    SessionPhase phase() const { return phase_; }

private:
    bool current(SessionToken token) const;
    bool transition(SessionToken token, SessionPhase from, SessionPhase to);

    std::uint32_t context_ = 1;
    std::uint32_t attempt_ = 0;
    SessionPhase phase_ = SessionPhase::Idle;
};

} // namespace csos
