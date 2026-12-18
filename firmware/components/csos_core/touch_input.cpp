#include "csos/touch_input.hpp"
#include "csos/calibration.hpp"
#include "csos/external_display.hpp"
#include <algorithm>
#include <cstdlib>
#include <limits>
namespace csos {
namespace {
int median(int a,int b,int c) {
    if(a>b) std::swap(a,b);
    if(b>c) std::swap(b,c);
    return std::max(a,b);
}
}
void TouchFilter::reset() { count_=next_=missing_=0; point_={};contactAt_=releaseAt_=0; }
FilteredTouch TouchFilter::sample(const RawTouch& raw,const AffineCalibration& map) {
    return calibrated(raw,map,0,false);
}
FilteredTouch TouchFilter::sample(const RawTouch& raw,const AffineCalibration& map,std::uint32_t at) {
    return calibrated(raw,map,at,true);
}
FilteredTouch TouchFilter::calibrated(const RawTouch& raw,const AffineCalibration& map,std::uint32_t at,bool timed) {
    CalibrationPoint pixel;
    if(!raw.pressed || !raw.contact || raw.pressure<Pressure ||
       !projectCalibration(map,{double(raw.x),double(raw.y)},pixel) ||
       pixel.x<std::numeric_limits<int>::min() || pixel.x>std::numeric_limits<int>::max() ||
       pixel.y<std::numeric_limits<int>::min() || pixel.y>std::numeric_limits<int>::max())return missing(at,timed);
    return observe(true,raw.pressure,int(pixel.x),int(pixel.y),at,timed);
}
FilteredTouch TouchFilter::missing(std::uint32_t at,bool timed) {
    if(!point_.down) { count_=next_=0; return point_; }
    if(!missing_)releaseAt_=at;
    if(missing_<3)++missing_;
    // At the normal20ms cadence this is the same40ms first-to-third span.
    // Confirm against elapsed acquisition time, never extend the gesture to
    // the later observation that confirms release.
    if(timed ? at-releaseAt_>=40 : missing_>=3) {
        const auto released=releaseAt_;reset();
        return {false,0,0,false,released,timed};
    }
    if(timed)return {true,point_.x,point_.y,true,at,true};
    return point_;
}
FilteredTouch TouchFilter::sample(bool contact,int pressure,int x,int y) {
    return observe(contact,pressure,x,y,0,false);
}
FilteredTouch TouchFilter::sample(bool contact,int pressure,int x,int y,std::uint32_t at) {
    return observe(contact,pressure,x,y,at,true);
}
FilteredTouch TouchFilter::observe(bool contact,int pressure,int x,int y,std::uint32_t at,bool timed) {
    if(!contact || pressure<Pressure)return missing(at,timed);
    if(!count_)contactAt_=at;
    xs_[next_]=x; ys_[next_]=y; next_=(next_+1)%3;
    if(count_<3) ++count_;
    if(count_<3) {
        // Native XPT2046 already averages five ADC observations. Two sparse
        // observations can confirm contact after the same40ms debounce only
        // when they agree within the existing8px gesture movement tolerance.
        if(!timed || count_<2 || at-contactAt_<40 ||
            std::abs(std::int64_t(xs_[0])-xs_[1])>8 || std::abs(std::int64_t(ys_[0])-ys_[1])>8)
            return {false,0,0,true,at,timed};
        x=int((std::int64_t(xs_[0])+xs_[1])/2);y=int((std::int64_t(ys_[0])+ys_[1])/2);
    }else {x=median(xs_[0],xs_[1],xs_[2]);y=median(ys_[0],ys_[1],ys_[2]);}
    if(x<0 || x>=320 || y<0 || y>=240)return missing(at,timed);
    if(timed && !point_.down && at-contactAt_<40)return {false,0,0,true,at,true};
    const auto observed=point_.down?at:contactAt_;
    missing_=0;point_={true,x,y,false,observed,timed};return point_;
}
void TouchTap::cancel() { held_=moved_=false;blocked_=true; }
bool TouchTap::sample(const FilteredTouch& point,std::uint64_t context,std::uint32_t generation,int& x,int& y) {
    if(held_ && (context_!=context || generation_!=generation))moved_=true;
    if(point.pending)return false;
    if(blocked_) {if(!point.down)blocked_=false;return false;}
    if(!point.down) {
        if(!held_)return false;
        held_=false;if(moved_)return false;x=x_;y=y_;return true;
    }
    if(point.x<0 || point.x>=320 || point.y<0 || point.y>=240){cancel();return false;}
    if(!held_) {
        held_=true;moved_=false;x_=point.x;y_=point.y;context_=context;generation_=generation;
    }else if(std::abs(point.x-x_)>10 || std::abs(point.y-y_)>10)moved_=true;
    return false;
}
void TouchGesture::cancel() { pressed_=canceled_=fired_=false; blocked_=true; }
TouchClick TouchGesture::click(std::uint8_t button) const {
    return {true,static_cast<std::uint16_t>(x_),static_cast<std::uint16_t>(y_),frame_,button};
}
TouchClick TouchGesture::sample(bool down,int x,int y,std::uint32_t now,std::uint32_t frame) {
    if(blocked_) { if(!down) blocked_=false; return {}; }
    if(!down) {
        TouchClick event;
        if(pressed_ && !canceled_ && !fired_) event=click(now-started_>=600?1:0);
        pressed_=canceled_=fired_=false; return event;
    }
    if(x<0 || x>=320 || y<0 || y>=240) { cancel(); return {}; }
    if(!pressed_) {
        pressed_=true; canceled_=fired_=false;
        x_=x; y_=y; started_=now; frame_=frame; return {};
    }
    if(std::abs(x-x_)>8 || std::abs(y-y_)>8) canceled_=true;
    if(!canceled_ && !fired_ && now-started_>=600) { fired_=true; return click(1); }
    return {};
}
} // namespace csos
