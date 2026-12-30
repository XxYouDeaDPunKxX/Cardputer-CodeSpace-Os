#include "csos/touch_input.hpp"
#include "csos/calibration.hpp"
#include "csos/external_display.hpp"
#include <cstdio>
#include <cstdlib>
#include <climits>
#include <initializer_list>
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); std::exit(1); } } while(false)
using namespace csos;
struct GestureResult {unsigned count=0;int button=-1;};
static GestureResult observedContact(unsigned duration,std::initializer_list<unsigned> times,unsigned start=0) {
    TouchFilter filter;TouchGesture gesture;GestureResult result;
    for(auto at:times) {
        const auto point=filter.sample(at-start<duration,500,100,100,at);
        if(point.pending)continue;
        const auto click=gesture.sample(point.down,point.x,point.y,point.observedAt,42);
        if(click.valid){++result.count;result.button=click.button;}
    }
    return result;
}
int main() {
    {
        // RT-01: release confirmation must not extend an observed500ms touch
        // into a right click; two consistent observations80ms apart are not
        // rejected merely because the display delayed a third acquisition.
        auto shortRegular=observedContact(500,{0,20,40,100,200,300,400,480,500,520,540,600,680});
        auto shortIrregular=observedContact(500,{0,20,40,100,200,300,400,480,520,600,680,760,840});
        CHECK(shortRegular.count==1 && shortRegular.button==0);
        CHECK(shortIrregular.count==1 && shortIrregular.button==0);
        auto tap=observedContact(150,{0,80,160,240,320,400});
        CHECK(tap.count==1 && tap.button==0);
        auto hold=observedContact(800,{0,20,40,100,200,400,600,800,820,840});
        CHECK(hold.count==1 && hold.button==1);
        TouchFilter filter;
        CHECK(filter.sample(true,500,100,100,0).pending);
        CHECK(!filter.sample(false,0,0,0,20).down); // Isolated pressure noise.
        CHECK(filter.sample(true,500,20,20,100).pending);
        CHECK(filter.sample(true,500,200,200,180).pending); // Sparse disagreeing pair.
        CHECK(!filter.sample(false,0,0,0,200).down);
        const auto wrap=observedContact(150,{0xffffffc0u,0xffffffe0u,0u,0x40u,0x60u,0x80u,0xa0u},0xffffffc0u);
        CHECK(wrap.count==1 && wrap.button==0);
    }
    {
        TouchTap tap;int x=999,y=999;
        CHECK(!tap.sample({false,0,0,true},1,1,x,y));
        CHECK(!tap.sample({true,20,30,false},1,1,x,y));
        CHECK(!tap.sample({true,30,40,false},1,1,x,y));
        CHECK(tap.sample({},1,1,x,y) && x==20 && y==30);
        CHECK(!tap.sample({true,20,30,false},1,1,x,y));
        CHECK(!tap.sample({true,31,30,false},1,1,x,y));
        CHECK(!tap.sample({},1,1,x,y));
        CHECK(!tap.sample({true,20,30,false},1,1,x,y));
        CHECK(!tap.sample({false,0,0,true},2,1,x,y));
        CHECK(!tap.sample({},1,1,x,y)); // A changed owner during pending still cancels.
        CHECK(!tap.sample({true,20,30,false},1,1,x,y));
        CHECK(!tap.sample({},1,2,x,y));
        CHECK(!tap.sample({true,20,30,false},1,2,x,y));tap.cancel();
        CHECK(!tap.sample({false,0,0,true},1,2,x,y));
        CHECK(!tap.sample({true,20,30,false},1,2,x,y) && !tap.sample({},1,2,x,y));
        CHECK(!tap.sample({true,21,31,false},1,2,x,y));
        CHECK(tap.sample({},1,2,x,y) && x==21 && y==31);
    }
    {
        // Fresh native axes deliberately map in the opposite order; no old
        // driver's axis swap or embedded coefficients may enter this path.
        TouchFilter calibrated;const AffineCalibration map{0,.1,-10,.2,0,-20};
        RawTouch raw{true,250,300,300,true};
        CHECK(calibrated.sample(raw,map).pending && calibrated.sample(raw,map).pending);
        auto point=calibrated.sample(raw,map);CHECK(point.down && point.x==20 && point.y==30);
        raw.pressure=299;CHECK(calibrated.sample(raw,map).down);
        raw.pressed=false;CHECK(calibrated.sample(raw,map).down);
        CHECK(!calibrated.sample({},map).down);
        raw={true,250,300,300,true};calibrated.reset();
        const AffineCalibration huge{1e100,0,0,0,1e100,0};
        CHECK(!calibrated.sample(raw,huge).down && !calibrated.sample(raw,{}).down);
        CHECK(calibrated.sample(raw,map).pending && calibrated.sample(raw,map).pending);
        CHECK(calibrated.sample(raw,map).down);
        calibrated.reset();raw.y=90; // x=-1; must not become a clipped edge tap.
        CHECK(calibrated.sample(raw,map).pending && calibrated.sample(raw,map).pending);
        CHECK(!calibrated.sample(raw,map).down);
    }
    TouchFilter f;
    CHECK(!f.sample(true,299,10,20).pending);
    CHECK(f.sample(true,300,10,20).pending);
    CHECK(f.sample(true,300,12,22).pending);
    auto p=f.sample(true,300,11,21); CHECK(p.down && p.x==11 && p.y==21 && !p.pending);
    CHECK(f.sample(false,300,0,0).down);
    CHECK(f.sample(true,299,0,0).down);
    CHECK(!f.sample(false,0,0,0).down);
    CHECK(f.sample(true,300,1,1).pending); f.reset();
    // Outlier rejected after median, with no clipping onto the panel edge.
    CHECK(f.sample(true,300,-100,-100).pending);
    CHECK(f.sample(true,300,0,0).pending);
    p=f.sample(true,300,1,1); CHECK(p.down && p.x==0 && p.y==0);
    f.reset(); f.sample(true,300,INT_MIN,INT_MAX); f.sample(true,300,4,5);
    p=f.sample(true,300,6,7); CHECK(p.down && p.x==4 && p.y==7);
    f.reset(); f.sample(true,300,320,240); f.sample(true,300,321,241);
    CHECK(!f.sample(true,300,322,242).down);
    TouchGesture g;
    CHECK(!g.sample(true,20,30,10,7).valid);
    auto click=g.sample(false,99,99,609,8);
    CHECK(click.valid && click.button==0 && click.x==20 && click.y==30 && click.frame==7);
    g.sample(true,20,30,1000,9);
    CHECK(!g.sample(true,28,38,1599,10).valid);
    click=g.sample(true,28,38,1600,11);
    CHECK(click.valid && click.button==1 && click.frame==9 && click.x==20);
    CHECK(!g.sample(true,20,30,2000,12).valid && !g.sample(false,0,0,2001,12).valid);
    g.sample(true,20,30,2100,13); g.sample(true,29,30,2101,13);
    CHECK(!g.sample(false,0,0,2102,13).valid);
    g.sample(true,20,30,2200,14); g.cancel();
    CHECK(!g.sample(true,20,30,3000,15).valid && !g.sample(false,0,0,3001,15).valid);
    g.sample(true,319,239,0xfffffff0u,16);
    click=g.sample(false,0,0,0x248,17); CHECK(click.valid && click.button==1 && click.frame==16);
    g.sample(true,-1,0,4000,18); CHECK(!g.sample(false,0,0,4001,18).valid);
    std::puts("PASS source median/pressure/release/borders and initial-frame/click/hold/move/cancel/wrap touch");
}
