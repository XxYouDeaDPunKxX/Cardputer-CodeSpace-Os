#pragma once
#include <cstddef>
#include <cstdint>
namespace csos {
enum class UiTraceStep : std::uint8_t {InputChanged,Cycle,ReceiveBegin,ReceiveEnd,InputBegin,InputEnd,
    TouchBegin,TouchEnd,HudBegin,HudEnd,StatusBegin,StatusEnd};
// Numeric control/navigation observations only. Never text, secrets or revisions.
struct UiTraceContext {
    std::uint32_t flags=0,focus=0,page=0,item=0;
    bool operator==(const UiTraceContext& other)const{return flags==other.flags && focus==other.focus && page==other.page && item==other.item;}
    bool operator!=(const UiTraceContext& other)const{return !(*this==other);}
};
class UiStallTrace {
public:
    bool report(UiTraceStep,std::uint32_t now,UiTraceContext,bool(*write)(const char*,std::size_t));
private:
    std::uint32_t windowUntil_=0,lastCycle_=0;
    bool tracing_=false,windowOpen_=false;
};
} // namespace csos
