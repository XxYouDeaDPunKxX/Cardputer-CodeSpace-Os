#include "csos/device_recovery.hpp"
#include <cstdio>
#include <cstring>

namespace csos {
namespace {
bool same(const DeviceSettings& a,const DeviceSettings& b) {
    return a.hudBrightness==b.hudBrightness && a.tftBrightness==b.tftBrightness && a.quality==b.quality && a.fpsCap==b.fpsCap
        && a.volume==b.volume && a.micDb==b.micDb && a.outputDb==b.outputDb;
}
const char* title(BlobResult result) {
    switch(result) {
    case BlobResult::Corrupt:return "Device settings damaged";
    case BlobResult::Incompatible:case BlobResult::InvalidInput:case BlobResult::Missing:return "Device data protected";
    case BlobResult::WriteFailed:return "Device write failed";
    case BlobResult::CommitFailed:return "Device commit failed";
    case BlobResult::VerifyFailed:return "Device readback failed";
    case BlobResult::NoMemory:return "Not enough memory";
    default:return "Device storage failed";
    }
}
}
BlobResult DeviceRecovery::save() {
    if(active_)return result_;
    result_=store_.save(applied_);
    if(result_==BlobResult::Corrupt) {candidate_=applied_;active_=true;changed();}
    return result_;
}
void DeviceRecovery::cancel() {active_=false;candidate_={};}
void DeviceRecovery::accept(const LocalKey& key,const DeviceRecoveryView& shown) {
    if(!active_)return;
    if(key.event.edge==KeyEdge::Reset || (key.event.edge==KeyEdge::Down && (key.event.key==Key::Option || key.event.key==Key::Grave))) {
        cancel();return;
    }
    if(key.event.edge!=KeyEdge::Down || key.event.key!=Key::Enter || shown.revision!=revision_ || !same(shown.candidate,candidate_))return;
    if(!applied_.valid() || !same(applied_,candidate_)) {result_=BlobResult::InvalidInput;cancel();return;}
    result_=store_.save(candidate_,SettingsSavePolicy::ReplaceDamaged);
    if(result_==BlobResult::Ok)cancel();else changed();
}
DeviceRecoveryView DeviceRecovery::view(bool inSession) const {
    DeviceRecoveryView out;
    if(!active_)return out;
    out.revision=revision_;out.inSession=inSession;out.candidate=candidate_;out.result=result_;
    std::strcpy(out.title,title(result_));
    std::snprintf(out.lines[0],sizeof out.lines[0],"Light: HUD %u%% TFT %u%%",unsigned(candidate_.hudBrightness)*10,unsigned(candidate_.tftBrightness)*10);
    std::snprintf(out.lines[1],sizeof out.lines[1],"Quality %s / FPS %s",deviceQualityName(candidate_.quality),deviceFpsName(candidate_.fpsCap));
    std::strcpy(out.lines[2],"Wi-Fi and access kept.");
    return out;
}
} // namespace csos
