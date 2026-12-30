#pragma once
#include "sdkconfig.h"
#include "csos/desktop_outbox.hpp"
namespace csos {
enum class DesktopAudioCommand : std::uint8_t { Playback,Capture,Volume,MicGain,OutputGain,Trace };
#if CONFIG_CSOS_MICROPHONE_TRACE
inline constexpr bool MicrophoneTraceBuild=true;
#else
inline constexpr bool MicrophoneTraceBuild=false;
#endif
enum class DesktopAudioFault : std::uint8_t { None,Memory,Task,Device,Outbox,Cleanup,Epoch };
enum class DesktopAudioClose : std::uint8_t { Released,Busy,Fault,Foreign };
struct DesktopAudioSnapshot {
    bool running=false,healthy=false,negotiated=false,playbackWanted=false,captureWanted=false;
    bool captureActive=false,hostReady=false;
#if CONFIG_CSOS_MICROPHONE_TRACE
    bool traceWanted=false,traceActive=false,traceStopping=false;
    std::uint32_t traceDrops=0;
#endif
    std::uint16_t token=0,epoch=0;
    std::uint8_t remoteState=0,error=0,volume=5,micDb=0,outputDb=10;
    DesktopAudioFault fault=DesktopAudioFault::None;
    std::uint32_t playbackDrops=0,underruns=0,captureDrops=0,capturePackets=0,overflows=0;
};
// Application starts once after actual completed F; worker exclusively owns I2S.
bool startDesktopAudio(DesktopRecordContext,DesktopOutboxToken,
    std::uint8_t volume=5,std::uint8_t micDb=0,std::uint8_t outputDb=10);
// Protocol RX only: complete validated S/a/i, copied/consumed before returning.
// Valid media before explicit start is discarded. No application image slot.
bool receiveDesktopAudio(DesktopRecordContext,const DesktopRecordHeader&,const std::uint8_t*,std::size_t);
bool requestDesktopAudio(DesktopOutboxToken,DesktopAudioCommand,int value);
// App observers must stop before finishDesktopClose permits owner disposal.
DesktopAudioSnapshot desktopAudioSnapshot(DesktopOutboxToken);
bool requestDesktopAudioStop(DesktopOutboxToken);
// Protocol owner only, after RX has stopped and application producers released.
// Busy retains a live worker. Fault retains unproven device ownership for retry.
DesktopAudioClose closeDesktopAudio(DesktopOutboxToken);
} // namespace csos
