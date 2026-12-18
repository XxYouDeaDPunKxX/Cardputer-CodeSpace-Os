#pragma once
#include <array>
#include <cstdint>
namespace csos {
struct TraceFrameRx {std::uint32_t firstUs=0,lastUs=0,frameUs=0;std::uint16_t tiles=0;};
struct FrameTraceRecord {
    std::uint32_t frameId=0,firstTileRxUs=0;
    std::uint16_t lastTileRx64=0,frameRx64=0,drawDone64=0,ackQueued64=0;
};
struct FrameTraceStats {
    std::uint32_t total=0,sampled=0,anomalies=0,sampledOverwritten=0,anomaliesOverwritten=0,invalid=0,saturated=0;
};
// One UI writer, no output or synchronization. Traverse only after it stops.
class FrameTrace {
public:
    void reset(){stats_={};}
    void record(std::uint32_t id,TraceFrameRx,std::uint32_t drawUs,std::uint32_t ackUs,std::uint16_t drawnTiles,bool ackQueued);
    FrameTraceStats stats()const{return stats_;}
    bool sample(std::uint32_t index,FrameTraceRecord&)const;
    bool anomaly(std::uint32_t index,FrameTraceRecord&)const;
private:
    std::array<FrameTraceRecord,256> samples_{};
    std::array<FrameTraceRecord,64> anomalies_{};
    FrameTraceStats stats_{};
};
struct AckTraceRecord {std::uint32_t frameId=0,startedUs=0;std::uint16_t duration64=0,status=0;};
struct AckTraceStats {
    std::uint32_t total=0,sampled=0,failures=0,sampledOverwritten=0,failuresOverwritten=0,durationSaturated=0;
};
// One transport writer. Accepted means SDK submission, never host receipt.
class AckTrace {
public:
    void reset(){stats_={};}
    void record(std::uint32_t id,std::uint32_t startedUs,std::uint32_t finishedUs,bool accepted);
    AckTraceStats stats()const{return stats_;}
    bool sample(std::uint32_t index,AckTraceRecord&)const;
    bool failure(std::uint32_t index,AckTraceRecord&)const;
private:
    std::array<AckTraceRecord,256> samples_{};
    std::array<AckTraceRecord,16> failures_{};
    AckTraceStats stats_{};
};
struct AudioGapRecord {std::uint32_t atUs=0,gapUs=0;};
struct AudioGapStats {std::uint32_t messages=0,bytes=0,intervals=0,longCount=0,overwritten=0,histogramSaturated=0;};
// One RX writer; only complete nonempty S packet payloads reach this owner.
class AudioGapTrace {
public:
    void reset();
    void record(std::uint32_t atUs,std::uint16_t bytes);
    AudioGapStats stats()const{return stats_;}
    std::uint16_t histogram(unsigned index)const{return index<histogram_.size()?histogram_[index]:0;}
    bool gap(std::uint32_t index,AudioGapRecord&)const;
private:
    std::array<AudioGapRecord,512> gaps_{};
    std::array<std::uint16_t,256> histogram_{};
    AudioGapStats stats_{};
    std::uint32_t previousUs_=0;
    bool primed_=false;
};
static_assert(sizeof(FrameTraceRecord)==16 && sizeof(AckTraceRecord)==12 && sizeof(AudioGapRecord)==8);
} // namespace csos
