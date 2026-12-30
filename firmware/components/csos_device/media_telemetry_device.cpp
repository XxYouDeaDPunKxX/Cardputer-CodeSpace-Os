#include "csos/media_telemetry_device.hpp"
#if CONFIG_CSOS_MEDIA_TELEMETRY
#include "csos/media_telemetry.hpp"
#include "csos/audio_signal.hpp"
#if CONFIG_CSOS_USB_HEALTH
#include "csos/diagnostic_usb_console.hpp"
#else
#include "esp_app_trace.h"
#endif
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <cstdio>
namespace csos {
namespace {
MediaTelemetry totals;
std::uint32_t arrivalAt=0,cycleAt=0,cyclePeak=0,writePeak=0,micProcessPeak=0,bufferMin=0,bufferMax=0,servicedAt=0;
bool arrivalPrimed=false,cyclePrimed=false,bufferSampled=false;
std::uint32_t run=0,batch=0,refused=0,cutUs=0,observerUs=0;
std::uint64_t intervalStart=0,intervalEnd=0;
void emit(char* line,int size,unsigned row){
    if(size<=0 || size>=640){++refused;return;}
    if(line[size-1]=='\n')--size;
    const int suffix=std::snprintf(line+size,640-size,
        " run=%lu batch=%lu row=%u start_us=%llu end_us=%llu cut_us=%lu drops=%lu\n",
        static_cast<unsigned long>(run),static_cast<unsigned long>(batch),row,
        static_cast<unsigned long long>(intervalStart),static_cast<unsigned long long>(intervalEnd),
        static_cast<unsigned long>(cutUs),static_cast<unsigned long>(refused));
    if(suffix<=0 || suffix>=640-size){++refused;return;}
    size+=suffix;
#if CONFIG_CSOS_USB_HEALTH
    if(!tryWriteDiagnosticUsb(line,static_cast<std::size_t>(size)))++refused;
#else
    if(esp_apptrace_write(ESP_APPTRACE_DEST_JTAG,line,size,0)!=ESP_OK)++refused;
#endif
}
}
std::uint32_t mediaNow(){return static_cast<std::uint32_t>(esp_timer_get_time());}
void mediaSlotWait(std::uint32_t us){totals.slotWait(us);}
void mediaQueueWait(std::uint32_t us){totals.queueWait(us);}
void mediaDraw(std::uint32_t us){totals.draw(us);}
void mediaFrame(){totals.frame();}
void mediaAudio(std::uint32_t bytes){
    const auto at=mediaNow();totals.audio(bytes,arrivalPrimed?at-arrivalAt:0);arrivalAt=at;arrivalPrimed=true;
}
void mediaJpeg(std::uint32_t us){totals.jpeg(us);}
void mediaJpegBackend(bool block){totals.jpegBackend(block);}
void mediaDmaWait(std::uint32_t us){totals.dmaWait(us);}
void mediaWsDataCallback(){totals.wsDataCallback();}
void mediaPlaybackReceive(unsigned samples,bool accepted){totals.playbackReceive(samples,accepted);}
void mediaPlaybackRender(unsigned before,unsigned after,bool played){totals.playbackRender(before,after,played);}
void mediaPlaybackWritten(){totals.playbackWritten();}
void mediaPlaybackDiscard(unsigned samples){totals.playbackDiscard(samples);}
void mediaPixelCallback(std::uint32_t us){totals.pixelCallback(us);}
void mediaTransfer(std::uint32_t us,bool completed){totals.transfer(us,completed);}
void mediaFrameQuality(unsigned quality){totals.frameQuality(quality);}
void mediaFrameIdentity(std::uint32_t session,std::uint32_t frame){totals.frameIdentity(session,frame);}
void mediaSettingsSave(std::uint32_t us,unsigned result){totals.settingsSave(us,result);}
void mediaTelemetryReset(){
    totals.reset();arrivalAt=cycleAt=cyclePeak=writePeak=micProcessPeak=bufferMin=bufferMax=servicedAt=0;
    arrivalPrimed=cyclePrimed=bufferSampled=false;
    ++run;batch=refused=cutUs=observerUs=0;intervalStart=intervalEnd=esp_timer_get_time();
}
void mediaAudioCycle(){
    const auto at=mediaNow();if(cyclePrimed)cyclePeak=std::max(cyclePeak,at-cycleAt);
    cycleAt=at;cyclePrimed=true;
}
void mediaAudioBuffer(unsigned queued){
    bufferMin=bufferSampled?std::min(bufferMin,std::uint32_t(queued)):queued;
    bufferMax=std::max(bufferMax,std::uint32_t(queued));bufferSampled=true;
}
void mediaAudioWrite(std::uint32_t us){writePeak=std::max(writePeak,us);}
void mediaMicrophoneProcess(std::uint32_t us){micProcessPeak=std::max(micProcessPeak,us);}
bool mediaTelemetryDue(){
    const auto at=static_cast<std::uint32_t>(esp_timer_get_time()/1000);
    if(at-servicedAt<=3000u)return false;
    servicedAt=at;return true;
}
void mediaTelemetryService(const DesktopAudioSnapshot& audio,std::uint32_t limited,std::uint32_t micLimited){
    const auto serviceAt=mediaNow();intervalEnd=esp_timer_get_time();++batch;
    const auto row=totals.take();cutUs=mediaNow()-serviceAt;
    const auto ms=static_cast<unsigned long>(intervalEnd/1000);
    const auto caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    char line[640],buffer[64];
    if(bufferSampled)std::snprintf(buffer,sizeof buffer,"buffer_min=%lu buffer_max=%lu",static_cast<unsigned long>(bufferMin),static_cast<unsigned long>(bufferMax));
    else std::snprintf(buffer,sizeof buffer,"buffer_min=unknown buffer_max=unknown");
    emit(line,std::snprintf(line,sizeof line,
        "[MEDIA] ms=%lu rate=%u received=%lu arrival_gap_us=%lu worker_gap_us=%lu i2s_write_us=%lu %s slot_wait_us=%lu queue_wait_us=%lu draw_us=%lu frames=%lu tiles=%lu wanted=%u remote=%u error=%u save_us=%lu saves=%lu save_result_mask=%lu\n",
        ms,unsigned(AudioProfile::Rate),static_cast<unsigned long>(row.audioBytes),static_cast<unsigned long>(row.arrivalGapUs),
        static_cast<unsigned long>(cyclePeak),static_cast<unsigned long>(writePeak),buffer,static_cast<unsigned long>(row.slotWaitUs),
        static_cast<unsigned long>(row.queueWaitUs),static_cast<unsigned long>(row.drawUs),static_cast<unsigned long>(row.frames),
        static_cast<unsigned long>(row.tiles),unsigned(audio.captureWanted),unsigned(audio.remoteState),unsigned(audio.error),
        static_cast<unsigned long>(row.saveUs),static_cast<unsigned long>(row.saves),static_cast<unsigned long>(row.saveResultMask)),1);
    emit(line,std::snprintf(line,sizeof line,
        "[VIDEO] ms=%lu draw_sum_us=%lu jpeg_decode_us=%lu dma_wait_us=%lu minimum_internal_bytes=%lu dma_free=%lu dma_largest=%lu ws_poll_max_us=unknown ws_data_callbacks=%lu pixel_callback_us=%lu transfer_sum_us=%lu transfer_max_us=%lu transfers=%lu transfer_failures=%lu f_quality_mask=%lu jpeg_block=%lu jpeg_legacy=%lu session=%lu frame=%lu\n",
        ms,static_cast<unsigned long>(row.drawSumUs),static_cast<unsigned long>(row.jpegDecodeUs),static_cast<unsigned long>(row.dmaWaitUs),
        static_cast<unsigned long>(heap_caps_get_minimum_free_size(caps)),static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_DMA)),
        static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)),static_cast<unsigned long>(row.wsDataCallbacks),
        static_cast<unsigned long>(row.pixelCallbackUs),static_cast<unsigned long>(row.transferSumUs),static_cast<unsigned long>(row.transferMaxUs),
        static_cast<unsigned long>(row.transfers),static_cast<unsigned long>(row.transferFailures),static_cast<unsigned long>(row.frameQualityMask),
        static_cast<unsigned long>(row.blockJpegs),static_cast<unsigned long>(row.legacyJpegs),
        static_cast<unsigned long>(row.lastSession),static_cast<unsigned long>(row.lastFrame)),2);
