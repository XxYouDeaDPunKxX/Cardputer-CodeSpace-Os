#include "csos/frame_trace.hpp"
#include <algorithm>
namespace csos {
namespace {
std::uint16_t quantize(std::uint32_t first,std::uint32_t at,bool& saturated) {
    const auto elapsed=at-first;
    if(elapsed>65535u*64u){saturated=true;return 65535;}
    return static_cast<std::uint16_t>((elapsed+32u)/64u);
}
template<class T,std::size_t N>
bool retained(const std::array<T,N>& rows,std::uint32_t index,std::uint32_t count,T& out) {
    out={};
    if(index>=count || count-index>N)return false;
    out=rows[index%N];return true;
}
}
void FrameTrace::record(std::uint32_t id,TraceFrameRx rx,std::uint32_t draw,std::uint32_t ack,std::uint16_t tiles,bool queued) {
    ++stats_.total;bool saturated=false;
    const bool invalid=!rx.tiles || rx.tiles!=tiles || !queued;
    const FrameTraceRecord row{id,rx.firstUs,quantize(rx.firstUs,rx.lastUs,saturated),quantize(rx.firstUs,rx.frameUs,saturated),
        quantize(rx.firstUs,draw,saturated),quantize(rx.firstUs,ack,saturated)};
    if(invalid)++stats_.invalid;
    if(saturated)++stats_.saturated;
    if(!(id&3u)) {
        samples_[stats_.sampled%samples_.size()]=row;
        if(stats_.sampled>=samples_.size())++stats_.sampledOverwritten;
        ++stats_.sampled;
    }
    if(invalid || saturated) {
        anomalies_[stats_.anomalies%anomalies_.size()]=row;
        if(stats_.anomalies>=anomalies_.size())++stats_.anomaliesOverwritten;
        ++stats_.anomalies;
    }
}
bool FrameTrace::sample(std::uint32_t i,FrameTraceRecord& out)const{return retained(samples_,i,stats_.sampled,out);}
bool FrameTrace::anomaly(std::uint32_t i,FrameTraceRecord& out)const{return retained(anomalies_,i,stats_.anomalies,out);}
void AckTrace::record(std::uint32_t id,std::uint32_t started,std::uint32_t finished,bool accepted) {
    bool saturated=false;const auto duration=quantize(started,finished,saturated);
    const AckTraceRecord row{id,started,duration,static_cast<std::uint16_t>((accepted?1u:2u)|(saturated?4u:0u))};
    ++stats_.total;if(saturated)++stats_.durationSaturated;
    if(accepted) {
        if(!(id&3u)) {
            samples_[stats_.sampled%samples_.size()]=row;
            if(stats_.sampled>=samples_.size())++stats_.sampledOverwritten;
            ++stats_.sampled;
        }
    }else {
        failures_[stats_.failures%failures_.size()]=row;
        if(stats_.failures>=failures_.size())++stats_.failuresOverwritten;
        ++stats_.failures;
    }
}
bool AckTrace::sample(std::uint32_t i,AckTraceRecord& out)const{return retained(samples_,i,stats_.sampled,out);}
bool AckTrace::failure(std::uint32_t i,AckTraceRecord& out)const{return retained(failures_,i,stats_.failures,out);}
void AudioGapTrace::reset(){stats_={};histogram_.fill(0);previousUs_=0;primed_=false;}
void AudioGapTrace::record(std::uint32_t at,std::uint16_t bytes) {
    ++stats_.messages;stats_.bytes+=bytes;
    if(primed_) {
        const auto elapsed=at-previousUs_;++stats_.intervals;
        auto& hits=histogram_[std::min<std::uint32_t>(elapsed/1000u,255u)];
        if(hits!=65535u)++hits;else ++stats_.histogramSaturated;
        if(elapsed>=80000u) {
            gaps_[stats_.longCount%gaps_.size()]={at,elapsed};
            if(stats_.longCount>=gaps_.size())++stats_.overwritten;
            ++stats_.longCount;
        }
    }
    previousUs_=at;primed_=true;
}
bool AudioGapTrace::gap(std::uint32_t i,AudioGapRecord& out)const{return retained(gaps_,i,stats_.longCount,out);}
} // namespace csos
