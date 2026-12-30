#pragma once

#include <cstddef>
#include <cstdint>

namespace csos {

struct CalibrationPoint { double x = 0, y = 0; };
struct CalibrationSample { CalibrationPoint raw, target; };
struct AffineCalibration { double a = 0, b = 0, c = 0, d = 0, e = 0, f = 0; };
enum class CalibrationStatus : std::uint8_t { Ok, InvalidInput, Degenerate };
struct CalibrationErrors { std::size_t count = 0; double rms = 0, maximum = 0; };
struct CalibrationFit {
    CalibrationStatus status = CalibrationStatus::InvalidInput;
    AffineCalibration candidate;
    CalibrationErrors training;
};

// Published affine least-squares model; a successful fit is a mathematical
// candidate, not a physically accepted calibration. No allocation or storage.
CalibrationFit fitCalibration(const CalibrationSample* samples, std::size_t count);
bool projectCalibration(const AffineCalibration& map, CalibrationPoint raw, CalibrationPoint& out);
// Supply independent check samples here; the fit's training residual is not
// evidence that an unsampled location is accurate. No hidden pixel threshold.
CalibrationStatus evaluateCalibration(const AffineCalibration& map, const CalibrationSample* samples,
                                      std::size_t count, CalibrationErrors& out);

} // namespace csos
