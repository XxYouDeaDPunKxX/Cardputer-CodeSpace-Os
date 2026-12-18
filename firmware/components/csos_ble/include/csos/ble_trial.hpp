#pragma once
#include "csos/ble_trial_status.hpp"
#include "csos/session_state.hpp"
#include <cstddef>

namespace csos {
struct BleTrialEvent {
    std::uint32_t run = 0;
    std::uint16_t opcode = 0;
    std::uint8_t status = 0;
    bool malformed = false;
};
struct BleTrialPacket {
    BleTrialEvent completion{};
    std::uint32_t reports = 0;
    bool hasCompletion = false, malformed = false;
};
BleTrialPacket decodeBleTrialPacket(const std::uint8_t *, std::size_t);
struct BleTrialSnapshot {
    BleTrialStatus status{};
    SessionToken session{};
    std::uint32_t run = 0, startedAt = 0, timeouts = 0, malformed = 0;
    std::int32_t nativeError = 0;
    std::uint16_t opcode = 0;
    std::uint8_t hciStatus = 0;
};
// The worker alone calls this interface. The device port owns bounded callback
// handoff and checks quiescence before releasing the SDK controller.
struct BleTrialPort {
    virtual ~BleTrialPort() = default;
    virtual bool begin(std::uint32_t run) = 0;
    virtual bool close() = 0;
    virtual bool retained() const = 0;
    virtual std::int32_t error() const = 0;
    virtual bool available() = 0;
    virtual void send(const std::uint8_t *, std::size_t) = 0;
    virtual bool receive(BleTrialEvent &) = 0;
    virtual std::uint32_t reports() const = 0;
};
class BleTrial {
  public:
    explicit BleTrial(BleTrialPort &port) : port_(port) {}
    bool request(BleTrialCommand, SessionToken, std::uint32_t now);
    void sessionClosed(SessionToken);
    void tick(std::uint32_t now);
    BleTrialSnapshot snapshot() const { return view_; }

  private:
    enum class Step : std::uint8_t {
        None,
        Begin,
        Reset,
        Mask,
        Parameters,
        ScanStart,
        ScanStop,
        Close
    };
    void step(Step, std::uint32_t);
    void fault(std::int32_t);
    void complete(std::uint32_t);
    BleTrialPort &port_;
    BleTrialSnapshot view_{};
    Step step_ = Step::None;
    std::uint32_t stepAt_ = 0, scanAt_ = 0;
    bool sent_ = false, stop_ = false, scan_ = false;
};
} // namespace csos
