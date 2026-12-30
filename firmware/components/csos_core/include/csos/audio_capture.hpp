#pragma once
#include "csos/audio_signal.hpp"
#include <cstddef>
namespace csos {
class AudioCapturePort {
public:
    virtual ~AudioCapturePort()=default;
    // Copies before returning; false counts a source-style dropped packet.
    virtual bool enqueue(const std::uint8_t*,std::size_t,std::uint32_t)=0;
    // True proves queued old capture disposal, not hardware/host shutdown.
    virtual bool clear()=0;
};
// Serialized block assembler. Does not enable I2S, negotiate or report Linux
// microphone readiness. Native owner supplies only current capture blocks.
class AudioCapture {
public:
    AudioCapture(AudioCapturePort& port,const AudioCodec& codec):port_(port),codec_(codec) {}
    bool begin(std::uint16_t token,std::uint16_t epoch);
    bool end();
    void block(const std::array<std::int16_t,AudioProfile::DeviceSamples*2>&,
               std::int32_t gain,std::uint32_t now);
    std::uint32_t packets() const { return packets_; }
    std::uint32_t drops() const { return drops_; }
    std::uint32_t limited() const { return limited_; }
    bool failed() const { return failed_; }
private:
    AudioCapturePort& port_;
    const AudioCodec& codec_;
    std::array<std::uint8_t,8+AudioProfile::MicrophoneSamples> packet_{};
    unsigned pending_=0;
    std::uint32_t sequence_=0,packets_=0,drops_=0,limited_=0;
    bool active_=false,failed_=false;
};
} // namespace csos
