#pragma once
#include "csos/desktop_session.hpp"
#include "csos/desktop_frame.hpp"
#include <array>
namespace csos {
enum class PresentationPhase : std::uint8_t { Idle, Clearing, Active, Closing, Released };
enum class PresentationFault : std::uint8_t { None, Memory, Display, Image, Cleanup, Light, Input };
struct PresentationOptions {
    bool touch=false;
};
struct PresentationJob {
    SessionToken token{};
    DesktopRecordContext context{};
    DesktopOutboxToken outbox{};
    PresentationOptions options{};
    // Caller-owned internal DMA storage,16-byte aligned. Lend after the local
    // presenter is suspended; do not reuse until this generation is Released.
    DesktopBandStorage borrowedBand{};
};
struct PresentationSnapshot {
    SessionToken token{};
    PresentationPhase phase=PresentationPhase::Idle;
    PresentationFault fault=PresentationFault::None;
    DesktopPresentationFault detail=DesktopPresentationFault::None;
    bool lossless=false,imageLossless=false;
    std::uint32_t frames=0,frame=0,touchSequence=0,touchFrame=0,touchAt=0;
    int stackFreeBytes=-1;
    RawTouch touch{};
    DisplayResult touchResult=DisplayResult::Busy;
    std::array<std::uint8_t,11> frameInfo{};
};
// App-task mailbox. start only after local presenter suspend/fence succeeds.
// Released means lease/DMA/storage release; it is not the protocol close ACK.
bool startDesktopPresentation(const PresentationJob&);
PresentationSnapshot desktopPresentationSnapshot(SessionToken);
bool configureDesktopPresentation(SessionToken,PresentationOptions);
bool stopDesktopPresentation(SessionToken);
} // namespace csos
