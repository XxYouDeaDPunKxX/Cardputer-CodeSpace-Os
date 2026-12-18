#pragma once

#include <cstdint>

namespace csos {

enum class HostPhase : std::uint8_t { Unknown, Stopped, Starting, Running, Stopping, Unavailable };

enum class DesktopPhase : std::uint8_t { Unknown, Ready, Unavailable, AccessRejected };

// Home displays these verified facts; it does not dispatch lifecycle/session
// operations. Start and Connect remain separate explicit product actions.
class HomeState {
public:
    explicit HomeState(std::uint32_t freshnessMs = 30000) : freshnessMs_(freshnessMs) {}
    void network(bool online);
    void invalidate();
    std::uint32_t context() const { return context_; }
    bool observeHost(HostPhase phase, std::uint32_t now, std::uint32_t context);
    bool observeDesktop(DesktopPhase phase, std::uint32_t now, std::uint32_t context);
    bool requestStart(std::uint32_t now);
    bool requestStop(std::uint32_t now, bool confirmed);
    bool requestFailed(std::uint32_t context);
    bool canStart(std::uint32_t now) const;
    bool canStop(std::uint32_t now) const;
    bool canConnect(std::uint32_t now) const;
    bool online() const { return online_; }
    HostPhase host() const { return host_; }
    DesktopPhase desktop() const { return desktop_; }
    bool lifecyclePending() const { return pending_; }
    bool hostObservationFresh(std::uint32_t now) const { return hostChecked_ && fresh(now, hostAt_); }
    std::uint32_t hostObservedAt() const { return hostAt_; }
    bool desktopObservationFresh(std::uint32_t now) const { return desktopChecked_ && fresh(now, desktopAt_); }

private:
    bool current(std::uint32_t context) const;
    bool fresh(std::uint32_t now, std::uint32_t at) const;
    void request(HostPhase target);
    std::uint32_t freshnessMs_, context_ = 0, hostAt_ = 0, desktopAt_ = 0;
    HostPhase host_ = HostPhase::Unknown, requested_ = HostPhase::Unknown;
    DesktopPhase desktop_ = DesktopPhase::Unknown;
    bool online_ = false, pending_ = false, hostChecked_ = false, desktopChecked_ = false;
};

} // namespace csos
