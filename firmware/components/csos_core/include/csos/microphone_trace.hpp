#pragma once
#include "csos/audio_signal.hpp"
#include <cstddef>
namespace csos {
using MicrophoneTracePacket=std::array<std::uint8_t,548>;
struct MicrophoneTraceFields {
    std::uint32_t sequence=0,capture=0,rxSample=0,txSample=0,milliseconds=0;
    std::uint8_t micDb=0,outDb=0,volume=0;
};
// Matches the pinned SDK esp_rom_crc32_le, keeping the packet owner SDK-free.
using MicrophoneTraceCrc=std::uint32_t(*)(std::uint32_t,const std::uint8_t*,std::uint32_t);
// Producer copies a complete queue record without CRC work or retained blocks.
void packMicrophoneTrace(MicrophoneTraceFields,
    const std::array<std::int16_t,AudioProfile::DeviceSamples*2>& input,
    const std::array<std::int16_t,AudioProfile::DeviceSamples*2>& output,
    MicrophoneTracePacket&);
// Consumer computes the checksum immediately before output. Null clears/rejects.
bool finishMicrophoneTrace(MicrophoneTracePacket&,MicrophoneTraceCrc);
// Copy source AUD6 first-channel raw/pre-gain mic and actual rendered reference.
// No retained pointers, packed ABI, allocation or I/O. Caller supplies CRC32.
bool encodeMicrophoneTrace(MicrophoneTraceFields,
    const std::array<std::int16_t,AudioProfile::DeviceSamples*2>& input,
    const std::array<std::int16_t,AudioProfile::DeviceSamples*2>& output,
    MicrophoneTraceCrc,MicrophoneTracePacket&);
} // namespace csos
