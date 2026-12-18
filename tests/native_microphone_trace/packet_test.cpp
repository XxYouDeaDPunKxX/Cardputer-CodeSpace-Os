#include "csos/microphone_trace.hpp"
#include "esp_rom_crc.h"
#include <cstdio>
#include <cstdlib>
using namespace csos;
int main(int argc,char** argv){
    if(argc!=2)return 2;
    auto* file=std::fopen(argv[1],"wb");if(!file)return 3;
    for(unsigned fixture=0;fixture<12;++fixture){
        std::array<std::int16_t,256> input{},output{};
        for(unsigned i=0;i<256;++i){input[i]=static_cast<std::int16_t>((i*257+fixture*4093)&65535u);
            output[i]=static_cast<std::int16_t>((65535u-i*251+fixture*73)&65535u);}
        const auto n=fixture==11?0xffffffffu:fixture*0x01020304u;
        MicrophoneTraceFields fields{n,n^0x1234abcd,n+3,n+7,n+11,std::uint8_t(fixture),std::uint8_t(fixture+1),std::uint8_t(fixture%11)};
        MicrophoneTracePacket packet;
        bool encoded;
        if(fixture%2){
            packMicrophoneTrace(fields,input,output,packet);
            encoded=finishMicrophoneTrace(packet,esp_rom_crc32_le);
        }else encoded=encodeMicrophoneTrace(fields,input,output,esp_rom_crc32_le,packet);
        if(!encoded ||
            std::fwrite(packet.data(),1,packet.size(),file)!=packet.size()){std::fclose(file);return 4;}
    }
    return std::fclose(file)?5:0;
}
