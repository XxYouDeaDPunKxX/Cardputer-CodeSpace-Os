#include "csos/control_gesture.hpp"
#include <cstdio>
#include <cstdlib>
#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using csos::ControlGesture;
int main() {
    ControlGesture opt;
    CHECK(opt.update(true,0,false)==ControlGesture::None);
    CHECK(opt.update(true,999,false)==ControlGesture::None);
    CHECK(opt.update(false,999,false)==ControlGesture::Cycle);
    CHECK(opt.update(false,1000,false)==ControlGesture::None);
    CHECK(opt.update(true,2000,false)==ControlGesture::None);
    CHECK(opt.update(true,3000,false)==ControlGesture::Open);
    CHECK(opt.update(true,4000,true)==ControlGesture::None);
    CHECK(opt.update(false,4001,true)==ControlGesture::None);
    CHECK(opt.update(true,5000,true)==ControlGesture::None);
    CHECK(opt.update(false,5001,true)==ControlGesture::Close);
    CHECK(opt.update(true,6000,true)==ControlGesture::None);
    CHECK(opt.update(true,7000,true)==ControlGesture::Open);
    CHECK(opt.update(false,7001,true)==ControlGesture::None);
    CHECK(opt.update(true,8000,false)==ControlGesture::None);
    CHECK(opt.update(false,8001,true)==ControlGesture::Cycle); // local state at press
    CHECK(opt.update(true,0xfffffe00u,false)==ControlGesture::None);
    CHECK(opt.update(true,0x1e7u,false)==ControlGesture::None);
    CHECK(opt.update(true,0x1e8u,false)==ControlGesture::Open);
    opt.reset(); CHECK(opt.update(false,0x1e9u,false)==ControlGesture::None);
    CHECK(opt.update(true,9000,false)==ControlGesture::None);
    opt.reset(); CHECK(opt.update(false,9001,false)==ControlGesture::None);
    std::puts("Opt gesture: 6 source-derived tap/hold/local/wrap/reset scenarios passed.");
}
