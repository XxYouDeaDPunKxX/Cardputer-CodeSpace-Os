#include "csos/audio_signal.hpp"
#include "../audio/reference_codec.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); std::exit(1); } } while(false)
using namespace csos;
void hash(std::uint64_t& h,std::uint8_t b) { h=(h^b)*1099511628211ull; }
int main() {
    CHECK(sizeof(AudioCodec)==1); // No per-session tables in internal memory.
    CHECK(AudioProfile::Version==5 && AudioProfile::Rate==12000 && AudioProfile::DeviceSamples==128);
    CHECK(AudioProfile::DownlinkSamples==240 && AudioProfile::MicrophoneSamples==120 &&
        AudioProfile::PrimeSamples==960 && AudioProfile::LateSamples==1920);
    AudioCodec codec;
    reference::Codec original;
    std::uint64_t decoded=14695981039346656037ull,encoded=decoded;
    for(unsigned q=0;q<256;++q) {
        CHECK(codec.decode(q)==original.decode(q));
        const auto value=static_cast<std::uint16_t>(codec.decode(q));
        hash(decoded,value&255);hash(decoded,value>>8);
        if(q)CHECK(codec.decode(q)>=codec.decode(q-1));
    }
    for(unsigned i=0;i<2048;++i)hash(encoded,codec.encode(static_cast<std::int16_t>(int(i*32+16)-32768)));
    CHECK(decoded==0x2ad70770fd287ad4ull && encoded==0xfb398b11b05ea78dull);
    for(int sample=-32768;sample<=32767;++sample) {
        CHECK(codec.encode(sample)==original.encode(sample));
        CHECK(codec.encode(sample)==codec.encode(static_cast<std::int16_t>(((sample+32768)>>5)*32+16-32768)));
        if(sample>-32768)CHECK(codec.encode(sample)>=codec.encode(sample-1));
    }
    CHECK(codec.decode(0)==-32000 && codec.decode(255)==32000 && codec.decode(127)==-2 && codec.decode(128)==2);
    CHECK(codec.encode(-1)==125 && codec.encode(0)==130); // Source microphone bin centers, not a substituted codec.
    CHECK(audioGainQ16(-5)==65536 && audioGainQ16(0)==65536 && audioGainQ16(10)==207243 && audioGainQ16(20)==655360 && audioGainQ16(99)==655360);
    std::uint32_t clipped=0;
    CHECK(audioMicrophone(-1234,audioGainQ16(0),clipped)==-1234 && !clipped);
    CHECK(audioOutput(10000,5,audioGainQ16(0),clipped)==5000 && !clipped);
    CHECK(audioOutput(32000,0,audioGainQ16(20),clipped)==0 && !clipped);
    CHECK(audioMicrophone(32767,audioGainQ16(0),clipped)==32000 && clipped==1);
    CHECK(audioMicrophone(-32768,audioGainQ16(0),clipped)==-32000 && clipped==2);
    CHECK(audioLimit(INT64_MAX,clipped)==32000 && audioLimit(INT64_MIN,clipped)==-32000 && clipped==4);
    CHECK(audioLimit(32000,clipped)==32000 && audioLimit(-32000,clipped)==-32000 && clipped==4);
    AudioEnvelope envelope;std::uint32_t limited=0;
    CHECK(envelope.scale(32000,10,audioGainQ16(20),limited)==65536 && limited==1);
    const auto rising=envelope.scale(1,10,audioGainQ16(20),limited);
    CHECK(rising==114688 && limited==1); //65536+(655360-65536)/12.
    CHECK(envelope.scale(1,0,audioGainQ16(20),limited)==0 && limited==1);
    CHECK(envelope.scale(1,10,audioGainQ16(0),limited)==5461);
    envelope.reset();CHECK(envelope.scale(1,10,audioGainQ16(0),limited)==65536);
    std::puts("PASS exact source audio tables/profile, signed bins, true gain, limiting and envelope");
}
