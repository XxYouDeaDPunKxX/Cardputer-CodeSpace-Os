#include "csos/media_telemetry_device.hpp"
#include "csos/diagnostic_usb_console.hpp"
#include "esp_app_trace.h"
#include "esp_heap_caps.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
static std::int64_t micros;static unsigned clocks,writes,heapCalls;static std::string output;
#if CONFIG_CSOS_USB_HEALTH
bool csos::tryWriteDiagnosticUsb(const char* bytes,std::size_t size) {
    CHECK(size>0 && size<640);++writes;output.append(bytes,size);return false;
}
#endif
std::int64_t esp_timer_get_time(){++clocks;return micros;}
esp_err_t esp_apptrace_write(esp_apptrace_dest_t dest,const void* bytes,std::uint32_t size,std::uint32_t timeout){
    CHECK(!CONFIG_CSOS_USB_HEALTH && dest==ESP_APPTRACE_DEST_JTAG && !timeout && size<640);++writes;
    output.append(static_cast<const char*>(bytes),size);return -1;
}
std::size_t heap_caps_get_free_size(unsigned caps){CHECK(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT) || caps==MALLOC_CAP_DMA);++heapCalls;return caps==MALLOC_CAP_DMA?123:456;}
std::size_t heap_caps_get_minimum_free_size(unsigned caps){CHECK(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));++heapCalls;return 234;}
std::size_t heap_caps_get_largest_free_block(unsigned caps){CHECK(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT) || caps==MALLOC_CAP_DMA);++heapCalls;return caps==MALLOC_CAP_DMA?111:333;}
unsigned uxTaskGetStackHighWaterMark(void* task){CHECK(!task);++heapCalls;return 789;}
int main(){
    mediaTelemetryReset();micros=0xfffffff0u;mediaAudio(120);mediaAudioCycle();mediaAudioBuffer(80);
    micros=static_cast<std::int64_t>(0xfffffff0u)+80000;mediaAudio(240);mediaAudioCycle();mediaAudioBuffer(40);
    mediaSlotWait(12);mediaSlotWait(10);mediaQueueWait(13);mediaDraw(14);mediaDraw(4);
    mediaFrame();mediaJpeg(15);mediaDmaWait(16);mediaWsDataCallback();mediaAudioWrite(17);mediaMicrophoneProcess(18);
    mediaPlaybackReceive(960,true);mediaPlaybackReceive(240,false);
    mediaPlaybackRender(2032,832,true);mediaPlaybackRender(64,64,false);
    mediaPlaybackWritten();mediaPlaybackDiscard(64);
    mediaSettingsSave(321,2);mediaJpegBackend(true);mediaJpegBackend(true);mediaJpegBackend(false);
    DesktopAudioSnapshot audio;audio.captureActive=audio.hostReady=audio.captureWanted=true;
    audio.capturePackets=7;audio.playbackDrops=8;audio.captureDrops=9;audio.underruns=10;audio.overflows=11;audio.remoteState=2;audio.error=3;
#if CONFIG_CSOS_MICROPHONE_TRACE
    audio.traceDrops=19;
#endif
    mediaTelemetryService(audio,4,5);
#if CONFIG_CSOS_MEDIA_TELEMETRY
    CHECK(writes==4 && heapCalls==6);
    CHECK(output.find("jpeg_block=2 jpeg_legacy=1")!=std::string::npos);
    CHECK(output.find("save_us=321 saves=1 save_result_mask=4 ")!=std::string::npos);
    CHECK(output.find("received=360 arrival_gap_us=80000 worker_gap_us=80000 i2s_write_us=17 buffer_min=40 buffer_max=80 slot_wait_us=12 queue_wait_us=13 draw_us=14 frames=1 tiles=2 wanted=1 remote=2 error=3 ")!=std::string::npos);
    CHECK(output.find("draw_sum_us=18 jpeg_decode_us=15 dma_wait_us=16 minimum_internal_bytes=234 dma_free=123 dma_largest=111 ws_poll_max_us=unknown ws_data_callbacks=1 ")!=std::string::npos);
    const char* packetCounters="packets=7 playback_drops=8 capture_drops=9 gaps=10 limited=4 mic_process_max_us=18 heap=456 largest=333 mic_limited=5"
#if CONFIG_CSOS_MICROPHONE_TRACE
        " trace_drops=19"
#endif
        " overflow=11 stack_bytes=789 ";
    CHECK(output.find(packetCounters)!=std::string::npos);
    CHECK(output.find("admitted_samples=960 rejected_samples=240 rejected_packets=1 trimmed_samples=1072 trim_events=1 consumed_samples=128 silence_samples=128 render_cycles=2 written_samples=128 disabled_samples=64 playback=0 negotiated=0")!=std::string::npos);
    CHECK(output.find("run=1 batch=1 row=1 start_us=0 ")!=std::string::npos);
    CHECK(output.find("drops=0\n")!=std::string::npos && output.find("drops=3\n")!=std::string::npos);
    output.clear();micros+=3001000;mediaTelemetryService(audio,4,5);
    CHECK(writes==8 && output.find("received=0 arrival_gap_us=0 worker_gap_us=0 i2s_write_us=0 buffer_min=unknown buffer_max=unknown")!=std::string::npos);
    CHECK(output.find("run=1 batch=2 row=1 ")!=std::string::npos && output.find("drops=4\n")!=std::string::npos);
    CHECK(output.find("mic_process_max_us=0 ")!=std::string::npos);
    mediaTelemetryReset();micros=3000000;CHECK(!mediaTelemetryDue());micros=3001000;CHECK(mediaTelemetryDue());CHECK(!mediaTelemetryDue());
    micros=6002000;CHECK(mediaTelemetryDue()); // Refused output never stalls the cadence.
    mediaAudio(7);mediaTelemetryReset();output.clear();mediaTelemetryService({},0,0);CHECK(output.find("received=0 arrival_gap_us=0")!=std::string::npos);
    CHECK(mediaNow()==6002000 && clocks);
    mediaTelemetryReset();output.clear();const auto beforeWrites=writes;
    const std::uint32_t maximum=0xffffffffu;
    mediaAudio(maximum);mediaSlotWait(maximum);mediaQueueWait(maximum);mediaDraw(maximum);mediaJpeg(maximum);mediaDmaWait(maximum);
    mediaPixelCallback(maximum);mediaTransfer(maximum,true);mediaTransfer(1,false);mediaFrameQuality(0);mediaFrameQuality(2);
    mediaPlaybackReceive(maximum,true);mediaPlaybackReceive(maximum,false);mediaPlaybackDiscard(maximum);
    mediaTelemetryService(audio,maximum,maximum);
    CHECK(writes==beforeWrites+4); // Every worst-value row including identities must fit640.
    CHECK(output.find("pixel_callback_us=4294967295 transfer_sum_us=4294967295 transfer_max_us=4294967295 transfers=1 transfer_failures=1 f_quality_mask=5")!=std::string::npos);
#else
    CHECK(!mediaNow() && !mediaTelemetryDue() && !clocks && !writes && !heapCalls && output.empty());
#endif
    std::puts("PASS optional native aggregate media: exact peaks/counts, refused USB/JTAG without retry, Off zero I/O");
}
