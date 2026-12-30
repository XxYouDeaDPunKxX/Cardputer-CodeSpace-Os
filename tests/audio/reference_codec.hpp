#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace csos::reference {
// Original version5 codec, retained as the table-generation oracle. This is
// PC/test code only; preserve its float operations, rounding and signed bins.
class Codec {
public:
    Codec() {
        for(int q=0;q<256;++q) {
            const float y=q/127.5f-1;
            decode_[q]=static_cast<std::int16_t>(std::copysign((std::pow(256.f,std::fabs(y))-1)/255,y)*32000);
        }
        for(int i=0;i<2048;++i) {
            const float x=(i*32+16-32768)/32000.f;
            const auto q=std::lround((std::copysign(std::log1p(255*std::fabs(x))/std::log(256.f),x)+1)*127.5f);
            encode_[i]=static_cast<std::uint8_t>(std::clamp(q,0l,255l));
        }
    }
    std::int16_t decode(std::uint8_t value) const {return decode_[value];}
    std::uint8_t encode(std::int16_t sample) const {return encode_[(int(sample)+32768)>>5];}
private:
    std::array<std::int16_t,256> decode_{};
    std::array<std::uint8_t,2048> encode_{};
};
}