#if CONFIG_CSOS_MICROPHONE_TRACE
    std::snprintf(buffer,sizeof buffer," trace_drops=%lu",static_cast<unsigned long>(audio.traceDrops));
#else
    buffer[0]=0;
#endif
    emit(line,std::snprintf(line,sizeof line,
        "[AUDIO] ms=%lu mic=%u host=%u packets=%lu playback_drops=%lu capture_drops=%lu gaps=%lu limited=%lu mic_process_max_us=%lu heap=%lu largest=%lu mic_limited=%lu%s overflow=%lu stack_bytes=%lu\n",
        ms,unsigned(audio.captureActive),unsigned(audio.hostReady),static_cast<unsigned long>(audio.capturePackets),
        static_cast<unsigned long>(audio.playbackDrops),static_cast<unsigned long>(audio.captureDrops),static_cast<unsigned long>(audio.underruns),
        static_cast<unsigned long>(limited),static_cast<unsigned long>(micProcessPeak),static_cast<unsigned long>(heap_caps_get_free_size(caps)),
        static_cast<unsigned long>(heap_caps_get_largest_free_block(caps)),static_cast<unsigned long>(micLimited),buffer,
        static_cast<unsigned long>(audio.overflows),static_cast<unsigned long>(uxTaskGetStackHighWaterMark(nullptr))),3);
    emit(line,std::snprintf(line,sizeof line,
        "[PLAYBACK] ms=%lu admitted_samples=%lu rejected_samples=%lu rejected_packets=%lu trimmed_samples=%lu trim_events=%lu consumed_samples=%lu silence_samples=%lu render_cycles=%lu written_samples=%lu disabled_samples=%lu playback=%u negotiated=%u observer_prev_us=%lu\n",
        ms,static_cast<unsigned long>(row.admittedSamples),static_cast<unsigned long>(row.rejectedSamples),static_cast<unsigned long>(row.rejectedPackets),
        static_cast<unsigned long>(row.trimmedSamples),static_cast<unsigned long>(row.trimEvents),static_cast<unsigned long>(row.consumedSamples),
        static_cast<unsigned long>(row.silenceSamples),static_cast<unsigned long>(row.renderCycles),static_cast<unsigned long>(row.writtenSamples),
        static_cast<unsigned long>(row.disabledSamples),unsigned(audio.playbackWanted),unsigned(audio.negotiated),static_cast<unsigned long>(observerUs)),4);
    cyclePeak=writePeak=micProcessPeak=bufferMin=bufferMax=0;bufferSampled=false;
    observerUs=mediaNow()-serviceAt;intervalStart=intervalEnd;
}
} // namespace csos
#endif
