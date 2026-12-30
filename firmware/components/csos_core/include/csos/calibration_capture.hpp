#pragma once
#include "csos/calibration.hpp"
#include "csos/external_display.hpp"
#include <array>

namespace csos {
enum class CalibrationCaptureEvent : std::uint8_t { None, Acquired, Complete, Retry };

// Source pen-only fixed window. Caller supplies successful observations at the
// source20ms cadence; Busy/failed reads must not become release observations.
class CalibrationCapture {
public:
    void reset();
    CalibrationCaptureEvent sample(const RawTouch&);
    bool accepted() const { return count_==96; }
    CalibrationPoint point() const { return point_; }
private:
    std::array<std::uint16_t,96> xs_{},ys_{};
    unsigned count_=0,warmup_=0,released_=0;
    bool seen_=false,finished_=false;
    CalibrationPoint point_{};
};
} // namespace csos
