#include "csos/calibration_capture.hpp"
#include <cstdio>
#include <cstdlib>
#include "../calibration/upper_right_samples.hpp"
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); std::exit(1); } } while(false)
using namespace csos;
using Event=CalibrationCaptureEvent;
static RawTouch point(unsigned x=1000,unsigned y=2000,unsigned pressure=300) {
    return {true,static_cast<std::uint16_t>(x),static_cast<std::uint16_t>(y),static_cast<std::uint16_t>(pressure),true};
}
int main() {
    CalibrationCapture capture;
    CHECK(!capture.accepted() && capture.point().x==0 && capture.point().y==0);
    for(unsigned i=0;i<200;++i)CHECK(capture.sample(point(1000,2000,299))==Event::None);
    for(unsigned i=0;i<3;++i)CHECK(capture.sample({})==Event::None);
    for(unsigned i=0;i<3;++i)CHECK(capture.sample(point(4095,0))==Event::None);
    for(unsigned i=0;i<95;++i)CHECK(capture.sample(point(1000+i,2000-i))==Event::None);
    CHECK(!capture.accepted() && capture.point().x==0 && capture.point().y==0);
    CHECK(capture.sample(point(0,0,299))==Event::None);
    CHECK(capture.sample(point(4096,1))==Event::None);
    CHECK(capture.sample({false,0,0,0,true})==Event::None);
    CHECK(capture.sample(point(1095,1905))==Event::Acquired);
    CHECK(capture.accepted() && capture.point().x==1048 && capture.point().y==1953);
    for(unsigned i=0;i<120;++i)CHECK(capture.sample(point(4000,4000))==Event::None);
    CHECK(capture.point().x==1048 && capture.point().y==1953);
    CHECK(capture.sample({})==Event::None && capture.sample({})==Event::None);
    CHECK(capture.sample({false,0,0,0,true})==Event::None);
    CHECK(capture.sample({})==Event::None && capture.sample({})==Event::None);
    CHECK(capture.sample({})==Event::Complete);
    for(unsigned i=0;i<120;++i) {
        CHECK(capture.sample({})==Event::None);
        CHECK(capture.sample(point())==Event::None);
    }
    CHECK(capture.accepted() && capture.point().x==1048 && capture.point().y==1953);
    capture.reset();
    CHECK(!capture.accepted() && capture.point().x==0 && capture.point().y==0);
    CHECK(capture.sample(point())==Event::None);
    CHECK(capture.sample({})==Event::None && capture.sample({})==Event::None);
    CHECK(capture.sample(point(0,0,299))==Event::None);
    CHECK(capture.sample({})==Event::None && capture.sample({})==Event::None);
    CHECK(capture.sample({})==Event::Retry);
    CHECK(!capture.accepted() && capture.point().x==0 && capture.point().y==0);
    CHECK(capture.sample({})==Event::None);
    // A retry must discard its warmup/count; the next point still needs3+96.
    for(unsigned i=0;i<98;++i)CHECK(capture.sample(point(1234,2345))==Event::None);
    CHECK(capture.sample(point(1234,2345))==Event::Acquired);
    CHECK(capture.point().x==1234 && capture.point().y==2345);
    capture.reset();
    for(unsigned i=0;i<99;++i)CHECK(capture.sample(point(0,4095))==(i==98?Event::Acquired:Event::None));
    CHECK(capture.point().x==0 && capture.point().y==4095);
    // Recorded corner data includes valid pressures below400 and broad raw
    // dispersion: neither may reintroduce the old-map stability gate.
    for(unsigned phase=0;phase<2;++phase) {
        capture.reset();
        const auto* samples=phase?UpperRightCheck:UpperRightFit;
        for(unsigned i=0;i<99;++i)
            CHECK(capture.sample(point(samples[i][0],samples[i][1],samples[i][2]))==(i==98?Event::Acquired:Event::None));
        CHECK(capture.point().x==(phase?380:479) && capture.point().y==(phase?3830:3743));
        CHECK(capture.sample({})==Event::None && capture.sample({})==Event::None);
        CHECK(capture.sample({})==Event::Complete);
    }
    std::puts("PASS source pen warmup/fixed96/upper median/weak-pressure contact/release/retry/reset/bounds");
}
