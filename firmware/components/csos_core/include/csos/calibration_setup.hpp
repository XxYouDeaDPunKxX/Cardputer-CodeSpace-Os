#pragma once
#include "csos/pen_calibration.hpp"
#include "csos/local_keys.hpp"

namespace csos {
enum class CalibrationOutcome : std::uint8_t { None,Home,OpenDesktop };
enum class CalibrationText : std::uint8_t { Title,Intro,Keyboard,Manual,Calibrate,Continue,Back,OfferHelp,
    Stylus,Check,Progress,Hold,Release,Retry,RunHelp,Invalid,Review,Rms,Maximum,SaveHelp,Repeat,SaveFailed,StorageInvalid,DiscardHelp,
    ReplaceTitle,ReplaceScope,OtherSettings,ReplaceHelp,Count };
const char* calibrationText(CalibrationText);
struct CalibrationView {
    std::uint32_t revision=0;
    bool offer=true,skipSelected=false,connectRequested=false;
    BlobResult storage=BlobResult::Missing;
    PenCalibrationView pen{};
    bool replaceDamaged=false;
    bool restarted=false;
};
// App-task local focus; no session/network/display side effects. Only the
// explicit OpenDesktop outcome may continue the original Connect request.
class CalibrationSetup {
public:
    CalibrationSetup(CalibrationStore& store,CalibrationGeometry geometry) : store_(store),geometry_(geometry),run_(store,geometry) {}
    BlobResult load();
    bool requestConnect();
    bool beginManual();
    bool active() const { return active_; }
    CalibrationView view() const;
    CalibrationOutcome accept(const LocalKey&,const CalibrationView& displayed);
    bool sample(const RawTouch&,std::uint32_t displayedTarget);
    bool map(AffineCalibration&) const;
private:
    void changed() { if(++revision_==0)++revision_; }
    void offer();
    CalibrationStore& store_;
    CalibrationGeometry geometry_;
    PenCalibration run_;
    AffineCalibration map_{};
    BlobResult storage_=BlobResult::Missing;
    std::uint32_t revision_=0;
    bool active_=false,offer_=true,skip_=false,connect_=false,offered_=false,valid_=false;
    bool replace_=false;
    bool restarted_=false;
};
} // namespace csos
