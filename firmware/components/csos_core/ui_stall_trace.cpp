#include "csos/ui_stall_trace.hpp"
#include <cstdio>
namespace csos {
bool UiStallTrace::report(UiTraceStep step,std::uint32_t now,UiTraceContext context,bool(*write)(const char*,std::size_t)) {
    static constexpr const char* names[]{"input_changed","cycle","rx_begin","rx_end","input_begin","input_end",
        "touch_begin","touch_end","hud_begin","hud_end","status_begin","status_end"};
    if(step>UiTraceStep::StatusEnd)return false;
    if(step==UiTraceStep::InputChanged){windowUntil_=now+5000u;tracing_=windowOpen_=true;}
    if(step==UiTraceStep::Cycle) {
        if(!windowOpen_ || static_cast<std::int32_t>(now-windowUntil_)>=0){tracing_=windowOpen_=false;return false;}
        if(now-lastCycle_<500u){tracing_=false;return false;}
        tracing_=true;lastCycle_=now;
    }
    if(!tracing_ || !write)return false;
    char line[112];
    const auto size=std::snprintf(line,sizeof line,"[CSOS] ui_step=%s focus=%lu page=%lu item=%lu ms=%lu\n",
        names[unsigned(step)],static_cast<unsigned long>(context.focus),static_cast<unsigned long>(context.page),
        static_cast<unsigned long>(context.item),static_cast<unsigned long>(now));
    return size>0 && std::size_t(size)<sizeof line && write(line,std::size_t(size));
}
} // namespace csos
