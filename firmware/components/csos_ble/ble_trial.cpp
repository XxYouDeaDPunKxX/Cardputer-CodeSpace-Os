#include "csos/ble_trial.hpp"

namespace csos {
namespace {
constexpr std::int32_t Timeout = -1001, Malformed = -1002, HciFailure = -1003;
constexpr std::uint32_t CommandMs = 2000, ScanMs = 15000, LifetimeMs = 180000;
bool same(SessionToken a, SessionToken b) {
    return a.context == b.context && a.attempt == b.attempt;
}
} // namespace
BleTrialPacket decodeBleTrialPacket(const std::uint8_t *data, std::size_t size) {
    BleTrialPacket packet;
    if (!data || size < 3 || data[0] != 4 || std::size_t(data[2]) + 3 != size) {
        packet.malformed = true;
        return packet;
    }
    if (data[1] == 0x0e || data[1] == 0x0f) {
        if (size < 7) {
            packet.malformed = true;
            return packet;
        }
        const bool complete = data[1] == 0x0e;
        const unsigned offset = complete ? 4 : 5;
        packet.completion.opcode = std::uint16_t(data[offset] | data[offset + 1] << 8);
        packet.completion.status = data[complete ? 6 : 3];
        // A successful Command Status only accepts an asynchronous command;
        // it does not replace the required Command Complete for these commands.
        packet.hasCompletion = complete || packet.completion.status != 0;
    } else if (data[1] == 0x3e) {
        if (size < 4) {
            packet.malformed = true;
            return packet;
        }
        if (data[3] != 2)
            return packet;
        if (size < 5 || data[4] == 0) {
            packet.malformed = true;
            return packet;
        }
        std::size_t offset = 5;
        for (unsigned n = 0; n < data[4]; ++n) {
            if (offset + 10 > size) {
                packet.malformed = true;
                return packet;
            }
            offset += 10 + data[offset + 8];
            if (offset > size) {
                packet.malformed = true;
                return packet;
            }
        }
        if (offset != size) {
            packet.malformed = true;
            return packet;
        }
        packet.reports = data[4];
    }
    return packet;
}
void BleTrial::step(Step value, std::uint32_t now) {
    step_ = value;
    stepAt_ = now;
    sent_ = false;
    view_.opcode = 0;
}
void BleTrial::fault(std::int32_t error) {
    view_.nativeError = error;
    view_.status.phase = BleTrialPhase::RestartRequired;
    step_ = Step::None;
}
bool BleTrial::request(BleTrialCommand command, SessionToken session, std::uint32_t now) {
    if (!session.context || !session.attempt)
        return false;
    if (command == BleTrialCommand::Start) {
        if (view_.status.phase != BleTrialPhase::Off &&
            view_.status.phase != BleTrialPhase::StartFailed)
            return false;
        if (port_.retained())
            return false;
        auto run = view_.run + 1;
        if (!run)
            ++run;
        view_ = {};
        view_.session = session;
        view_.run = run;
        view_.startedAt = now;
        view_.status.phase = BleTrialPhase::Starting;
        stop_ = scan_ = false;
        step(Step::Begin, now);
        return true;
    }
    if (!same(view_.session, session))
        return false;
    if (command == BleTrialCommand::Stop) {
        if (view_.status.phase == BleTrialPhase::Off ||
            view_.status.phase == BleTrialPhase::StartFailed ||
            view_.status.phase == BleTrialPhase::RestartRequired)
            return false;
        stop_ = true;
        view_.status.phase = BleTrialPhase::Stopping;
        return true;
    }
    if (view_.status.phase != BleTrialPhase::On || step_ != Step::None || stop_)
        return false;
    view_.status.scanCompleted = false;
    view_.status.phase = BleTrialPhase::Starting;
    step(Step::ScanStart, now);
    return true;
}
void BleTrial::sessionClosed(SessionToken session) {
    if (same(view_.session, session))
        request(BleTrialCommand::Stop, session, view_.startedAt);
}
void BleTrial::complete(std::uint32_t now) {
    switch (step_) {
    case Step::Reset:
        step(Step::Mask, now);
        break;
    case Step::Mask:
        step(Step::Parameters, now);
        break;
    case Step::Parameters:
        step(Step::None, now);
        view_.status.phase = BleTrialPhase::On;
        break;
    case Step::ScanStart:
        scan_ = true;
        scanAt_ = now;
        step(Step::None, now);
        view_.status.phase = BleTrialPhase::Scanning;
        break;
    case Step::ScanStop:
        scan_ = false;
        view_.status.scanCompleted = true;
        step(Step::None, now);
        view_.status.phase = BleTrialPhase::On;
        break;
    default:
        break;
    }
}
void BleTrial::tick(std::uint32_t now) {
    const auto phase = view_.status.phase;
    if (phase == BleTrialPhase::Off || phase == BleTrialPhase::StartFailed ||
        phase == BleTrialPhase::RestartRequired)
        return;
    if (now - view_.startedAt >= LifetimeMs)
        stop_ = true;
    if (step_ == Step::Begin) {
        if (stop_) {
            view_.status.phase = BleTrialPhase::Off;
            step_ = Step::None;
            return;
        }
        if (!port_.begin(view_.run)) {
            view_.nativeError = port_.error();
            const bool released = !port_.retained() || port_.close();
            view_.status.phase =
                released ? BleTrialPhase::StartFailed : BleTrialPhase::RestartRequired;
            step_ = Step::None;
            return;
        }
        step(Step::Reset, now);
        return;
    }
    view_.status.reports = port_.reports();
    BleTrialEvent event;
    if (port_.receive(event) && event.run == view_.run) {
        if (event.malformed) {
            ++view_.malformed;
            fault(Malformed);
            return;
        }
        if (sent_ && event.opcode == view_.opcode) {
            view_.hciStatus = event.status;
            if (event.status) {
                fault(HciFailure);
                return;
            }
            complete(now);
        }
    }
    // Cancel an unsent operation without starting radio work just to stop it.
    // A submitted scan-start still needs its completion and explicit scan-stop.
    if (stop_ && !sent_ && !scan_)
        step(Step::Close, now);
    if (step_ == Step::None) {
        if (stop_) {
            view_.status.phase = BleTrialPhase::Stopping;
            step(scan_ ? Step::ScanStop : Step::Close, now);
        } else if (scan_ && now - scanAt_ >= ScanMs) {
            view_.status.phase = BleTrialPhase::Stopping;
            step(Step::ScanStop, now);
        } else
            return;
    }
    if (step_ == Step::Close) {
        if (port_.close()) {
            step_ = Step::None;
            view_.status.phase = BleTrialPhase::Off;
        } else
            fault(port_.error());
        return;
    }
    if (now - stepAt_ >= CommandMs) {
        ++view_.timeouts;
        fault(Timeout);
        return;
    }
    if (sent_ || !port_.available())
        return;
    std::uint8_t command[12]{1, 0, 0, 0};
    switch (step_) {
    case Step::Reset:
        command[1] = 3;
        command[2] = 12;
        break;
    case Step::Mask:
        command[1] = 1;
        command[2] = 12;
        command[3] = 8;
        command[11] = 0x20;
        break;
    case Step::Parameters:
        command[1] = 11;
        command[2] = 32;
        command[3] = 7;
        command[5] = 0x50;
        command[7] = 0x30;
        break;
    case Step::ScanStart:
    case Step::ScanStop:
        command[1] = 12;
        command[2] = 32;
        command[3] = 2;
        command[4] = step_ == Step::ScanStart ? 1 : 0;
        command[5] = 1;
        break;
    default:
        return;
    }
    view_.opcode = std::uint16_t(command[1] | command[2] << 8);
    sent_ = true;
    port_.send(command, 4 + command[3]);
}
} // namespace csos
