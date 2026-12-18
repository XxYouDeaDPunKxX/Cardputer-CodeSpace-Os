#pragma once

#include "csos/calibration_store.hpp"

namespace csos {
// Application-task owner only. Reading/writing is explicit; requesting the
// owner does not initialize/erase storage or manufacture an accepted map.
CalibrationStore& calibrationStorage();
}
