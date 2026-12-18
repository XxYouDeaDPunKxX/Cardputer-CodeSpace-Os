#pragma once
#include <atomic>
#include <cstdint>
#include "csos/audio_signal.hpp"
namespace csos {
struct MediaTotals {
    std::uint32_t slotWaitUs=0,queueWaitUs=0,drawUs=0,frames=0,tiles=0,audioBytes=0,
        arrivalGapUs=0,drawSumUs=0,jpegDecodeUs=0,dmaWaitUs=0,wsDataCallbacks=0;
    std::uint32_t admittedSamples=0,rejectedSamples=0,rejectedPackets=0,trimmedSamples=0,trimEvents=0,
        consumedSamples=0,silenceSamples=0,renderCycles=0,writtenSamples=0,disabledSamples=0;
    std::uint32_t pixelCallbackUs=0,transferSumUs=0,transferMaxUs=0,transfers=0,transferFailures=0,frameQualityMask=0;
    std::uint32_t saveUs=0,saves=0,saveResultMask=0;
    std::uint32_t lastSession=0,lastFrame=0;
    std::uint32_t blockJpegs=0,legacyJpegs=0;
};
// Independent relaxed observations, not a coherent multi-owner snapshot.
// Multiple producers, one exchanging audio consumer; reset only when all stop.
class MediaTelemetry {
public:
    void slotWait(std::uint32_t us){peak(slotWaitUs_,us);}
    void queueWait(std::uint32_t us){peak(queueWaitUs_,us);}
    void draw(std::uint32_t us){peak(drawUs_,us);drawSumUs_.fetch_add(us,std::memory_order_relaxed);tiles_.fetch_add(1,std::memory_order_relaxed);}
    void frame(){frames_.fetch_add(1,std::memory_order_relaxed);}
    void audio(std::uint32_t bytes,std::uint32_t gap){audioBytes_.fetch_add(bytes,std::memory_order_relaxed);peak(arrivalGapUs_,gap);}
    void jpeg(std::uint32_t us){jpegDecodeUs_.fetch_add(us,std::memory_order_relaxed);}
    void jpegBackend(bool block){(block?blockJpegs_:legacyJpegs_).fetch_add(1,std::memory_order_relaxed);}
    void dmaWait(std::uint32_t us){dmaWaitUs_.fetch_add(us,std::memory_order_relaxed);}
    void wsDataCallback(){wsDataCallbacks_.fetch_add(1,std::memory_order_relaxed);}
    void playbackReceive(std::uint32_t samples,bool accepted);
    // Called under the playback owner's existing lock around one render.
    // Queue reduction beyond consumed samples is the source late-trim branch.
    void playbackRender(unsigned before,unsigned after,bool played);
    void playbackWritten(){writtenSamples_.fetch_add(AudioProfile::DeviceSamples,std::memory_order_relaxed);}
    void playbackDiscard(unsigned samples){disabledSamples_.fetch_add(samples,std::memory_order_relaxed);}
    void pixelCallback(std::uint32_t us){pixelCallbackUs_.fetch_add(us,std::memory_order_relaxed);}
    void transfer(std::uint32_t us,bool completed){
        if(completed){transferSumUs_.fetch_add(us,std::memory_order_relaxed);peak(transferMaxUs_,us);transfers_.fetch_add(1,std::memory_order_relaxed);}
        else transferFailures_.fetch_add(1,std::memory_order_relaxed);
    }
    void frameQuality(unsigned quality){if(quality<3)frameQualityMask_.fetch_or(1u<<quality,std::memory_order_relaxed);}
    void frameIdentity(std::uint32_t session,std::uint32_t frame){lastSession_.store(session,std::memory_order_relaxed);lastFrame_.store(frame,std::memory_order_relaxed);}
    void settingsSave(std::uint32_t us,unsigned result){saveUs_.fetch_add(us,std::memory_order_relaxed);saves_.fetch_add(1,std::memory_order_relaxed);if(result<32)saveResultMask_.fetch_or(1u<<result,std::memory_order_relaxed);}
    MediaTotals take();
    void reset(){take();lastSession_.store(0,std::memory_order_relaxed);lastFrame_.store(0,std::memory_order_relaxed);}
private:
    static void peak(std::atomic<std::uint32_t>&,std::uint32_t);
    std::atomic<std::uint32_t> slotWaitUs_{0},queueWaitUs_{0},drawUs_{0},frames_{0},tiles_{0},audioBytes_{0},
        arrivalGapUs_{0},drawSumUs_{0},jpegDecodeUs_{0},dmaWaitUs_{0},wsDataCallbacks_{0};
    std::atomic<std::uint32_t> admittedSamples_{0},rejectedSamples_{0},rejectedPackets_{0},trimmedSamples_{0},trimEvents_{0},
        consumedSamples_{0},silenceSamples_{0},renderCycles_{0},writtenSamples_{0},disabledSamples_{0};
    std::atomic<std::uint32_t> pixelCallbackUs_{0},transferSumUs_{0},transferMaxUs_{0},transfers_{0},transferFailures_{0},frameQualityMask_{0};
    std::atomic<std::uint32_t> saveUs_{0},saves_{0},saveResultMask_{0};
    std::atomic<std::uint32_t> lastSession_{0},lastFrame_{0};
    std::atomic<std::uint32_t> blockJpegs_{0},legacyJpegs_{0};
};
} // namespace csos
