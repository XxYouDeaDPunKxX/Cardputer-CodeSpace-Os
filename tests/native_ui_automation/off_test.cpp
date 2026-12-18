#include "csos/ui_automation_device.hpp"
#include <cstdlib>
int main() {
    const csos::KeypadSample key{csos::KeypadKind::Pressed,1,3};
    const auto result=csos::uiAutomationPoll(key,1);
    if(result.kind!=key.kind || result.column!=1 || result.row!=3 || csos::uiAutomationPending())std::abort();
    csos::uiAutomationObserve({});
}
