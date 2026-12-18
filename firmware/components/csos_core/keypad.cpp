#include "csos/keypad.hpp"

namespace csos {

namespace {
constexpr std::uint8_t Config = 0x01, Status = 0x02, Count = 0x03, Event = 0x04;
constexpr std::uint8_t Overflow = 0x08;
}

KeypadSample Keypad::fail(KeypadFault reason) {
    fault_ = reason;
    ready_ = false;
    held_ = 0;
    draining_ = false;
    return {KeypadKind::Reset};
}

bool Keypad::initialize() {
    ready_ = false;
    held_ = 0;
    draining_ = false;
    fault_ = KeypadFault::None;
    // Keypad-only 7 x 8 scanning through the existing board I2C owner.
    const std::uint8_t settings[][2] = {
        {Config, 0}, {0x1D, 0x7F}, {0x1E, 0xFF}, {0x1F, 0},
        {0x20, 0}, {0x21, 0}, {0x22, 0}, // No GPIO events.
        {0x29, 0}, {0x2A, 0}, {0x2B, 0}, // Debounce enabled.
        {0x03, 0}, // Keypad lock disabled; count bits are read-only.
    };
    for (const auto& setting : settings) {
        if (!bus_.write(setting[0], setting[1])) { fail(KeypadFault::Io); return false; }
    }
    for (unsigned consumed = 0; consumed <= 10; ++consumed) {
        std::uint8_t count;
        if (!bus_.read(Count, count)) { fail(KeypadFault::Io); return false; }
        count &= 0x0F;
        if (count > 10) { fail(KeypadFault::InvalidCount); return false; }
        if (count == 0) {
            // TI overflow erratum requires both overflow mode and its IRQ bit.
            if (!bus_.write(Status, 0x1F) || !bus_.write(Config, 0x29)) {
                fail(KeypadFault::Io); return false;
            }
            ready_ = true;
            return true;
        }
        if (consumed == 10) { fail(KeypadFault::NotDrained); return false; }
        std::uint8_t discarded;
        if (!bus_.read(Event, discarded)) { fail(KeypadFault::Io); return false; }
    }
    return false;
}

KeypadSample Keypad::poll(bool interruptPending) {
    if (!ready_) return {KeypadKind::NotReady};
    if (!interruptPending && !draining_) return {KeypadKind::Empty};
    std::uint8_t status, count;
    if (!bus_.read(Status, status)) return fail(KeypadFault::Io);
    if (status & Overflow) return fail(KeypadFault::Overflow);
    if (!bus_.read(Count, count)) return fail(KeypadFault::Io);
    count &= 0x0F;
    if (count > 10) return fail(KeypadFault::InvalidCount);
    draining_ = count > 1;
    if (count == 0) {
        if ((status & 1) && !bus_.write(Status, 1)) return fail(KeypadFault::Io);
        return {KeypadKind::Empty};
    }
    std::uint8_t raw;
    if (!bus_.read(Event, raw) || !bus_.read(Status, status)) return fail(KeypadFault::Io);
    if (status & Overflow) return fail(KeypadFault::Overflow);
    if (!draining_ && !bus_.write(Status, 1)) return fail(KeypadFault::Io);
    const unsigned identity = raw & 0x7F;
    if (identity == 0) return {KeypadKind::Invalid};
    const unsigned row = (identity - 1) / 10, col = (identity - 1) % 10;
    if (row >= 7 || col >= 8) return {KeypadKind::Invalid};
    const std::uint64_t bit = std::uint64_t{1} << (row * 8 + col);
    const bool pressed = (raw & 0x80) != 0;
    if (((held_ & bit) != 0) == pressed) return {KeypadKind::Empty};
    if (pressed) held_ |= bit;
    else held_ &= ~bit;
    // M5Stack ADV physical remapping, independent of layout/modifier policy.
    return {pressed ? KeypadKind::Pressed : KeypadKind::Released,
            static_cast<std::uint8_t>(row * 2 + (col > 3)),
            static_cast<std::uint8_t>(col % 4)};
}

} // namespace csos
