#include "csos/media_telemetry.hpp"
namespace csos {
void MediaTelemetry::playbackReceive(std::uint32_t samples,bool accepted){
    if(accepted)admittedSamples_.fetch_add(samples,std::memory_order_relaxed);
    else {rejectedSamples_.fetch_add(samples,std::memory_order_relaxed);rejectedPackets_.fetch_add(1,std::memory_order_relaxed);}
}
void MediaTelemetry::playbackRender(unsigned before,unsigned after,bool played){
    renderCycles_.fetch_add(1,std::memory_order_relaxed);
    const unsigned consumed=played?AudioProfile::DeviceSamples:0;
    (played?consumedSamples_:silenceSamples_).fetch_add(AudioProfile::DeviceSamples,std::memory_order_relaxed);
    if(before>after+consumed){trimmedSamples_.fetch_add(before-after-consumed,std::memory_order_relaxed);trimEvents_.fetch_add(1,std::memory_order_relaxed);}
}
void MediaTelemetry::peak(std::atomic<std::uint32_t>& value,std::uint32_t sample){
    auto before=value.load(std::memory_order_relaxed);
    while(before<sample && !value.compare_exchange_weak(before,sample,std::memory_order_relaxed)){}
}
MediaTotals MediaTelemetry::take(){
    return {slotWaitUs_.exchange(0,std::memory_order_relaxed),queueWaitUs_.exchange(0,std::memory_order_relaxed),
        drawUs_.exchange(0,std::memory_order_relaxed),frames_.exchange(0,std::memory_order_relaxed),
        tiles_.exchange(0,std::memory_order_relaxed),audioBytes_.exchange(0,std::memory_order_relaxed),
        arrivalGapUs_.exchange(0,std::memory_order_relaxed),drawSumUs_.exchange(0,std::memory_order_relaxed),
        jpegDecodeUs_.exchange(0,std::memory_order_relaxed),dmaWaitUs_.exchange(0,std::memory_order_relaxed),
        wsDataCallbacks_.exchange(0,std::memory_order_relaxed),
        admittedSamples_.exchange(0,std::memory_order_relaxed),rejectedSamples_.exchange(0,std::memory_order_relaxed),
        rejectedPackets_.exchange(0,std::memory_order_relaxed),trimmedSamples_.exchange(0,std::memory_order_relaxed),
        trimEvents_.exchange(0,std::memory_order_relaxed),consumedSamples_.exchange(0,std::memory_order_relaxed),
        silenceSamples_.exchange(0,std::memory_order_relaxed),renderCycles_.exchange(0,std::memory_order_relaxed),
        writtenSamples_.exchange(0,std::memory_order_relaxed),disabledSamples_.exchange(0,std::memory_order_relaxed),
        pixelCallbackUs_.exchange(0,std::memory_order_relaxed),transferSumUs_.exchange(0,std::memory_order_relaxed),
        transferMaxUs_.exchange(0,std::memory_order_relaxed),transfers_.exchange(0,std::memory_order_relaxed),
        transferFailures_.exchange(0,std::memory_order_relaxed),frameQualityMask_.exchange(0,std::memory_order_relaxed),
        saveUs_.exchange(0,std::memory_order_relaxed),saves_.exchange(0,std::memory_order_relaxed),saveResultMask_.exchange(0,std::memory_order_relaxed),
        lastSession_.load(std::memory_order_relaxed),lastFrame_.load(std::memory_order_relaxed),
        blockJpegs_.exchange(0,std::memory_order_relaxed),legacyJpegs_.exchange(0,std::memory_order_relaxed)};
}
} // namespace csos
