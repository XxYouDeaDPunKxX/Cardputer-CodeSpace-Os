#include "csos/audio_playback.hpp"
#include <array>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); std::exit(1); } } while(false)
using namespace csos;
int main() {
    AudioCodec codec;AudioPlayback p;
    {
        AudioPlayback burst;
        std::array<std::uint8_t,2400> input{};
        // The newest160ms contain80ms positive then80ms negative samples.
        std::fill(input.begin()+480,input.begin()+1440,255);
        std::array<std::int16_t,256> samples{};
        CHECK(burst.receive(input.data(),input.size()));
        CHECK(burst.render(codec,10,65536,samples));
        CHECK(burst.queued()==AudioProfile::LateSamples-AudioProfile::DeviceSamples);
        CHECK(samples[0]>0);
        // Consume a128ms delivery gap without unnecessarily re-priming.
        for(unsigned i=0;i<12;++i)CHECK(burst.render(codec,10,65536,samples));
        CHECK(!burst.underruns() && samples[0]<0 && burst.drops()==1);
    }
    std::array<std::uint8_t,240> packet{};packet.fill(255);
    std::array<std::int16_t,256> out{};
    CHECK(!p.render(codec,10,65536,out) && !p.underruns());
    CHECK(p.receive(packet.data(),240));CHECK(!p.render(codec,10,65536,out) && p.queued()==240);
    CHECK(p.receive(packet.data(),240) && p.receive(packet.data(),240));
    CHECK(!p.render(codec,10,65536,out) && p.queued()==720);
    CHECK(p.receive(packet.data(),240));CHECK(p.render(codec,10,65536,out) && p.queued()==832);
    for(auto sample:out)CHECK(sample==32000);
    for(unsigned i=0;i<6;++i)CHECK(p.render(codec,5,65536,out));
    CHECK(p.queued()==64 && !p.render(codec,10,65536,out) && p.underruns()==1);
    for(auto sample:out)CHECK(!sample);
    CHECK(!p.render(codec,10,65536,out) && p.underruns()==1);
    p.enabled(false);CHECK(!p.queued() && !p.receive(packet.data(),240));
    p.enabled(true);packet.fill(0);
    for(unsigned i=0;i<4;++i)CHECK(p.receive(packet.data(),240));
    CHECK(p.render(codec,10,65536,out));
    // Source envelope persists across mute:32768→35498→38001→40295,
    // then -32000*40295/65536 truncates toward zero.
    for(auto sample:out)CHECK(sample== -19675);
    AudioPlayback late;std::array<std::uint8_t,1920> old{};old.fill(0);
    CHECK(late.receive(old.data(),old.size()));CHECK(late.render(codec,10,65536,out) && !late.drops() && late.queued()==1792);
    CHECK(late.receive(packet.data(),240)); //2032: discard only112 to retain the newest1920.
    CHECK(late.render(codec,10,65536,out) && late.drops()==1 && late.queued()==1792);
    AudioPlayback newest;
    CHECK(newest.receive(old.data(),old.size()));packet.fill(255);
    for(unsigned i=0;i<4;++i)CHECK(newest.receive(packet.data(),240));
    CHECK(newest.render(codec,10,65536,out) && newest.drops()==1 && newest.queued()==1792);
    for(auto sample:out)CHECK(sample<0);
    for(unsigned i=0;i<8;++i)CHECK(newest.render(codec,10,65536,out));
    for(auto sample:out)CHECK(sample==32000);
    AudioPlayback full;std::array<std::uint8_t,4095> maximum{};
    CHECK(full.receive(maximum.data(),maximum.size()));
    CHECK(!full.receive(packet.data(),1) && full.drops()==1 && full.queued()==4095);
    CHECK(!full.receive(nullptr,1) && !full.receive(packet.data(),4096) && full.drops()==1);
    full.enabled(false);CHECK(!full.render(codec,10,65536,out));for(auto sample:out)CHECK(!sample);
    AudioPlayback levels;packet.fill(255);
    for(unsigned i=0;i<4;++i)CHECK(levels.receive(packet.data(),240));
    CHECK(levels.render(codec,10,655360,out) && levels.limited()==1);
    for(auto sample:out)CHECK(sample==32000);
    CHECK(levels.render(codec,0,655360,out));for(auto sample:out)CHECK(!sample);
    // Repeated producer/consumer wrapping preserves bounded capacity and stereo.
    for(unsigned i=0;i<200;++i) {
        levels.receive(packet.data(),240);levels.render(codec,5,65536,out);
        CHECK(levels.queued()<=4095);for(unsigned n=0;n<128;++n)CHECK(out[2*n]==out[2*n+1]);
    }
    std::puts("PASS source playback prime/late trimming/stereo/underflow/overflow/disable/levels/wrapping");
}
