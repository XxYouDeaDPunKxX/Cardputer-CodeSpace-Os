#include "csos/desktop_frame.hpp"
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#include "csos/media_telemetry_hooks.hpp"
namespace csos {
bool DesktopFramePresenter::fail(DesktopPresentationFault fault) {
    if(fault_==DesktopPresentationFault::None) fault_=fault;
    return false;
}
bool DesktopFramePresenter::valid() {
    std::array<std::uint8_t,8> header{};
    if(!clock_.now || !clock_.yield || !makeDesktopRecordHeader('H',0,DesktopRecordDirection::FromHost,context_,header))
        return fail(DesktopPresentationFault::Invalid);
    const auto first=reinterpret_cast<std::uintptr_t>(bands_[0].bytes);
    const auto second=reinterpret_cast<std::uintptr_t>(bands_[1].bytes);
    for(const auto& band:bands_) if(!band.bytes || band.capacity<ExternalDisplay::MaxRegionBytes
        || reinterpret_cast<std::uintptr_t>(band.bytes)%4) return fail(DesktopPresentationFault::Invalid);
    const auto distance=first>second?first-second:second-first;
    return distance>=ExternalDisplay::MaxRegionBytes || fail(DesktopPresentationFault::Invalid);
}
bool DesktopFramePresenter::current() {
    if(closed_ || fault_!=DesktopPresentationFault::None) return false;
    return port_.current() || fail(DesktopPresentationFault::Cancelled);
}
bool DesktopFramePresenter::fence(bool checkCurrent) {
#if CONFIG_CSOS_MEDIA_TELEMETRY
    struct Observation {
        bool pending;
        std::uint32_t at;
        ~Observation(){if(pending)mediaDmaWait(mediaNow()-at);}
    } observation{display_.pending(),display_.pending()?mediaNow():0};
#endif
    const auto started=pendingBytes_?submittedAt_:clock_.now(clock_.context);
    for(;;) {
        if(checkCurrent && !current()) return false;
        const auto result=display_.pollCompletion();
        if(result==DisplayResult::Ok) {
            if(pendingBytes_)mediaTransfer(mediaNow()-observedSubmitUs_,true);
            pendingBytes_=nullptr; return true;
        }
        if(result!=DisplayResult::Busy || clock_.now(clock_.context)-started>=2000u)
        {
            if(pendingBytes_)mediaTransfer(mediaNow()-observedSubmitUs_,false);
            return fail(DesktopPresentationFault::Transfer);
        }
        clock_.yield(clock_.context);
    }
}
DesktopBandStorage DesktopFramePresenter::acquire(PixelRegion) {
    if(!current()) return {};
    const auto band=bands_[nextBand_];
    if(band.bytes==pendingBytes_ && !fence(true)) return {};
    nextBand_^=1;
    return band;
}
bool DesktopFramePresenter::submit(PixelRegion region,const std::uint8_t* bytes,std::size_t size) {
    if(!current() || !fence(true)) return false;
    port_.service();
    if(!current())return false;
    observedSubmitUs_=mediaNow();
    if(display_.present(region,bytes,size)!=DisplayResult::Ok) return fail(DesktopPresentationFault::Transfer);
    pendingBytes_=bytes; submittedAt_=clock_.now(clock_.context); return true;
}
bool DesktopFramePresenter::finish() { return fence(true); }
bool DesktopFramePresenter::image(const DesktopRecordHeader& header,const DesktopImageRecord& image,
    const std::uint8_t* bytes,std::size_t size) {
    if(!current() || !valid()) return false;
    std::array<std::uint8_t,12> metadata{};
    const std::uint16_t values[]{image.x,image.y,image.width,image.height};
    for(unsigned i=0;i<4;++i) {
        metadata[2*i]=static_cast<std::uint8_t>(values[i]);
        metadata[2*i+1]=static_cast<std::uint8_t>(values[i]>>8);
    }
    for(unsigned i=0;i<4;++i) metadata[8+i]=static_cast<std::uint8_t>(image.encodedBytes>>(8*i));
    DesktopImageRecord parsed;
    if(header.kind!=(image.packed?'b':image.lossless?'J':'T') || !parseDesktopImageHeader(header,metadata.data(),metadata.size(),context_,parsed))
        return fail(DesktopPresentationFault::Invalid);
    if(image.packed && !validateDesktopPackedImage(image,bytes,size))return fail(DesktopPresentationFault::Invalid);
    const auto drawAt=mediaNow();
    if(display_.beginImage({image.x,image.y,image.width,image.height})!=DisplayResult::Ok)
        return fail(DesktopPresentationFault::Transfer);
    const auto result=decodeDesktopImage(image,bytes,size,*this);
    if(result!=DesktopImageResult::Ok) return fail(result==DesktopImageResult::Invalid
        ?DesktopPresentationFault::Invalid:result==DesktopImageResult::Output
        ?DesktopPresentationFault::Transfer:DesktopPresentationFault::Decode);
    if(!current()) return false;
    if(display_.endImage()!=DisplayResult::Ok)return fail(DesktopPresentationFault::Transfer);
    mediaDraw(mediaNow()-drawAt);imageSeen_=true; return true;
}
bool DesktopFramePresenter::frame(const DesktopRecordHeader& header,const std::uint8_t* bytes,std::size_t size) {
    if(!current() || !valid()) return false;
    if(header.kind!='F' || !validateDesktopSmallRecord(header,bytes,size,DesktopRecordDirection::FromHost,context_))
        return fail(DesktopPresentationFault::Invalid);
    const auto id=std::uint32_t(bytes[0]) | std::uint32_t(bytes[1])<<8 | std::uint32_t(bytes[2])<<16 | std::uint32_t(bytes[3])<<24;
    if(!imageSeen_ || id<=presentedFrame_) return fail(DesktopPresentationFault::Sequence);
    if(!fence(true) || !current()) return false;
    if(!port_.acknowledge(context_.session,id)) return fail(DesktopPresentationFault::Ack);
    mediaFrame();mediaFrameQuality(bytes[8]);mediaFrameIdentity(context_.session,id);
    presentedFrame_=id; imageSeen_=false; return true;
}
bool DesktopFramePresenter::close() {
    if(closed_) return true;
    if(!valid()) return false;
    // Panel health and borrowed memory are distinct. Refused submit/touch
    // errors retain no pixels; direct application clearing can still retain
    // them even when this presenter's pendingBytes_ is null.
    if(display_.pending() && !fence(false)) return false;
    if(display_.abortImage()!=DisplayResult::Ok)return false;
    pendingBytes_=nullptr;
    closed_=true; return true;
}
} // namespace csos
