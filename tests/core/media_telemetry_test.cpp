#include "csos/media_telemetry.hpp"
#include "csos/audio_playback.hpp"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
int main(){
    // Real playback branches: accounting must separate ring refusal, late trim,
    // unprimed silence, accepted output and the explicit disable discard.
    {
        MediaTelemetry meter;AudioPlayback playback;AudioCodec codec;
        std::array<std::uint8_t,4095> data{};
        std::array<std::int16_t,AudioProfile::DeviceSamples*2> out{};
        const auto receive=[&](unsigned size){const bool accepted=playback.receive(data.data(),size);meter.playbackReceive(size,accepted);};
        const auto render=[&]{const auto before=playback.queued();const bool played=playback.render(codec,5,65536,out);
            meter.playbackRender(before,playback.queued(),played);};
        render();receive(4095);receive(240);render();
        meter.playbackWritten();meter.playbackDiscard(playback.queued());playback.enabled(false);render();
        auto sample=meter.take();
        CHECK(sample.admittedSamples==4095 && sample.rejectedSamples==240 && sample.rejectedPackets==1);
        CHECK(sample.trimmedSamples==2175 && sample.trimEvents==1 && sample.consumedSamples==128);
        CHECK(sample.silenceSamples==256 && sample.renderCycles==3 && sample.writtenSamples==128 && sample.disabledSamples==1792);
        sample=meter.take();CHECK(!sample.admittedSamples && !sample.rejectedSamples && !sample.trimEvents && !sample.renderCycles);
    }
    MediaTelemetry probe;
    probe.jpegBackend(true);probe.jpegBackend(true);probe.jpegBackend(false);
    auto backends=probe.take();CHECK(backends.blockJpegs==2 && backends.legacyJpegs==1);
    backends=probe.take();CHECK(!backends.blockJpegs && !backends.legacyJpegs);
    probe.jpegBackend(true);probe.reset();backends=probe.take();CHECK(!backends.blockJpegs && !backends.legacyJpegs);
    probe.slotWait(20);probe.slotWait(10);probe.queueWait(31);probe.queueWait(30);
    probe.draw(50);probe.draw(7);probe.frame();probe.frame();
    probe.audio(240,80000);probe.audio(120,79999);probe.jpeg(12);probe.jpeg(13);
    probe.dmaWait(14);probe.dmaWait(15);probe.wsDataCallback();
    auto row=probe.take();
    CHECK(row.slotWaitUs==20 && row.queueWaitUs==31 && row.drawUs==50 && row.drawSumUs==57);
    CHECK(row.frames==2 && row.tiles==2 && row.audioBytes==360 && row.arrivalGapUs==80000);
    CHECK(row.jpegDecodeUs==25 && row.dmaWaitUs==29 && row.wsDataCallbacks==1);
    row=probe.take();CHECK(!row.slotWaitUs && !row.queueWaitUs && !row.drawUs && !row.frames && !row.tiles);
    CHECK(!row.audioBytes && !row.arrivalGapUs && !row.drawSumUs && !row.jpegDecodeUs && !row.dmaWaitUs && !row.wsDataCallbacks);
    probe.audio(0xffffffffu,0);probe.audio(2,0);probe.jpeg(0xffffffffu);probe.jpeg(3);
    row=probe.take();CHECK(row.audioBytes==1 && row.jpegDecodeUs==2);
    probe.draw(99);probe.slotWait(98);probe.reset();row=probe.take();CHECK(!row.tiles && !row.drawUs && !row.slotWaitUs);

    constexpr unsigned count=30000;std::atomic<unsigned> done{0};
    std::thread first([&]{for(unsigned i=1;i<=count;++i){probe.audio(1,i);probe.slotWait(i);}++done;});
    std::thread second([&]{for(unsigned i=1;i<=count;++i){probe.draw(2);probe.frame();probe.queueWait(i);}++done;});
    std::thread third([&]{for(unsigned i=1;i<=count;++i){probe.jpeg(3);probe.dmaWait(4);probe.wsDataCallback();}++done;});
    std::uint64_t audio=0,tiles=0,frames=0,draw=0,jpeg=0,dma=0,callbacks=0;
    std::uint32_t slotMax=0,queueMax=0,gapMax=0;
    const auto consume=[&]{const auto value=probe.take();audio+=value.audioBytes;tiles+=value.tiles;frames+=value.frames;
        draw+=value.drawSumUs;jpeg+=value.jpegDecodeUs;dma+=value.dmaWaitUs;callbacks+=value.wsDataCallbacks;
        if(value.slotWaitUs>slotMax)slotMax=value.slotWaitUs;
        if(value.queueWaitUs>queueMax)queueMax=value.queueWaitUs;
        if(value.arrivalGapUs>gapMax)gapMax=value.arrivalGapUs;};
    while(done.load()!=3){consume();std::this_thread::yield();}
    first.join();second.join();third.join();consume();
    CHECK(audio==count && tiles==count && frames==count && draw==2*count && jpeg==3*count && dma==4*count && callbacks==count);
    CHECK(slotMax==count && queueMax==count && gapMax==count);
    // Previous aggregate128B plus the two32-bit decoder-path counters.
    static_assert(sizeof(MediaTelemetry)<=128+2*sizeof(std::uint32_t),"Aggregate plus decoder counts must remain bounded");
    std::puts("PASS source aggregate media: exact independent sums/peaks, clearing/reset/wrap and concurrent producer exchanges");
}
