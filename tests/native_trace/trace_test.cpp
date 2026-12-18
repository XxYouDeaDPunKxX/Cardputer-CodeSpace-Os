#include "csos/frame_trace_device.hpp"
#include "esp_app_trace.h"
#include "esp_rom_crc.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
static std::uint32_t now;
static unsigned clockReads,writes,reject;
std::int64_t esp_timer_get_time(){++clockReads;return now;}
esp_err_t esp_apptrace_write(esp_apptrace_dest_t dest,const void* bytes,std::uint32_t size,std::uint32_t timeout){
    CHECK(dest==ESP_APPTRACE_DEST_JTAG && !timeout && size<128);
    if(++writes==reject)return -1;
    CHECK(std::fwrite(bytes,1,size,stdout)==size);return ESP_OK;
}
int main(int argc,char** argv){
#ifdef _WIN32
    CHECK(_setmode(_fileno(stdout),_O_BINARY)!=-1);
#endif
    if(argc==2)reject=unsigned(std::atoi(argv[1]));
    frameTraceUiReset();frameTraceWorkerReset();
    now=292;frameTraceImageDrawn();
    now=356;frameTraceFrame(4,{100,164,228,1},true);
    const DesktopRecordContext context{123,DesktopJpeg|DesktopInput};
    std::array<std::uint8_t,12> batch{};std::array<std::uint8_t,8> header{};
    CHECK(makeDesktopRecordHeader('A',4,DesktopRecordDirection::ToHost,context,header));
    std::memcpy(batch.data(),header.data(),8);batch[8]=4;
    now=364;frameTraceBatch(context,batch.data(),batch.size(),300,true);
    batch[8]=5;now=596;frameTraceBatch(context,batch.data(),batch.size(),500,false);
    now=1000;frameTraceAudio(120);now=81000;frameTraceAudio(120);
    const bool complete=frameTraceDump();
#if CONFIG_CSOS_FRAME_TRACE
    CHECK(complete==!reject && writes==10 && clockReads==6);
    const auto* vector=reinterpret_cast<const std::uint8_t*>("123456789");
    CHECK(esp_rom_crc32_le(0,vector,9)==0xcbf43926u);
    CHECK(esp_rom_crc32_le(esp_rom_crc32_le(0,vector,4),vector+4,5)==0xcbf43926u);
#else
    CHECK(!complete && !writes && !clockReads);
#endif
}
