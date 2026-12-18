#include "csos/keypad.hpp"

#include <array>
#include <cstdlib>
#include <deque>
#include <iostream>

#define CHECK(expression) do { if (!(expression)) { \
    std::cerr << "FAIL line " << __LINE__ << ": " << #expression << '\n'; \
    std::exit(1); } } while (false)

using namespace csos;

// Register/FIFO behavior modeled from TI's controller specification. This
// adapter is also the fault-injection point, not a copy of the driver.
struct Controller : KeypadBus {
    std::array<std::uint8_t, 256> registers{};
    std::deque<std::uint8_t> fifo;
    int failRead = -1, failWrite = -1, failOperation = -1, operations = 0;
    bool overflowDuringRead = false, refillDuringRead = false;

    bool available() { return operations++ != failOperation; }
    bool read(std::uint8_t reg, std::uint8_t& value) override {
        if (!available() || reg == failRead) return false;
        if (reg == 3) value = static_cast<std::uint8_t>(fifo.size());
        else if (reg == 4) {
            value = fifo.empty() ? 0 : fifo.front();
            if (!fifo.empty()) fifo.pop_front();
            if (refillDuringRead) fifo.push_back(0x81);
            if (overflowDuringRead) registers[2] |= 8;
        } else value = registers[reg];
        return true;
    }
    bool write(std::uint8_t reg, std::uint8_t value) override {
        if (!available() || reg == failWrite) return false;
        if (reg == 2) registers[2] &= ~value;
        else registers[reg] = value;
        return true;
    }
    void inject(std::uint8_t raw) {
        if (fifo.size() == 10) {
            if ((registers[1] & 0x28) == 0x28) registers[2] |= 8;
            fifo.pop_front();
        }
        fifo.push_back(raw);
        registers[2] |= 1;
    }
};

static void all_matrix_positions_preserve_press_and_release() {
    Controller controller;
    Keypad keypad(controller);
    CHECK(keypad.initialize());
    for (unsigned row = 0; row < 7; ++row) {
        for (unsigned col = 0; col < 8; ++col) {
            const auto raw = static_cast<std::uint8_t>(row * 10 + col + 1);
            controller.inject(raw | 0x80);
            const auto press = keypad.poll();
            CHECK(press.kind == KeypadKind::Pressed);
            CHECK(press.column == row * 2 + (col > 3));
            CHECK(press.row == col % 4);
            controller.inject(raw);
            const auto release = keypad.poll();
            CHECK(release.kind == KeypadKind::Released);
            CHECK(release.column == press.column && release.row == press.row);
        }
    }
    CHECK(keypad.poll().kind == KeypadKind::Empty);
}

static void queued_transitions_and_duplicates_do_not_lose_a_release() {
    Controller controller;
    Keypad keypad(controller);
    CHECK(keypad.initialize());
    for (auto raw : {0x81, 0x82, 0x81, 0x01, 0x01, 0x02}) controller.inject(raw);
    CHECK(keypad.poll().kind == KeypadKind::Pressed);
    CHECK(keypad.poll().kind == KeypadKind::Pressed);
    CHECK(keypad.poll().kind == KeypadKind::Empty);
    CHECK(keypad.poll().kind == KeypadKind::Released);
    CHECK(keypad.poll().kind == KeypadKind::Empty);
    CHECK(keypad.poll().kind == KeypadKind::Released);
}

static void invalid_and_empty_records_cannot_modify_held_keys() {
    Controller controller;
    Keypad keypad(controller);
    CHECK(keypad.initialize());
    controller.inject(0x81);
    CHECK(keypad.poll().kind == KeypadKind::Pressed);
    for (auto raw : {0, 0x80, 9, 10, 69, 70, 71, 91, 0xFF}) {
        controller.inject(raw);
        CHECK(keypad.poll().kind == KeypadKind::Invalid);
    }
    controller.inject(1);
    CHECK(keypad.poll().kind == KeypadKind::Released);
    CHECK(keypad.ready());
}

static void every_initialization_io_failure_prevents_readiness() {
    Controller baseline;
    Keypad known(baseline);
    CHECK(known.initialize());
    const int steps = baseline.operations;
    for (int fail = 0; fail < steps; ++fail) {
        Controller controller;
        controller.failOperation = fail;
        Keypad keypad(controller);
        CHECK(!keypad.initialize());
        CHECK(!keypad.ready());
        CHECK(keypad.fault() == KeypadFault::Io);
        CHECK(keypad.poll().kind == KeypadKind::NotReady);
    }
}

