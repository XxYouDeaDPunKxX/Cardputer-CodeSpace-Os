#pragma once
#include <array>
#include <cstdint>
namespace csos {
namespace AudioProfile {
constexpr std::uint8_t Version=5;
constexpr unsigned Rate=12000,DeviceSamples=128;
constexpr unsigned DownlinkSamples=Rate/50,MicrophoneSamples=Rate/100;
constexpr unsigned PrimeSamples=Rate*80/1000,LateSamples=Rate*160/1000;
}
std::int32_t audioGainQ16(int db);
std::int16_t audioLimit(std::int64_t sample,std::uint32_t& clipped);
std::int16_t audioOutput(int sample,int volume,std::int32_t gain,std::uint32_t& clipped);
std::int16_t audioMicrophone(std::int16_t sample,std::int32_t gain,std::uint32_t& clipped);
// Source playback block envelope: peak>=1, volume0..10, gain from audioGainQ16.
class AudioEnvelope {
public:
    std::int32_t scale(int peak,int volume,std::int32_t gain,std::uint32_t& limited);
    void reset() { value_=65536; }
private:
    std::int32_t value_=65536;
};
// Immutable source tables; no per-owner table storage or per-sample logarithms.
// Preserve the source's native float/truncation and32-sample microphone bins.
namespace detail {
extern const std::array<std::int16_t,256> audioDecode;
extern const std::array<std::uint8_t,2048> audioEncode;
}
class AudioCodec {
public:
    AudioCodec() = default;
    std::int16_t decode(std::uint8_t value) const { return detail::audioDecode[value]; }
    std::uint8_t encode(std::int16_t sample) const { return detail::audioEncode[(int(sample)+32768)>>5]; }
};
} // namespace csos
