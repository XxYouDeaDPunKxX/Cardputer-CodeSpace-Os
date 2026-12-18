#include "csos/microphone_trace.hpp"
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
static unsigned calls;
static std::uint32_t crc(std::uint32_t previous,const std::uint8_t* bytes,std::uint32_t size){
    CHECK(!previous && bytes && size==544 && bytes[0]=='A' && bytes[3]=='6');++calls;return 0x12345678;
}
static std::uint32_t word(const MicrophoneTracePacket& p,unsigned at){return std::uint32_t(p[at])|std::uint32_t(p[at+1])<<8|std::uint32_t(p[at+2])<<16|std::uint32_t(p[at+3])<<24;}
int main(){
    std::array<std::int16_t,256> input{},output{};
    for(unsigned i=0;i<128;++i){input[2*i]=static_cast<std::int16_t>(i*257-32768);input[2*i+1]=12345;
        output[2*i]=static_cast<std::int16_t>(32767-i*257);output[2*i+1]=-12345;}
    input[0]=-32768;input[2]=-1;input[4]=0;input[6]=32767;input[8]=0x0d0a;
    MicrophoneTraceFields fields{0x04030201,0x08070605,0x0c0b0a09,0x100f0e0d,0x14131211,20,10,5};
    MicrophoneTracePacket packet;
    CHECK(encodeMicrophoneTrace(fields,input,output,crc,packet) && calls==1 && packet.size()==548);
    CHECK(packet[0]=='A' && packet[1]=='U' && packet[2]=='D' && packet[3]=='6');
    CHECK(word(packet,4)==fields.sequence && word(packet,8)==fields.capture && word(packet,12)==fields.rxSample);
    CHECK(word(packet,16)==fields.txSample && word(packet,20)==fields.milliseconds);
    CHECK(packet[24]==128 && !packet[25] && !packet[26] && !packet[27]);
    CHECK(packet[28]==20 && packet[29]==10 && packet[30]==5 && !packet[31]);
    for(unsigned i=0;i<128;++i){const auto raw=static_cast<std::uint16_t>(input[2*i]),ref=static_cast<std::uint16_t>(output[2*i]);
        CHECK(packet[32+2*i]==std::uint8_t(raw) && packet[33+2*i]==std::uint8_t(raw>>8));
        CHECK(packet[288+2*i]==std::uint8_t(ref) && packet[289+2*i]==std::uint8_t(ref>>8));}
    CHECK(word(packet,544)==0x12345678 && packet[40]==0x0a && packet[41]==0x0d);
    input.fill(0);output.fill(0);CHECK(packet[32]==0 && packet[33]==128 && packet[288]==255 && packet[289]==127);
    fields.sequence=fields.capture=fields.rxSample=fields.txSample=fields.milliseconds=0xffffffffu;
    CHECK(encodeMicrophoneTrace(fields,input,output,crc,packet) && word(packet,4)==0xffffffffu && word(packet,20)==0xffffffffu);
    const auto encoded=packet;
    CHECK(!encodeMicrophoneTrace(fields,input,output,nullptr,packet) && calls==2);
    CHECK(std::all_of(packet.begin(),packet.end(),[](auto byte){return !byte;}));
    packMicrophoneTrace(fields,input,output,packet);
    CHECK(calls==2 && !word(packet,544));
    CHECK(std::equal(packet.begin(),packet.begin()+544,encoded.begin()));
    input.fill(321);output.fill(-123);
    CHECK(finishMicrophoneTrace(packet,crc) && calls==3 && packet==encoded);
    CHECK(!finishMicrophoneTrace(packet,nullptr) && calls==3);
    CHECK(std::all_of(packet.begin(),packet.end(),[](auto byte){return !byte;}));
    static_assert(sizeof(MicrophoneTracePacket)==548,"Source AUD6 fixed record, no packed C++ ABI");
    std::puts("PASS source AUD6 packet: literal little-endian fields, raw/reference first channels, signed extremes/newlines/copies and checksum boundary");
}