static void overflow_resets_the_source_and_recovery_discards_stale_records() {
    Controller controller;
    Keypad keypad(controller);
    CHECK(keypad.initialize());
    controller.inject(0x81);
    CHECK(keypad.poll().kind == KeypadKind::Pressed);
    for (int i = 0; i < 11; ++i) controller.inject(0x82);
    CHECK(keypad.poll().kind == KeypadKind::Reset);
    CHECK(keypad.fault() == KeypadFault::Overflow);
    CHECK(!keypad.ready());
    CHECK(keypad.poll().kind == KeypadKind::NotReady);
    CHECK(keypad.initialize());
    CHECK(controller.fifo.empty());
    controller.inject(0x81);
    CHECK(keypad.poll().kind == KeypadKind::Pressed);
    CHECK(keypad.fault() == KeypadFault::None);
}

static void overflow_during_consumption_does_not_emit_an_untrusted_key() {
    Controller controller;
    Keypad keypad(controller);
    CHECK(keypad.initialize());
    controller.inject(0x81);
    controller.overflowDuringRead = true;
    CHECK(keypad.poll().kind == KeypadKind::Reset);
    CHECK(keypad.fault() == KeypadFault::Overflow);
}

static void polling_failures_reset_held_state_and_block_progress() {
    for (int readReg : {2, 3, 4}) {
        Controller controller;
        Keypad keypad(controller);
        CHECK(keypad.initialize());
        controller.inject(0x81);
        CHECK(keypad.poll().kind == KeypadKind::Pressed);
        controller.inject(1);
        controller.failRead = readReg;
        CHECK(keypad.poll().kind == KeypadKind::Reset);
        CHECK(keypad.fault() == KeypadFault::Io);
        CHECK(!keypad.ready());
        controller.failRead = -1;
        CHECK(keypad.initialize());
        controller.inject(0x81);
        CHECK(keypad.poll().kind == KeypadKind::Pressed);
    }
    Controller controller;
    Keypad keypad(controller);
    CHECK(keypad.initialize());
    controller.inject(0x81);
    controller.failWrite = 2;
    CHECK(keypad.poll().kind == KeypadKind::Reset);
    CHECK(keypad.fault() == KeypadFault::Io);
}

static void impossible_fifo_count_is_a_visible_source_failure() {
    Controller controller;
    Keypad keypad(controller);
    CHECK(keypad.initialize());
    for (int i = 0; i < 11; ++i) controller.fifo.push_back(0x81);
    CHECK(keypad.poll().kind == KeypadKind::Reset);
    CHECK(keypad.fault() == KeypadFault::InvalidCount);
}

static void initialization_cannot_loop_forever_on_a_busy_fifo() {
    Controller controller;
    controller.fifo.push_back(0x81);
    controller.refillDuringRead = true;
    Keypad keypad(controller);
    CHECK(!keypad.initialize());
    CHECK(keypad.fault() == KeypadFault::NotDrained);
    CHECK(!keypad.ready());
    CHECK(controller.operations < 50);
}

static void irq_hint_avoids_idle_io_but_finishes_the_fifo() {
    Controller bus; Keypad keys(bus); CHECK(keys.initialize());
    const auto idle=bus.operations;
    CHECK(keys.poll(false).kind==KeypadKind::Empty); CHECK(bus.operations==idle);
    bus.inject(0x81);bus.inject(0x01);
    CHECK(keys.poll(true).kind==KeypadKind::Pressed);
    CHECK(keys.poll(false).kind==KeypadKind::Released);
    const auto drained=bus.operations;
    CHECK(keys.poll(false).kind==KeypadKind::Empty);CHECK(bus.operations==drained);
    bus.registers[2]|=8;
    CHECK(keys.poll(true).kind==KeypadKind::Reset);CHECK(keys.fault()==KeypadFault::Overflow);
}

int main() {
    irq_hint_avoids_idle_io_but_finishes_the_fifo();
    all_matrix_positions_preserve_press_and_release();
    queued_transitions_and_duplicates_do_not_lose_a_release();
    invalid_and_empty_records_cannot_modify_held_keys();
    every_initialization_io_failure_prevents_readiness();
    overflow_resets_the_source_and_recovery_discards_stale_records();
    overflow_during_consumption_does_not_emit_an_untrusted_key();
    polling_failures_reset_held_state_and_block_progress();
    impossible_fifo_count_is_a_visible_source_failure();
    initialization_cannot_loop_forever_on_a_busy_fifo();
    std::cout << "Keypad: 9 scenarios passed (all 56 positions checked).\n";
}
