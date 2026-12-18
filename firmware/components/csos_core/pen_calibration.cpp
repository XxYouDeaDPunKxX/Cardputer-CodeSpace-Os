#include "csos/pen_calibration.hpp"

namespace csos {
namespace {
constexpr CalibrationPoint Fitting[]={{16,16},{160,16},{303,16},{16,120},{160,120},{303,120},{16,223},{160,223},{303,223}};
constexpr CalibrationPoint Checking[]={{8,8},{160,8},{311,8},{311,120},{311,231},{160,231},{8,231},{8,120}};
}
std::uint32_t PenCalibration::next() { if(++sequence_==0)++sequence_;return sequence_; }
void PenCalibration::target() {
    view_.target=next();view_.acquired=view_.retry=false;capture_.reset();
    const bool fitting=view_.stage==PenCalibrationStage::Fitting;
    view_.total=fitting?9:8;
    view_.crosshair=(fitting?Fitting:Checking)[view_.position];
}
void PenCalibration::close(PenCalibrationStage stage) {
    view_.stage=stage;view_.target=0;view_.crosshair={};view_.total=0;
    view_.acquired=view_.retry=false;capture_.reset();
}
void PenCalibration::begin() {
    view_={};view_.run=next();training_={};checks_={};candidate_={};
    if(geometry_.width!=320 || geometry_.height!=240 || geometry_.orientation>=4) {
        close(PenCalibrationStage::FitFailed);return;
    }
    view_.stage=PenCalibrationStage::Fitting;target();
}
bool PenCalibration::sample(const RawTouch& raw,std::uint32_t displayedTarget) {
    if(!view_.target || displayedTarget!=view_.target ||
       (view_.stage!=PenCalibrationStage::Fitting && view_.stage!=PenCalibrationStage::Checking))return false;
    switch(capture_.sample(raw)) {
    case CalibrationCaptureEvent::Acquired:view_.acquired=true;view_.retry=false;return true;
    case CalibrationCaptureEvent::Retry:view_.acquired=false;view_.retry=true;return true;
    case CalibrationCaptureEvent::Complete:finishPoint();return true;
    default:return false;
    }
}
void PenCalibration::finishPoint() {
    const CalibrationSample point{capture_.point(),view_.crosshair};
    if(view_.stage==PenCalibrationStage::Fitting) {
        training_[view_.position]=point;
        if(++view_.position<9) { target();return; }
        const auto fit=fitCalibration(training_.data(),training_.size());
        if(fit.status!=CalibrationStatus::Ok) { close(PenCalibrationStage::FitFailed);return; }
        candidate_=fit.candidate;view_.stage=PenCalibrationStage::Checking;view_.position=0;target();return;
    }
    checks_[view_.position]=point;
    ++view_.position;
    if(evaluateCalibration(candidate_,checks_.data(),view_.position,view_.errors)!=CalibrationStatus::Ok) {
        close(PenCalibrationStage::FitFailed);return;
    }
    if(view_.position==8)close(PenCalibrationStage::Review);
    else target();
}
BlobResult PenCalibration::save(std::uint32_t reviewedRun,CalibrationSavePolicy policy) {
    if(!reviewedRun || reviewedRun!=view_.run)return BlobResult::InvalidInput;
    if(view_.stage==PenCalibrationStage::Saved)return BlobResult::Ok;
    if(view_.stage!=PenCalibrationStage::Review || view_.errors.count!=8)return BlobResult::InvalidInput;
    view_.saveResult=store_.saveAccepted(geometry_,candidate_,policy);
    if(view_.saveResult==BlobResult::Ok)close(PenCalibrationStage::Saved);
    return view_.saveResult;
}
bool PenCalibration::discard(std::uint32_t shownRun) {
    if(!shownRun || shownRun!=view_.run || view_.stage==PenCalibrationStage::Idle ||
       view_.stage==PenCalibrationStage::Saved || view_.stage==PenCalibrationStage::Discarded)return false;
    candidate_={};close(PenCalibrationStage::Discarded);return true;
}
bool PenCalibration::acceptedMap(AffineCalibration& out) const {
    out={};if(view_.stage!=PenCalibrationStage::Saved)return false;
    out=candidate_;return true;
}
} // namespace csos
