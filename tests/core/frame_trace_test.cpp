#include "csos/frame_trace.hpp"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
int main(){
    FrameTrace frames;FrameTraceRecord f;
    CHECK(!frames.sample(0,f) && !frames.anomaly(0,f));
    frames.record(8,{100,164,228,2},292,356,2,true);
    CHECK(frames.sample(0,f) && f.frameId==8 && f.firstTileRxUs==100);
    CHECK(f.lastTileRx64==1 && f.frameRx64==2 && f.drawDone64==3 && f.ackQueued64==4);
    CHECK(frames.stats().total==1 && frames.stats().sampled==1 && !frames.stats().anomalies);
    frames.record(9,{0xffffffc0u,0,64,2},128,192,1,true);
    CHECK(frames.anomaly(0,f) && f.lastTileRx64==1 && f.frameRx64==2 && f.drawDone64==3 && f.ackQueued64==4);
    frames.record(12,{0,31,32,1},4194241,96,1,false);
    CHECK(frames.sample(1,f) && f.lastTileRx64==0 && f.frameRx64==1 && f.drawDone64==65535 && f.ackQueued64==2);
    CHECK(frames.stats().invalid==2 && frames.stats().saturated==1 && frames.stats().anomalies==2);
    frames.reset();
    for(unsigned i=0;i<260;++i)frames.record(4*(i+1),{0,64,128,1},192,256,1,true);
    CHECK(frames.stats().sampled==260 && frames.stats().sampledOverwritten==4);
    CHECK(!frames.sample(3,f) && frames.sample(4,f) && f.frameId==20);
    CHECK(frames.sample(259,f) && f.frameId==1040 && !frames.sample(260,f));
    for(unsigned i=0;i<70;++i)frames.record(2*i+1,{i,i,i,0},i,i,0,true);
    CHECK(frames.stats().anomalies==70 && frames.stats().anomaliesOverwritten==6);
    CHECK(!frames.anomaly(5,f) && frames.anomaly(6,f) && f.frameId==13);
    frames.reset();CHECK(!frames.stats().total && !frames.sample(0,f) && !frames.anomaly(0,f));

    AckTrace acks;AckTraceRecord a;
    acks.record(4,0xfffffff0u,48,true);
    CHECK(acks.sample(0,a) && a.duration64==1 && a.status==1);
    acks.record(5,100,4194341,false);
    CHECK(acks.failure(0,a) && a.frameId==5 && a.duration64==65535 && a.status==6);
    CHECK(acks.stats().total==2 && acks.stats().sampled==1 && acks.stats().failures==1 && acks.stats().durationSaturated==1);
    acks.reset();
    for(unsigned i=0;i<260;++i)acks.record(4*(i+1),10,41,true);
    for(unsigned i=0;i<20;++i)acks.record(i,10,42,false);
    CHECK(acks.stats().sampledOverwritten==4 && acks.stats().failuresOverwritten==4);
    CHECK(!acks.sample(3,a) && acks.sample(4,a) && a.frameId==20 && !a.duration64);
    CHECK(!acks.failure(3,a) && acks.failure(4,a) && a.frameId==4 && a.duration64==1 && a.status==2);
    acks.reset();CHECK(!acks.sample(0,a) && !acks.failure(0,a) && !acks.stats().total);

    AudioGapTrace audio;AudioGapRecord gap;
    audio.record(0xfffffff0u,10);audio.record(0xfffffff0u,20);audio.record(79983,30);audio.record(159983,40);audio.record(459983,50);
    CHECK(audio.stats().messages==5 && audio.stats().bytes==150 && audio.stats().intervals==4);
    CHECK(audio.histogram(0)==1 && audio.histogram(79)==1 && audio.histogram(80)==1 && audio.histogram(255)==1);
    CHECK(audio.stats().longCount==2 && audio.gap(0,gap) && gap.atUs==159983 && gap.gapUs==80000);
    CHECK(audio.gap(1,gap) && gap.gapUs==300000 && !audio.gap(2,gap) && !audio.histogram(256));
    audio.reset();audio.record(0,1);
    for(unsigned i=1;i<=515;++i)audio.record(i*80000,1);
    CHECK(audio.stats().longCount==515 && audio.stats().overwritten==3);
    CHECK(!audio.gap(2,gap) && audio.gap(3,gap) && gap.atUs==320000 && audio.histogram(80)==515);
    audio.reset();audio.record(10,1);
    for(unsigned i=0;i<65537;++i)audio.record(10,1);
    CHECK(audio.histogram(0)==65535 && audio.stats().histogramSaturated==2);
    audio.reset();CHECK(!audio.stats().messages && !audio.histogram(0) && !audio.gap(0,gap));
    audio.record(10,1);CHECK(!audio.stats().intervals);
    static_assert(sizeof(FrameTraceRecord)==16 && sizeof(AckTraceRecord)==12 && sizeof(AudioGapRecord)==8);
    std::puts("PASS source frame/ACK/audio trace policy: literal quantization/wrap, anomaly/status, overwrite retention, gaps, histogram saturation and reset");
}
