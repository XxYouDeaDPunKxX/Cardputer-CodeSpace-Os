#include "desktop_presentation_owner.hpp"
#include "csos/external_devices.hpp"
#include "csos/frame_trace_device.hpp"
#include "csos/media_telemetry_hooks.hpp"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstring>
#include <new>
namespace csos {
std::uint32_t DesktopPresentationOwner::milliseconds(void*) { return std::uint32_t(esp_timer_get_time()/1000); }
void DesktopPresentationOwner::yield(void*) { externalDisplay().waitCompletion(); }
bool DesktopPresentationOwner::begin(const PresentationJob& job) {
    if(state_.phase!=PresentationPhase::Idle && state_.phase!=PresentationPhase::Released)return false;
    if(!job.token.context || !job.token.attempt || !job.context.session || job.context.session!=job.outbox.session)return false;
    const auto band=job.borrowedBand;
    if(!band.bytes || band.capacity<ExternalDisplay::MaxRegionBytes
        || (reinterpret_cast<std::uintptr_t>(band.bytes)&15)
        || !esp_ptr_dma_capable(band.bytes)
        || !esp_ptr_dma_capable(band.bytes+ExternalDisplay::MaxRegionBytes-1)
        || externalDisplay().pending())return false;
    job_=job;options_=job.options;state_={};state_.token=job.token;state_.phase=PresentationPhase::Clearing;
    bands_[0]=band.bytes;bands_[1]=nullptr;
    stopping_=clearPending_=false;clearRow_=0;touchReadAt_=0;retained_={};return true;
}
bool DesktopPresentationOwner::current() { return !stopping_ && desktopSessionCurrent(job_.token); }
void DesktopPresentationOwner::service() { serviceDesktopPresentation(*this); }
bool DesktopPresentationOwner::command(std::uint8_t kind,const std::uint8_t* bytes,std::size_t size) {
    return current() && queueDesktopCommand(job_.outbox,kind,bytes,size,milliseconds(nullptr))==DesktopOutboxResult::Queued;
}
bool DesktopPresentationOwner::acknowledge(std::uint32_t session,std::uint32_t frame) {
    if(session!=job_.context.session)return false;
    const std::uint8_t bytes[]{std::uint8_t(frame),std::uint8_t(frame>>8),std::uint8_t(frame>>16),std::uint8_t(frame>>24)};
    return command('A',bytes,sizeof bytes);
}
void DesktopPresentationOwner::fail(PresentationFault value) {
    if(state_.fault==PresentationFault::None)state_.fault=value;
    if(frames_)state_.detail=frames_->fault();
    stopping_=true;state_.phase=PresentationPhase::Closing;
}
bool DesktopPresentationOwner::allocate() {
    bands_[1]=static_cast<std::uint8_t*>(heap_caps_aligned_alloc(16,ExternalDisplay::MaxRegionBytes,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT|MALLOC_CAP_DMA));
    if(!bands_[1])return false;
    frames_.reset(new(std::nothrow) DesktopFramePresenter(job_.context,externalDisplay(),
        {bands_[0],ExternalDisplay::MaxRegionBytes},{bands_[1],ExternalDisplay::MaxRegionBytes},*this,{milliseconds,yield,nullptr}));
    return bool(frames_);
}
void DesktopPresentationOwner::release() {
    // Unknown DMA retains its bands. Retrying never blocks the application.
    if(frames_ && !frames_->close())return;
    if(!frames_ && externalDisplay().pollCompletion()!=DisplayResult::Ok)return;
    if(retained_.bytes && !releaseDesktopImage(retained_))return;
    retained_={};frames_.reset();
    if(bands_[1])heap_caps_free(bands_[1]);
    bands_[0]=bands_[1]=nullptr;job_.borrowedBand={};
    state_.phase=PresentationPhase::Released;
}
void DesktopPresentationOwner::step(std::uint32_t now) {
    if(state_.phase==PresentationPhase::Idle || state_.phase==PresentationPhase::Released)return;
    if(stopping_ || !current()){state_.phase=PresentationPhase::Closing;release();return;}
    if(!frames_ && !allocate()){fail(PresentationFault::Memory);return;}
    auto& display=externalDisplay();
    if(state_.phase==PresentationPhase::Clearing) {
        const auto done=display.pollCompletion();
        if(done==DisplayResult::Busy)return;
        if(done!=DisplayResult::Ok){fail(PresentationFault::Display);return;}
        if(clearPending_){clearPending_=false;clearRow_+=16;}
        if(clearRow_<240) {
            std::memset(bands_[0],0,ExternalDisplay::MaxRegionBytes);
            if(display.present({0,int(clearRow_),320,16},bands_[0],ExternalDisplay::MaxRegionBytes)!=DisplayResult::Ok){fail(PresentationFault::Display);return;}
            clearPending_=true;return;
        }
        state_.phase=PresentationPhase::Active;
    }
    DesktopReceivedRecord record;
    if(takeDesktopRecord(record)) {
        bool ok=false;
        if(record.lease.bytes) {
            std::size_t size=0;const auto* bytes=desktopImageBytes(record.lease,size);
            state_.imageLossless=record.image.lossless;
            ok=(!record.image.lossless || state_.lossless) && frames_->image(record.header,record.image,bytes,size);
            if(ok)frameTraceImageDrawn();
            if(!releaseDesktopImage(record.lease)){retained_=record.lease;fail(PresentationFault::Cleanup);return;}
        }else if(record.header.kind=='F') {
            ok=frames_->frame(record.header,record.small.data(),record.header.size);
#if CONFIG_CSOS_FRAME_TRACE
            const auto* p=record.small.data();
            const auto id=std::uint32_t(p[0])|std::uint32_t(p[1])<<8|std::uint32_t(p[2])<<16|std::uint32_t(p[3])<<24;
            frameTraceFrame(id,record.trace,ok);
#endif
            if(ok) {
                state_.frame=frames_->presentedFrame();++state_.frames;
                std::memcpy(state_.frameInfo.data(),record.small.data(),state_.frameInfo.size());
                // Arm refinement here, atomically in the consumer's ordering:
                // a J arriving immediately after Y never races a UI snapshot.
                if(!state_.lossless && (record.small[10]&32)) {
                    const std::uint8_t version=1;
                    if(!command('Y',&version,1)){fail(PresentationFault::Input);return;}
                    state_.lossless=true;
                }
            }
        }
        if(!ok){fail(PresentationFault::Image);return;}
        now=milliseconds(nullptr); // Decode/fence can advance time before touch sampling.
    }
    sampleTouch(now);
}
void DesktopPresentationOwner::sampleTouch(std::uint32_t now) {
    auto& display=externalDisplay();
    // Also called between completed bands of a long image. Never read a live
    // DMA transaction or give the application a second SPI2 owner.
    if(state_.phase==PresentationPhase::Active && current() &&
       options_.touch && state_.frame && now-touchReadAt_>=20) {
        RawTouch raw;const auto result=display.readTouch(raw);
        if(result!=DisplayResult::Busy) {
            touchReadAt_=now;state_.touch=raw;state_.touchAt=now;state_.touchFrame=state_.frame;
            state_.touchResult=result;++state_.touchSequence;
            if(result!=DisplayResult::Ok && result!=DisplayResult::Invalid)fail(PresentationFault::Display);
        }
    }
}
} // namespace csos
