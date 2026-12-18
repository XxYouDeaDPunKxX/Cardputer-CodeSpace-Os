#include "csos/audio_capture.hpp"
namespace csos {
bool AudioCapture::begin(std::uint16_t token,std::uint16_t epoch) {
    if(!token || !epoch || !end()) return false;
    packet_[0]=static_cast<std::uint8_t>(token);packet_[1]=static_cast<std::uint8_t>(token>>8);
    packet_[2]=static_cast<std::uint8_t>(epoch);packet_[3]=static_cast<std::uint8_t>(epoch>>8);
    sequence_=0;active_=true;return true;
}
bool AudioCapture::end() {
    active_=false;pending_=0;failed_=!port_.clear();return !failed_;
}
void AudioCapture::block(const std::array<std::int16_t,AudioProfile::DeviceSamples*2>& stereo,
    std::int32_t gain,std::uint32_t now) {
    if(!active_) return;
    for(unsigned i=0;i<AudioProfile::DeviceSamples;++i) {
        const auto sample=audioMicrophone(stereo[2*i],gain,limited_);
        packet_[8+pending_++]=codec_.encode(sample);
        if(pending_!=AudioProfile::MicrophoneSamples) continue;
        pending_=0;
        for(unsigned b=0;b<4;++b)packet_[4+b]=static_cast<std::uint8_t>(sequence_>>(8*b));
        ++sequence_;
        if(port_.enqueue(packet_.data(),packet_.size(),now))++packets_;else ++drops_;
    }
}
} // namespace csos
