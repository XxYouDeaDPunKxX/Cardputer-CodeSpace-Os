#pragma once
#include "csos/calibration_capture.hpp"
#include "csos/calibration_store.hpp"
#include <array>

namespace csos {
enum class PenCalibrationStage : std::uint8_t { Idle,Fitting,Checking,Review,FitFailed,Saved,Discarded };
struct PenCalibrationView {
    PenCalibrationStage stage=PenCalibrationStage::Idle;
    std::uint32_t run=0,target=0;
    unsigned position=0,total=0;
    CalibrationPoint crosshair{};
    bool acquired=false,retry=false;
    CalibrationErrors errors{};
    BlobResult saveResult=BlobResult::Ok;
};

// App-task run owner. The caller supplies only successful readings associated
// with the fully presented target; capture never establishes physical accuracy.
class PenCalibration {
public:
    PenCalibration(CalibrationStore& store,CalibrationGeometry geometry) : store_(store),geometry_(geometry) {}
    void begin();
    bool sample(const RawTouch&,std::uint32_t displayedTarget);
    BlobResult save(std::uint32_t reviewedRun,CalibrationSavePolicy policy=CalibrationSavePolicy::PreserveInvalid);
    bool discard(std::uint32_t shownRun);
    PenCalibrationView view() const { return view_; }
    bool acceptedMap(AffineCalibration& out) const;
private:
    std::uint32_t next();
    void target();
    void finishPoint();
    void close(PenCalibrationStage);
    CalibrationStore& store_;
    CalibrationGeometry geometry_;
    PenCalibrationView view_{};
    CalibrationCapture capture_;
    std::array<CalibrationSample,9> training_{};
    std::array<CalibrationSample,8> checks_{};
    AffineCalibration candidate_{};
    std::uint32_t sequence_=0;
};
} // namespace csos
