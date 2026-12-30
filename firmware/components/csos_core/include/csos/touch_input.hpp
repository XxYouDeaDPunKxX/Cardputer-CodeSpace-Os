#pragma once
#include <cstdint>
namespace csos {
struct RawTouch;
struct AffineCalibration;
struct FilteredTouch {
    bool down=false; int x=0,y=0; bool pending=false;
    std::uint32_t observedAt=0;bool timed=false;
};
// Executing source filter: calibrated panel integers, never clipped ADC noise.
class TouchFilter {
public:
    static constexpr int Pressure=300;
    FilteredTouch sample(const RawTouch&,const AffineCalibration&);
    FilteredTouch sample(const RawTouch&,const AffineCalibration&,std::uint32_t observedAt);
    FilteredTouch sample(bool contact,int pressure,int x,int y);
    FilteredTouch sample(bool contact,int pressure,int x,int y,std::uint32_t observedAt);
    void reset();
private:
    FilteredTouch missing(std::uint32_t,bool);
    FilteredTouch observe(bool,int,int,int,std::uint32_t,bool);
    FilteredTouch calibrated(const RawTouch&,const AffineCalibration&,std::uint32_t,bool);
    int xs_[3]{},ys_[3]{};
    std::uint8_t count_=0,next_=0,missing_=0;
    FilteredTouch point_{};
    std::uint32_t contactAt_=0,releaseAt_=0;
};
struct TouchClick {
    bool valid=false;
    std::uint16_t x=0,y=0;
    std::uint32_t frame=0;
    std::uint8_t button=0;
};
// Source local-panel tap: initial point on release, owned by a semantic page/
// generation, independent of periodic presentation sequence or elapsed hold.
class TouchTap {
public:
    bool sample(const FilteredTouch&,std::uint64_t context,std::uint32_t generation,int& x,int& y);
    void cancel();
private:
    bool held_=false,moved_=false,blocked_=false;
    int x_=0,y_=0;
    std::uint64_t context_=0;
    std::uint32_t generation_=0;
};
class TouchGesture {
public:
    void cancel();
    TouchClick sample(bool down,int x,int y,std::uint32_t now,std::uint32_t frame);
private:
    TouchClick click(std::uint8_t button) const;
    bool pressed_=false,canceled_=false,fired_=false,blocked_=false;
    int x_=0,y_=0;
    std::uint32_t started_=0,frame_=0;
};
} // namespace csos
