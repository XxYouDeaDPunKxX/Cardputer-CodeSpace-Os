#include "csos/ui_stall_trace.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
static unsigned calls;static bool accept=true;static std::string output;
static bool write(const char* line,std::size_t size){++calls;CHECK(size<112);output.assign(line,size);return accept;}
int main(){
    UiStallTrace trace;const UiTraceContext context{17,1,2,3};
    CHECK(context==UiTraceContext({17,1,2,3}) && context!=UiTraceContext({18,1,2,3}));
    CHECK(!trace.report(UiTraceStep::HudBegin,0,context,write) && !calls);
    CHECK(!trace.report(UiTraceStep::Cycle,0xfffffff0u,context,write) && !calls);
    CHECK(trace.report(UiTraceStep::InputChanged,100,context,write));
    CHECK(output=="[CSOS] ui_step=input_changed focus=1 page=2 item=3 ms=100\n");
    CHECK(!trace.report(UiTraceStep::Cycle,499,context,write));
    CHECK(!trace.report(UiTraceStep::InputBegin,499,context,write));
    CHECK(trace.report(UiTraceStep::Cycle,500,context,write));
    CHECK(trace.report(UiTraceStep::HudEnd,501,context,write));
    CHECK(output=="[CSOS] ui_step=hud_end focus=1 page=2 item=3 ms=501\n");
    CHECK(!trace.report(UiTraceStep::Cycle,999,context,write));
    CHECK(!trace.report(UiTraceStep::StatusEnd,999,context,write));
    accept=false;CHECK(!trace.report(UiTraceStep::Cycle,1000,context,write));accept=true;
    CHECK(!trace.report(UiTraceStep::Cycle,1001,context,write));
    CHECK(trace.report(UiTraceStep::InputChanged,5000,context,write));
    CHECK(trace.report(UiTraceStep::Cycle,9999,context,write));
    CHECK(!trace.report(UiTraceStep::Cycle,10000,context,write));
    CHECK(!trace.report(UiTraceStep::TouchBegin,10001,context,write));
    const auto before=calls;CHECK(!trace.report(UiTraceStep(255),10002,context,write) && calls==before);
    CHECK(!trace.report(UiTraceStep::InputChanged,11000,context,nullptr));
    CHECK(trace.report(UiTraceStep::Cycle,11001,context,write)); // Missing sink cannot prevent source gate progression.
    trace={};CHECK(trace.report(UiTraceStep::InputChanged,0xffffff00u,context,write));
    CHECK(trace.report(UiTraceStep::Cycle,0xffffff00u,context,write));
    CHECK(!trace.report(UiTraceStep::Cycle,243,context,write));
    CHECK(trace.report(UiTraceStep::Cycle,244,context,write));
    CHECK(!trace.report(UiTraceStep::Cycle,4744,context,write));
    CHECK(!trace.report(UiTraceStep::ReceiveBegin,4745,context,write));
    std::puts("PASS source UI stall trace: temporary visual window, source cadence/expiry/wrap, rejected output, typed names and numeric-only context");
}
