#include "csos/cpu_window.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
int main() {
    CpuWindow asymmetric;
    CHECK(!asymmetric.sample(0,0,0));
    CHECK(asymmetric.sample(1000,0,1000));
    CHECK(asymmetric.percent()==50 && asymmetric.corePercent(0)==100 && asymmetric.corePercent(1)==0);
    CHECK(asymmetric.sample(2000,1000,1000));
    CHECK(asymmetric.corePercent(0)==0 && asymmetric.corePercent(1)==100);
    CHECK(!asymmetric.sample(1,0,0));
    CHECK(asymmetric.corePercent(0)==-1 && asymmetric.corePercent(1)==-1);
    CpuWindow window;CHECK(window.percent()==-1 && !window.sample(100,50,50));
    CHECK(window.sample(1100,1050,1050) && window.percent()==0);
    CHECK(window.sample(2100,1550,1550) && window.percent()==50);
    CHECK(window.sample(3100,1550,1550) && window.percent()==100);
    CHECK(window.sample(4100,2650,2650) && window.percent()==0); // Source200us tolerance.
    CHECK(!window.sample(5100,3751,3750) && window.percent()==-1);
    CHECK(window.sample(6100,4251,4250) && window.percent()==50);
    CHECK(!window.sample(6100,4251,4250) && window.percent()==-1);
    CHECK(!window.sample(6000,4251,4250) && !window.sample(7000,0,0));
    CHECK(window.sample(8000,1000,1000) && window.percent()==0);
    CpuWindow longUptime;CHECK(!longUptime.sample(0xffffff00ULL,0xffffff00ULL,0xffffff00ULL));
    CHECK(longUptime.sample(0x100000300ULL,0x100000100ULL,0x100000100ULL) && longUptime.percent()==50);
    CpuWindow overflow;CHECK(!overflow.sample(0,0,0));
    CHECK(!overflow.sample(std::numeric_limits<std::uint64_t>::max(),0,0) && overflow.percent()==-1);
    CHECK(!overflow.sample(0,0,0) && overflow.sample(1000,1000,1000) && overflow.percent()==0);
    std::puts("PASS source two-core utilization, valid0/50/100, warmup/reset/tolerance, U64 uptime and overflow refusal");
}
