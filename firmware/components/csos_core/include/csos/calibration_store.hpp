#pragma once

#include "csos/calibration.hpp"
#include "csos/blob_port.hpp"

namespace csos {

struct CalibrationGeometry { std::uint16_t width, height; std::uint8_t orientation; };
using CalibrationStoreResult = BlobResult;
using CalibrationBlobPort = BlobPort;
enum class CalibrationSavePolicy : std::uint8_t { PreserveInvalid,ReplaceDamaged };

class CalibrationStore {
public:
    explicit CalibrationStore(CalibrationBlobPort& port) : port_(port) {}
    CalibrationStoreResult load(CalibrationGeometry geometry, AffineCalibration& out);
    // The setup owner must independently accept physical checks before calling
    // this method. Persistence cannot infer acceptance from solvable coefficients.
    // ReplaceDamaged requires a separate visible confirmation. It can replace
    // only Corrupt, or verify the exact candidate from an uncertain prior write.
    CalibrationStoreResult saveAccepted(CalibrationGeometry geometry, const AffineCalibration& map,
                                       CalibrationSavePolicy policy=CalibrationSavePolicy::PreserveInvalid);
private:
    CalibrationBlobPort& port_;
};

} // namespace csos
