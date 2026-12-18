#pragma once

#include <cstdint>

namespace csos {

class KeypadBus {
public:
    virtual ~KeypadBus() = default;
    virtual bool read(std::uint8_t reg, std::uint8_t& value) = 0;
    virtual bool write(std::uint8_t reg, std::uint8_t value) = 0;
};

enum class KeypadKind : std::uint8_t { NotReady, Empty, Pressed, Released, Reset, Invalid };
enum class KeypadFault : std::uint8_t { None, Io, Overflow, InvalidCount, NotDrained };

struct KeypadSample {
    KeypadKind kind;
    std::uint8_t column = 0;
    std::uint8_t row = 0;
};

// Single-owner physical ADV keyboard. A Reset invalidates all held keys from
// this source; recovery requires explicit initialize(). No text/keymap policy.
class Keypad {
public:
    explicit Keypad(KeypadBus& bus) : bus_(bus) {}
    bool initialize();
    // IRQ is a hint: a partially drained FIFO still progresses without it.
    KeypadSample poll(bool interruptPending=true);
    KeypadFault fault() const { return fault_; }
    bool ready() const { return ready_; }

private:
    KeypadSample fail(KeypadFault reason);
    KeypadBus& bus_;
    std::uint64_t held_ = 0;
    KeypadFault fault_ = KeypadFault::None;
    bool ready_ = false, draining_ = false;
};

} // namespace csos
