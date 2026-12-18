#pragma once
#include "csos/desktop_protocol.hpp"
#include "csos/external_display.hpp"
namespace csos {
struct DesktopBandStorage { std::uint8_t* bytes=nullptr; std::size_t capacity=0; };
class DesktopBandPort {
public:
    virtual ~DesktopBandPort()=default;
    // Codec output fills acquired full-width bands. submit retains a band
    // until completion; acquisition must fence before returning retained bytes.
    // A failed finish forbids reuse. All methods have one presentation owner.
    virtual DesktopBandStorage acquire(PixelRegion)=0;
    virtual bool submit(PixelRegion,const std::uint8_t*,std::size_t)=0;
    virtual bool finish()=0;
};
enum class DesktopImageResult : std::uint8_t { Ok,Invalid,Decode,Output,Busy };
// Exclusive firmware-lifetime codec union, no framebuffer or JPEG heap owner.
// No ACK. Ok includes output's final completion fence.
DesktopImageResult decodeDesktopImage(const DesktopImageRecord&,const std::uint8_t*,
    std::size_t,DesktopBandPort&);
} // namespace csos
