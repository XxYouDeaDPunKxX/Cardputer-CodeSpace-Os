#pragma once
#include "csos/keypad.hpp"

namespace csos {
enum class Key : std::uint8_t {
    A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Digit0, Digit1, Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9,
    Grave, Minus, Equal, LeftBracket, RightBracket, Backslash, Semicolon, Quote,
    Comma, Period, Slash, Space, Backspace, Tab, Enter, Control, Alt, Fn, Case, Option,
    Count, None = 255,
};
enum class KeyEdge : std::uint8_t { None, Down, Up, Reset };
struct KeyEvent {
    std::uint8_t source = 0;
    Key key = Key::None;
    KeyEdge edge = KeyEdge::None;
};
struct LocalKey {
    KeyEvent event{};
    char text = 0;
    bool fn = false, uppercase = false, control = false, alt = false;
};
KeyEvent cardputerKey(KeypadSample);
char keycapText(Key,bool uppercase);
// One local input source; remote modifiers/repeats are a separate policy.
class LocalKeys {
public:
    explicit LocalKeys(std::uint8_t source = 0) : source_(source) {}
    LocalKey accept(KeyEvent);
private:
    std::uint64_t held_ = 0;
    std::uint8_t source_;
    bool fn_ = false, uppercase_ = false;
};
} // namespace csos
