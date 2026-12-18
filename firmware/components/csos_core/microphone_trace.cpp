#include "csos/microphone_trace.hpp"
namespace csos {
namespace {
void word(MicrophoneTracePacket& packet,unsigned at,std::uint32_t value,unsigned bytes){
    for(unsigned i=0;i<bytes;++i)packet[at+i]=static_cast<std::uint8_t>(value>>(i*8));
}
}
void packMicrophoneTrace(MicrophoneTraceFields fields,
    const std::array<std::int16_t,AudioProfile::DeviceSamples*2>& input,
    const std::array<std::int16_t,AudioProfile::DeviceSamples*2>& output,
    MicrophoneTracePacket& packet){
    static_assert(AudioProfile::DeviceSamples==128,"Executing AUD6 fixed source block");
    packet={};
    packet[0]='A';packet[1]='U';packet[2]='D';packet[3]='6';
    word(packet,4,fields.sequence,4);word(packet,8,fields.capture,4);
    word(packet,12,fields.rxSample,4);word(packet,16,fields.txSample,4);word(packet,20,fields.milliseconds,4);
    word(packet,24,128,2);packet[28]=fields.micDb;packet[29]=fields.outDb;packet[30]=fields.volume;
    for(unsigned i=0;i<128;++i){
        word(packet,32+i*2,static_cast<std::uint16_t>(input[i*2]),2);
        word(packet,288+i*2,static_cast<std::uint16_t>(output[i*2]),2);
    }
}
bool finishMicrophoneTrace(MicrophoneTracePacket& packet,MicrophoneTraceCrc checksum){
    if(!checksum){packet={};return false;}
    word(packet,544,checksum(0,packet.data(),544),4);return true;
}
bool encodeMicrophoneTrace(MicrophoneTraceFields fields,
    const std::array<std::int16_t,AudioProfile::DeviceSamples*2>& input,
    const std::array<std::int16_t,AudioProfile::DeviceSamples*2>& output,
    MicrophoneTraceCrc checksum,MicrophoneTracePacket& packet){
    packMicrophoneTrace(fields,input,output,packet);
    return finishMicrophoneTrace(packet,checksum);
}
} // namespace csos
