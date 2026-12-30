#include "csos/calibration_storage.hpp"
#include "nvs_blob.hpp"

namespace csos {
namespace {
NvsBlobPort port("csos2_cal", "accepted");
CalibrationStore store(port);
}
CalibrationStore& calibrationStorage() { return store; }
} // namespace csos
