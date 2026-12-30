#include "csos/frame_trace_device.hpp"
#if CONFIG_CSOS_FRAME_TRACE
#include "esp_app_trace.h"
#include "esp_timer.h"
#include "esp_rom_crc.h"
#include <cstdio>
namespace csos {
namespace {
FrameTrace frames;
AckTrace acknowledgements;
AudioGapTrace audio;
std::uint16_t drawnTiles=0;
std::uint32_t drawnAt=0;
bool write(const char* line,std::size_t size){return esp_apptrace_write(ESP_APPTRACE_DEST_JTAG,line,size,0)==ESP_OK;}
struct Dump {
    std::uint32_t count=0,crc=0;
    bool complete=write("[CXL-DIAG BEGIN v1]\n",20);
    template<class... T>void row(const char* format,T... values) {
        char line[128];const auto size=std::snprintf(line,sizeof line,format,unsigned(values)...);
        if(size<=0 || std::size_t(size)>=sizeof line){complete=false;return;}
        crc=esp_rom_crc32_le(crc,reinterpret_cast<const std::uint8_t*>(line),size);
        ++count;if(!write(line,size))complete=false;
    }
    bool end()const {
        char line[96];const auto size=std::snprintf(line,sizeof line,"[CXL-DIAG END count=%u crc32=%08lx complete=%u]\n",
            unsigned(count),static_cast<unsigned long>(crc),unsigned(complete));
        return size>0 && std::size_t(size)<sizeof line && write(line,size) && complete;
    }
};
}
std::uint32_t frameTraceNow(){return static_cast<std::uint32_t>(esp_timer_get_time());}
void frameTraceUiReset(){frames.reset();drawnTiles=0;drawnAt=0;}
void frameTraceWorkerReset(){acknowledgements.reset();audio.reset();}
void frameTraceImageDrawn(){if(drawnTiles!=65535u)++drawnTiles;drawnAt=frameTraceNow();}
void frameTraceFrame(std::uint32_t id,TraceFrameRx rx,bool queued){
    frames.record(id,rx,drawnAt,frameTraceNow(),drawnTiles,queued);drawnTiles=0;drawnAt=0;
}
void frameTraceAudio(std::uint16_t bytes){if(bytes)audio.record(frameTraceNow(),bytes);}
void frameTraceBatch(DesktopRecordContext context,const std::uint8_t* bytes,std::size_t size,std::uint32_t started,bool accepted){
    const auto finished=frameTraceNow();
    // This is the already serialized, locally generated batch submitted to the
    // SDK, not a second network parser or a remote acknowledgement.
    while(size) {
        DesktopRecordHeader header;
        if(!bytes || size<8 || !parseDesktopRecordHeader(bytes,8,DesktopRecordDirection::ToHost,context,header) || header.size>size-8)return;
        if(header.kind=='A' && header.size==4) {
            const auto* p=bytes+8;
            const auto id=std::uint32_t(p[0])|std::uint32_t(p[1])<<8|std::uint32_t(p[2])<<16|std::uint32_t(p[3])<<24;
            acknowledgements.record(id,started,finished,accepted);
        }
        bytes+=8+header.size;size-=8+header.size;
    }
}
bool frameTraceDump(){
    Dump dump;const auto f=frames.stats();const auto a=acknowledgements.stats();const auto s=audio.stats();
    dump.row("frame_stats,%u,%u,%u,%u,%u,%u,%u\n",f.total,f.sampled,f.anomalies,f.sampledOverwritten,f.anomaliesOverwritten,f.invalid,f.saturated);
    dump.row("tx_stats,%u,%u,%u,%u,%u,%u\n",a.total,a.sampled,a.failures,a.sampledOverwritten,a.failuresOverwritten,a.durationSaturated);
    dump.row("audio_stats,%u,%u,%u,%u,%u,%u\n",s.messages,s.bytes,s.intervals,s.longCount,s.overwritten,s.histogramSaturated);
    const auto frameRow=[&](const FrameTraceRecord& row,unsigned anomalous){
        dump.row("frame,%u,%u,%u,%u,%u,%u,%u\n",row.frameId,row.firstTileRxUs,row.lastTileRx64,row.frameRx64,row.drawDone64,row.ackQueued64,anomalous);
    };
    FrameTraceRecord frame;
    for(auto i=f.sampledOverwritten;i<f.sampled;++i)if(frames.sample(i,frame))frameRow(frame,0);
    for(auto i=f.anomaliesOverwritten;i<f.anomalies;++i)if(frames.anomaly(i,frame))frameRow(frame,1);
    AckTraceRecord ack;
    const auto ackRow=[&](const AckTraceRecord& row){dump.row("ack_tx,%u,%u,%u,%u\n",row.frameId,row.startedUs,row.duration64,row.status);};
    for(auto i=a.sampledOverwritten;i<a.sampled;++i)if(acknowledgements.sample(i,ack))ackRow(ack);
    for(auto i=a.failuresOverwritten;i<a.failures;++i)if(acknowledgements.failure(i,ack))ackRow(ack);
    for(unsigned i=0;i<256;++i)if(const auto hits=audio.histogram(i))dump.row("audio_hist,%u,%u\n",i,hits);
    AudioGapRecord gap;
    for(auto i=s.overwritten;i<s.longCount;++i)if(audio.gap(i,gap))dump.row("audio_gap,%u,%u\n",gap.atUs,gap.gapUs);
    return dump.end();
}
} // namespace csos
#endif
