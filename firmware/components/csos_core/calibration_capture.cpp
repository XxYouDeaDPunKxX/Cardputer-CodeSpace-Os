#include "csos/calibration_capture.hpp"
#include "csos/touch_input.hpp"
#include <algorithm>

namespace csos {
void CalibrationCapture::reset() { *this=CalibrationCapture{}; }

CalibrationCaptureEvent CalibrationCapture::sample(const RawTouch& observation) {
    using Event=CalibrationCaptureEvent;
    if(finished_)return Event::None;
    if(!observation.contact) {
        if(!seen_)return Event::None;
        ++released_;
        if(released_<3)return Event::None;
        if(!accepted()) { reset();return Event::Retry; }
        finished_=true;return Event::Complete;
    }
    released_=0;
    if(!observation.pressed || observation.pressure<TouchFilter::Pressure ||
       observation.x>4095 || observation.y>4095)return Event::None;
    seen_=true;
    if(accepted())return Event::None;
    if(warmup_<3) { ++warmup_;return Event::None; }
    xs_[count_]=observation.x;ys_[count_]=observation.y;
    if(++count_<96)return Event::None;
    // The acquired window is frozen: sort it in-place, without a second copy.
    std::sort(xs_.begin(),xs_.end());std::sort(ys_.begin(),ys_.end());
    point_={double(xs_[48]),double(ys_[48])};
    return Event::Acquired;
}
} // namespace csos
