#pragma once
#include "csos/audio_signal.hpp"
#include <cstddef>
namespace csos {
// Serialized audio-owner processor. No I/O, allocation, task or hidden lock.
class AudioPlayback {
public:
    bool receive(const std::uint8_t*,std::size_t);
    void enabled(bool);
    bool render(const AudioCodec&,int volume,std::int32_t gain,
                std::array<std::int16_t,AudioProfile::DeviceSamples*2>&);
    unsigned queued() const { return count_; }
    std::uint32_t drops() const { return drops_; }
    std::uint32_t underruns() const { return underruns_; }
    std::uint32_t limited() const { return limited_; }
private:
    static constexpr unsigned Ring=4096;
    std::array<std::uint8_t,Ring> ring_{};
    unsigned head_=0,tail_=0,count_=0;
    bool enabled_=true,primed_=false;
    AudioEnvelope envelope_;
    std::uint32_t drops_=0,underruns_=0,limited_=0;
};
} // namespace csos
