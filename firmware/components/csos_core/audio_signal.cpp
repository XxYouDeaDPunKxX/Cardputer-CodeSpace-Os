#include "csos/audio_signal.hpp"
#include <algorithm>
#include <cmath>
namespace csos {
std::int32_t audioGainQ16(int db) {
    return std::lround(65536*std::pow(10.f,std::clamp(db,0,20)/20.f));
}
std::int16_t audioLimit(std::int64_t sample,std::uint32_t& clipped) {
    if(sample>32000) { ++clipped; return 32000; }
    if(sample< -32000) { ++clipped; return -32000; }
    return static_cast<std::int16_t>(sample);
}
std::int16_t audioOutput(int sample,int volume,std::int32_t gain,std::uint32_t& clipped) {
    return audioLimit(std::int64_t(sample)*volume*gain/(10*65536),clipped);
}
std::int16_t audioMicrophone(std::int16_t sample,std::int32_t gain,std::uint32_t& clipped) {
    return audioLimit(std::int64_t(sample)*gain/65536,clipped);
}
std::int32_t AudioEnvelope::scale(int peak,int volume,std::int32_t gain,std::uint32_t& limited) {
    const auto requested=static_cast<std::int32_t>(std::int64_t(gain)*volume/10);
    // Limit boosted peaks before master attenuation; otherwise loud blocks
    // collapse different nonzero volume settings onto the same ceiling.
    const auto safeGain=std::min(gain,static_cast<std::int32_t>(std::int64_t(32000)*65536/std::max(peak,1)));
    const auto target=static_cast<std::int32_t>(std::int64_t(safeGain)*volume/10);
    if(target<requested) ++limited;
    value_=target<value_?target:std::min(target,value_+std::max<std::int32_t>(1,(target-value_)/12));
    return value_;
}
namespace detail {
#include "audio_tables.inc"
}
} // namespace csos
