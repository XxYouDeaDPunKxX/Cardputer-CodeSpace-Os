#pragma once
#include "csos/audio_signal.hpp"
namespace csos {
using AudioBlock=std::array<std::int16_t,AudioProfile::DeviceSamples*2>;
// One serialized native audio worker owns all calls, apart from the driver's
// overflow counter callback. No session negotiation or Linux readiness here.
class AudioDevice {
public:
    virtual ~AudioDevice()=default;
    virtual bool initialize()=0;
    virtual bool capture(bool)=0;
    virtual bool write(const AudioBlock&)=0;
    virtual bool read(AudioBlock&)=0;
    virtual bool close()=0;
    virtual std::uint32_t overflows() const=0;
};
AudioDevice& audioDevice();
} // namespace csos
