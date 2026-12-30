#include "csos/fps_probe.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %u: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
static std::string written;static bool accept=true;static unsigned calls=0;
static bool write(const char* line,std::size_t size){++calls;if(accept)written.assign(line,size);return accept;}
int main(){
    FpsProbe probe;probe.select(100,30);CHECK(probe.report(FpsEvent::Select,100,write));
    CHECK(written=="[CSOS] fps_probe event=select ms=100 seq=1 cap=30 selected_ms=100 dt_ms=0 frames=0 total=0\n");
    probe.frame();probe.frame();CHECK(!probe.report(FpsEvent::Sample,1099,write) && calls==1);
    CHECK(probe.report(FpsEvent::Sample,1100,write));
    CHECK(written=="[CSOS] fps_probe event=sample ms=1100 seq=1 cap=30 selected_ms=100 dt_ms=1000 frames=2 total=2\n");
    accept=false;probe.frame();CHECK(!probe.report(FpsEvent::Sample,2100,write));
    probe.frame();CHECK(!probe.report(FpsEvent::Sample,2200,nullptr));CHECK(calls==3);accept=true;
    CHECK(probe.report(FpsEvent::Sample,2300,write));
    CHECK(written=="[CSOS] fps_probe event=sample ms=2300 seq=1 cap=30 selected_ms=100 dt_ms=1200 frames=2 total=4\n");
    CHECK(probe.report(FpsEvent::Sample,3300,write));CHECK(written.find("dt_ms=1000 frames=0 total=4\n")!=std::string::npos);
    probe.select(3400,255);CHECK(probe.report(FpsEvent::Select,3400,write));
    CHECK(written=="[CSOS] fps_probe event=select ms=3400 seq=2 cap=255 selected_ms=3400 dt_ms=0 frames=0 total=4\n");
    probe.frame();CHECK(probe.report(FpsEvent::Exit,3500,write));
    CHECK(written=="[CSOS] fps_probe event=exit ms=3500 seq=2 cap=255 selected_ms=3400 dt_ms=100 frames=1 total=5\n");
    const auto before=calls;CHECK(!probe.report(FpsEvent(255),4500,write) && calls==before);
    probe.select(0xffffff00u,0);CHECK(probe.report(FpsEvent::Select,0xffffff00u,write));probe.frame();
    CHECK(!probe.report(FpsEvent::Sample,743,write));CHECK(probe.report(FpsEvent::Sample,744,write));
    CHECK(written=="[CSOS] fps_probe event=sample ms=744 seq=3 cap=0 selected_ms=4294967040 dt_ms=1000 frames=1 total=6\n");
    std::puts("PASS source FPS probe: completed count/cap sequence, literal sample/select/exit, valid zero, rejected output and uint32 wrap");
}
