#pragma once
#include "csos/keypad.hpp"
#include <cstddef>

namespace csos {
struct UiAutomationRequest {
    bool valid=false;
    std::uint32_t sequence=0,operation=0,key=0;
};
// Diagnostic-only ASCII T1 <sequence> <query0/down1/up2> <matrix-index> LF.
// Fixed storage and one completed request at a time; no text/credential values.
class UiAutomationParser {
public:
    bool feed(char,UiAutomationRequest&);
private:
    char line_[48]{};
    unsigned used_=0;
    bool overflow_=false;
};
class UiAutomationInput {
public:
    bool apply(const UiAutomationRequest&,KeypadSample&);
    void reset() {held_=0;}
    bool held() const {return held_!=0;}
private:
    std::uint64_t held_=0;
};
}
