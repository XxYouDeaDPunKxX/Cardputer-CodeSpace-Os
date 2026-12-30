#include "csos/home_state.hpp"

namespace csos {

void HomeState::network(bool value) {
    if (online_ == value) return;
    online_ = value;
    invalidate();
}

void HomeState::invalidate() {
    ++context_;
    host_ = requested_ = HostPhase::Unknown;
    desktop_ = DesktopPhase::Unknown;
    hostChecked_ = desktopChecked_ = pending_ = false;
}

bool HomeState::current(std::uint32_t context) const { return online_ && context == context_; }
bool HomeState::fresh(std::uint32_t now, std::uint32_t at) const {
    return std::uint32_t(now - at) <= freshnessMs_;
}

bool HomeState::observeHost(HostPhase phase, std::uint32_t now, std::uint32_t context) {
    if (!current(context)) return false;
    host_ = phase;
    hostAt_ = now;
    hostChecked_ = true;
    if (phase == HostPhase::Stopped) {
        desktop_ = DesktopPhase::Unknown;
        desktopChecked_ = false;
    }
    if (pending_ && ((requested_ == HostPhase::Running &&
                      (phase == HostPhase::Starting || phase == HostPhase::Running)) ||
                     (requested_ == HostPhase::Stopped && phase == HostPhase::Stopped))) {
        pending_ = false;
        requested_ = HostPhase::Unknown;
    }
    return true;
}

bool HomeState::observeDesktop(DesktopPhase phase, std::uint32_t now, std::uint32_t context) {
    if (!current(context) || pending_) return false;
    desktop_ = phase;
    desktopAt_ = now;
    desktopChecked_ = true;
    return true;
}

void HomeState::request(HostPhase target) {
    // Invalidate pre-request probes without turning intent into a new host fact.
    ++context_;
    pending_ = true;
    requested_ = target;
    desktop_ = DesktopPhase::Unknown;
    desktopChecked_ = false;
}

bool HomeState::requestStart(std::uint32_t now) {
    if (!canStart(now)) return false;
    request(HostPhase::Running);
    return true;
}

bool HomeState::requestStop(std::uint32_t now, bool confirmed) {
    if (!confirmed || !canStop(now)) return false;
    request(HostPhase::Stopped);
    return true;
}

bool HomeState::requestFailed(std::uint32_t context) {
    if (!current(context) || !pending_) return false;
    pending_ = false;
    requested_ = host_ = HostPhase::Unknown;
    hostChecked_ = false;
    return true;
}

bool HomeState::canStart(std::uint32_t now) const {
    return online_ && !pending_ && hostChecked_ && host_ == HostPhase::Stopped && fresh(now, hostAt_);
}

bool HomeState::canStop(std::uint32_t now) const {
    return online_ && !pending_ && hostChecked_ && host_ == HostPhase::Running && fresh(now, hostAt_);
}

bool HomeState::canConnect(std::uint32_t now) const {
    return online_ && !pending_ && desktopChecked_ && desktop_ == DesktopPhase::Ready && fresh(now, desktopAt_);
}

} // namespace csos
