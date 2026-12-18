#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
namespace csos {
constexpr std::uint32_t desktopImageLimit=8192,desktopProbeImageLimit=16384;
enum class DesktopRole : std::uint8_t { Probe=0, Desktop=1 };
enum DesktopCapability : std::uint32_t {
    DesktopJpeg=1,DesktopInput=2,DesktopTouch=4,DesktopPan=8,
    DesktopLossless=16,DesktopDuplex=32,DesktopTemperatures=64,DesktopImageAdmission=128,DesktopPackedLossless=256
};
// F metadata flags and offsets are distinct from negotiated capability bits.
enum DesktopFrameFlag : std::uint8_t {
    DesktopFrameStretched=1, DesktopFramePlaybackActive=2, DesktopFrameCursorHidden=4,
};
enum DesktopFrameField : std::size_t {
    DesktopFrameRatio=4, DesktopFrameZoom=6, DesktopFrameZoomCount=7, DesktopFrameFlags=10,
};
constexpr std::uint8_t desktopFrameCapabilityFlags(std::uint32_t capabilities) {
    return (capabilities & (DesktopTouch|DesktopPan|DesktopLossless|DesktopDuplex)) << 1;
}
constexpr auto desktopFrameDuplexFlag=desktopFrameCapabilityFlags(DesktopDuplex);
struct DesktopChallenge {
    std::array<std::uint8_t,29> bytes{};
    std::uint32_t session=0,capabilities=0;
};
using DesktopReplyPrefix=std::array<std::uint8_t,22>;
using DesktopReply=std::array<std::uint8_t,54>;
struct DesktopAcceptance {
    DesktopRole role=DesktopRole::Probe;
    std::uint16_t width=0,height=0;
    std::uint32_t capabilities=0,attempt=0;
    char name[64]{};
};
bool parseDesktopChallenge(const std::uint8_t*,std::size_t,DesktopChallenge&);
bool makeDesktopReplyPrefix(const DesktopChallenge&,DesktopRole,std::uint32_t requestedCaps,
    std::uint32_t attempt,DesktopReplyPrefix&);
bool parseDesktopAcceptance(const std::uint8_t*,std::size_t,const DesktopChallenge&,
    const DesktopReplyPrefix&,DesktopAcceptance&);
enum class DesktopRecordDirection : std::uint8_t { FromHost,ToHost };
struct DesktopRecordContext { std::uint32_t session=0,capabilities=0; };
struct DesktopRecordHeader { std::uint8_t kind=0; std::uint16_t size=0; std::uint32_t session=0; };
struct DesktopImageRecord {
    std::uint16_t x=0,y=0,width=0,height=0;
    std::uint32_t encodedBytes=0;
    bool lossless=false,packed=false;
};
bool parseDesktopRecordHeader(const std::uint8_t*,std::size_t,DesktopRecordDirection,
    DesktopRecordContext,DesktopRecordHeader&);
bool makeDesktopRecordHeader(std::uint8_t kind,std::size_t payloadSize,DesktopRecordDirection,
    DesktopRecordContext,std::array<std::uint8_t,8>&);
bool parseDesktopImageHeader(const DesktopRecordHeader&,const std::uint8_t* metadata,
    std::size_t size,DesktopRecordContext,DesktopImageRecord&);
bool validateDesktopPackedImage(const DesktopImageRecord&,const std::uint8_t*,std::size_t);
bool validateDesktopSmallRecord(const DesktopRecordHeader&,const std::uint8_t* payload,
    std::size_t size,DesktopRecordDirection,DesktopRecordContext);
} // namespace csos
