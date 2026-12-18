#include "csos/local_keys.hpp"

namespace csos {
namespace {
// Keycap mapping adapted from M5Cardputer Keyboard.h, commit e0232804.
// SPDX-FileCopyrightText: 2025 M5Stack Technology CO LTD
// SPDX-License-Identifier: MIT (see THIRD_PARTY_NOTICES.md).
constexpr Key Matrix[4][14]{
    {Key::Grave, Key::Digit1, Key::Digit2, Key::Digit3, Key::Digit4, Key::Digit5, Key::Digit6,
     Key::Digit7, Key::Digit8, Key::Digit9, Key::Digit0, Key::Minus, Key::Equal, Key::Backspace},
    {Key::Tab, Key::Q, Key::W, Key::E, Key::R, Key::T, Key::Y, Key::U, Key::I, Key::O,
     Key::P, Key::LeftBracket, Key::RightBracket, Key::Backslash},
    {Key::Fn, Key::Case, Key::A, Key::S, Key::D, Key::F, Key::G, Key::H, Key::J, Key::K,
     Key::L, Key::Semicolon, Key::Quote, Key::Enter},
    {Key::Control, Key::Option, Key::Alt, Key::Z, Key::X, Key::C, Key::V, Key::B, Key::N, Key::M,
     Key::Comma, Key::Period, Key::Slash, Key::Space},
};
constexpr char Primary[] = "abcdefghijklmnopqrstuvwxyz0123456789`-=[]\\;',./ ";
constexpr char Shifted[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ)!@#$%^&*(~_+{}|:\"<>? ";
static_assert(sizeof Primary == static_cast<unsigned>(Key::Backspace) + 1);
static_assert(sizeof Shifted == sizeof Primary);
static_assert(static_cast<unsigned>(Key::Count) <= 64);
std::uint64_t bit(Key key) { return std::uint64_t{1} << static_cast<unsigned>(key); }
}

KeyEvent cardputerKey(KeypadSample sample) {
    if (sample.kind == KeypadKind::Reset) return {0, Key::None, KeyEdge::Reset};
    if (sample.column >= 14 || sample.row >= 4) return {};
    if (sample.kind != KeypadKind::Pressed && sample.kind != KeypadKind::Released) return {};
    return {0, Matrix[sample.row][sample.column],
            sample.kind == KeypadKind::Pressed ? KeyEdge::Down : KeyEdge::Up};
}

char keycapText(Key key,bool uppercase) {
    return static_cast<unsigned>(key)<sizeof Primary-1 ?
        (uppercase ? Shifted : Primary)[static_cast<unsigned>(key)] : 0;
}
LocalKey LocalKeys::accept(KeyEvent event) {
    KeyEvent accepted{};
    if (event.source == source_) {
        if (event.edge == KeyEdge::Reset) {
            held_ = 0;
            accepted = {source_, Key::None, KeyEdge::Reset};
        } else if (static_cast<unsigned>(event.key) < static_cast<unsigned>(Key::Count)
                   && (event.edge == KeyEdge::Down || event.edge == KeyEdge::Up)) {
            const auto mask = bit(event.key);
            const bool pressed = event.edge == KeyEdge::Down;
            if (pressed != ((held_ & mask) != 0)) {
                if (pressed) held_ |= mask;
                else held_ &= ~mask;
                if (pressed && event.key == Key::Fn) fn_ = !fn_;
                if (pressed && event.key == Key::Case) uppercase_ = !uppercase_;
                accepted = event;
            }
        }
    }
    char text = 0;
    if (accepted.edge == KeyEdge::Down) text=keycapText(accepted.key,uppercase_);
    return {accepted, text, fn_, uppercase_, (held_ & bit(Key::Control)) != 0, (held_ & bit(Key::Alt)) != 0};
}
} // namespace csos
