#include "csos/audio_playback.hpp"
#include <algorithm>
#include <cstdlib>
namespace csos {
bool AudioPlayback::receive(const std::uint8_t* bytes,std::size_t size) {
    if(!enabled_ || (size && !bytes) || size>Ring-1) return false;
    if(size>Ring-1-count_) { ++drops_; return false; }
    for(unsigned i=0;i<size;++i) ring_[(head_+i)&(Ring-1)]=bytes[i];
    head_=(head_+size)&(Ring-1);count_+=size;return true;
}
void AudioPlayback::enabled(bool enabled) {
    enabled_=enabled;
    if(!enabled) { head_=tail_=count_=0;primed_=false; }
}
bool AudioPlayback::render(const AudioCodec& codec,int volume,std::int32_t gain,
    std::array<std::int16_t,AudioProfile::DeviceSamples*2>& out) {
    constexpr auto block=AudioProfile::DeviceSamples;
    if(count_>AudioProfile::LateSamples) {
        tail_=(head_+Ring-AudioProfile::LateSamples)&(Ring-1);
        count_=AudioProfile::LateSamples;++drops_;
    }
    if(!primed_ && count_>=AudioProfile::PrimeSamples) primed_=true;
    const bool play=enabled_ && primed_ && count_>=block;
    if(primed_ && count_<block) {primed_=false;++underruns_;}
    int peak=1;
    for(unsigned i=0;play && i<block;++i)
        peak=std::max(peak,std::abs(int(codec.decode(ring_[(tail_+i)&(Ring-1)]))));
    const auto scale=envelope_.scale(peak,volume,gain,limited_);
    std::uint32_t clipped=0;
    for(unsigned i=0;i<block;++i) {
        const auto sample=audioOutput(play?codec.decode(ring_[(tail_+i)&(Ring-1)]):0,10,scale,clipped);
        out[2*i]=out[2*i+1]=sample;
    }
    if(play) { tail_=(tail_+block)&(Ring-1);count_-=block; }
    return play;
}
} // namespace csos
