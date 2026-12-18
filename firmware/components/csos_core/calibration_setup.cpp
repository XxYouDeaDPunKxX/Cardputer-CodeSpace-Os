#include "csos/calibration_setup.hpp"

namespace csos {
const char* calibrationText(CalibrationText text) {
    static constexpr const char* words[]={"Touch calibration","Calibrate the stylus","or continue with the keyboard.",
        "Use the stylus on each cross.","Calibrate","Continue without touch","Back to Home",
        "Tab: choose | Enter: select | Opt: back","Calibrating","Checking","%s %u/%u","Hold the stylus on the cross",
        "Release the stylus","Unstable touch; try again","R: restart | Opt: discard","Calibration not valid",
        "Checks complete","RMS %.1f px","MAX %.1f px","Press Enter to save","R: restart | Opt: discard","Save failed; Enter to retry",
        "Stored calibration is invalid","Opt: discard","Replace damaged calibration?",
        "Only the touch map will change.","Networks and access stay saved.","Enter: replace | Opt: back"};
    static_assert(sizeof words/sizeof *words==unsigned(CalibrationText::Count));
    return unsigned(text)<unsigned(CalibrationText::Count)?words[unsigned(text)]:"";
}
BlobResult CalibrationSetup::load() {
    storage_=store_.load(geometry_,map_);valid_=storage_==BlobResult::Ok;return storage_;
}
void CalibrationSetup::offer() {
    active_=offer_=offered_=true;skip_=replace_=false;changed();
}
bool CalibrationSetup::requestConnect() {
    if(active_)return true;
    if(valid_ || offered_)return false;
    connect_=true;offer();return true;
}
bool CalibrationSetup::beginManual() {
    if(active_)return false;
    active_=true;offer_=connect_=skip_=replace_=restarted_=false;run_.begin();changed();return true;
}
CalibrationView CalibrationSetup::view() const {
    return {revision_,offer_,skip_,connect_,storage_,run_.view(),replace_,restarted_};
}
bool CalibrationSetup::map(AffineCalibration& out) const {
    out={};if(!valid_)return false;out=map_;return true;
}
bool CalibrationSetup::sample(const RawTouch& raw,std::uint32_t displayedTarget) {
    if(!active_ || offer_ || !run_.sample(raw,displayedTarget))return false;
    changed();return true;
}
CalibrationOutcome CalibrationSetup::accept(const LocalKey& key,const CalibrationView& shown) {
    using Outcome=CalibrationOutcome;
    if(!active_)return Outcome::None;
    if(key.event.edge==KeyEdge::Reset) {
        run_.discard(run_.view().run);active_=false;changed();return Outcome::Home;
    }
    if(key.event.edge!=KeyEdge::Down || key.control || key.alt)return Outcome::None;
    // Focus movement keeps buffered Tab presses; activating a choice still
    // requires the same completed frame/selection currently being displayed.
    if(offer_ && key.event.key==Key::Tab) { skip_=!skip_;changed();return Outcome::None; }
    // Repeat/cancel operate on the current unsaved draft, like the source lab.
    // They must not be lost while acquired/release feedback is being repainted.
    if(!offer_ && key.event.key==Key::R) { replace_=false;restarted_=true;run_.begin();changed();return Outcome::None; }
    if(key.event.key==Key::Option || key.event.key==Key::Grave) {
        if(replace_) {replace_=false;changed();return Outcome::None;}
        if(offer_) { active_=false;changed();return Outcome::Home; }
        if(run_.discard(run_.view().run))offer();
        return Outcome::None;
    }
    if(shown.revision!=revision_ || shown.offer!=offer_)return Outcome::None;
    if(offer_) {
        if(key.event.key!=Key::Enter)return Outcome::None;
        if(skip_) {
            active_=false;changed();return connect_?Outcome::OpenDesktop:Outcome::Home;
        }
        offer_=restarted_=false;run_.begin();changed();return Outcome::None;
    }
    if(key.event.key==Key::Enter && run_.view().stage==PenCalibrationStage::Review) {
        if(!replace_ && (storage_==BlobResult::Corrupt || run_.view().saveResult==BlobResult::Corrupt)) {
            replace_=true;changed();return Outcome::None;
        }
        const auto result=run_.save(shown.pen.run,replace_?CalibrationSavePolicy::ReplaceDamaged:CalibrationSavePolicy::PreserveInvalid);changed();
        if(result==BlobResult::Corrupt)replace_=true;
        if(result==BlobResult::Ok && run_.acceptedMap(map_)) {
            valid_=true;storage_=BlobResult::Ok;active_=false;return Outcome::Home;
        }
    }
    return Outcome::None;
}
} // namespace csos
