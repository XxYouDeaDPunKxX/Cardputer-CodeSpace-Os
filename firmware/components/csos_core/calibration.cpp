#include "csos/calibration.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace csos {

namespace {
constexpr double AdcCenter = 2047.5, AdcScale = 2047.5;
// Floating-point rank guard, not a physical calibration acceptance threshold.
constexpr double RankGuard = 64 * std::numeric_limits<double>::epsilon();

bool finite(CalibrationPoint p) { return std::isfinite(p.x) && std::isfinite(p.y); }
bool rawInput(CalibrationPoint p) {
    return finite(p) && p.x >= 0 && p.x <= 4095 && p.y >= 0 && p.y <= 4095;
}

CalibrationStatus modelStatus(const AffineCalibration& m) {
    for (double value : {m.a, m.b, m.c, m.d, m.e, m.f})
        if (!std::isfinite(value)) return CalibrationStatus::InvalidInput;
    const double scale = std::max({std::fabs(m.a), std::fabs(m.b), std::fabs(m.d), std::fabs(m.e)});
    if (scale == 0) return CalibrationStatus::Degenerate;
    const double determinant = (m.a / scale) * (m.e / scale) - (m.b / scale) * (m.d / scale);
    return std::fabs(determinant) > RankGuard ? CalibrationStatus::Ok : CalibrationStatus::Degenerate;
}
}

bool projectCalibration(const AffineCalibration& map, CalibrationPoint raw, CalibrationPoint& out) {
    out = {};
    if (modelStatus(map) != CalibrationStatus::Ok || !rawInput(raw)) return false;
    const CalibrationPoint result{map.a * raw.x + map.b * raw.y + map.c,
                                  map.d * raw.x + map.e * raw.y + map.f};
    if (!finite(result)) return false;
    out = result;
    return true;
}

CalibrationStatus evaluateCalibration(const AffineCalibration& map, const CalibrationSample* samples,
                                      std::size_t count, CalibrationErrors& out) {
    out = {};
    if (!samples || count == 0) return CalibrationStatus::InvalidInput;
    const auto model = modelStatus(map);
    if (model != CalibrationStatus::Ok) return model;
    CalibrationErrors result;
    double norm = 0;
    for (std::size_t i = 0; i < count; ++i) {
        CalibrationPoint projected;
        if (!finite(samples[i].target) || !projectCalibration(map, samples[i].raw, projected))
            return CalibrationStatus::InvalidInput;
        const double error = std::hypot(projected.x - samples[i].target.x, projected.y - samples[i].target.y);
        norm = std::hypot(norm, error);
        if (!std::isfinite(norm)) return CalibrationStatus::InvalidInput;
        result.maximum = std::max(result.maximum, error);
    }
    result.count = count;
    result.rms = norm / std::sqrt(static_cast<double>(count));
    out = result;
    return CalibrationStatus::Ok;
}

CalibrationFit fitCalibration(const CalibrationSample* samples, std::size_t count) {
    if (!samples || count < 3) return {};
    // AN-1021 normal equations: one common 3x3 system, two target axes.
    // Normalize 12-bit input before accumulating; storage and UI are separate.
    double matrix[3][5]{};
    for (std::size_t i = 0; i < count; ++i) {
        if (!rawInput(samples[i].raw) || !finite(samples[i].target)) return {};
        const double row[]{1, (samples[i].raw.x - AdcCenter) / AdcScale,
                              (samples[i].raw.y - AdcCenter) / AdcScale};
        for (unsigned r = 0; r < 3; ++r) {
            for (unsigned c = 0; c < 3; ++c) matrix[r][c] += row[r] * row[c];
            matrix[r][3] += row[r] * samples[i].target.x;
            matrix[r][4] += row[r] * samples[i].target.y;
        }
    }
    double scale = 0;
    for (const auto& row : matrix) {
        for (unsigned c = 0; c < 5; ++c) {
            if (!std::isfinite(row[c])) return {};
            if (c < 3) scale = std::max(scale, std::fabs(row[c]));
        }
    }
    for (unsigned c = 0; c < 3; ++c) {
        unsigned pivot = c;
        for (unsigned r = c + 1; r < 3; ++r)
            if (std::fabs(matrix[r][c]) > std::fabs(matrix[pivot][c])) pivot = r;
        if (std::fabs(matrix[pivot][c]) <= RankGuard * scale)
            return {CalibrationStatus::Degenerate, {}, {}};
        for (unsigned j = 0; j < 5; ++j) std::swap(matrix[c][j], matrix[pivot][j]);
        const double divisor = matrix[c][c];
        for (auto& value : matrix[c]) value /= divisor;
        for (unsigned r = 0; r < 3; ++r) {
            if (r == c) continue;
            const double multiplier = matrix[r][c];
            for (unsigned j = 0; j < 5; ++j) matrix[r][j] -= multiplier * matrix[c][j];
        }
    }
    AffineCalibration map;
    map.a = matrix[1][3] / AdcScale;
    map.b = matrix[2][3] / AdcScale;
    map.c = matrix[0][3] - AdcCenter * (map.a + map.b);
    map.d = matrix[1][4] / AdcScale;
    map.e = matrix[2][4] / AdcScale;
    map.f = matrix[0][4] - AdcCenter * (map.d + map.e);
    const auto status = modelStatus(map);
    if (status != CalibrationStatus::Ok) return {status, {}, {}};
    CalibrationErrors training;
    const auto measured = evaluateCalibration(map, samples, count, training);
    if (measured != CalibrationStatus::Ok) return {measured, {}, {}};
    return {CalibrationStatus::Ok, map, training};
}

} // namespace csos
