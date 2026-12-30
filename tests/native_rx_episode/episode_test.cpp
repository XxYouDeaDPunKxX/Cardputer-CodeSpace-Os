#include "csos/rx_audio_episode_device.hpp"
#include "esp_app_trace.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
static std::uint32_t micros;static unsigned clocks,writes;static bool accept=true;static std::string output;
std::int64_t esp_timer_get_time(){++clocks;return micros;}
esp_err_t esp_apptrace_write(esp_apptrace_dest_t dest,const void* bytes,std::uint32_t size,std::uint32_t timeout){
    CHECK(dest==ESP_APPTRACE_DEST_JTAG && !timeout && size<320);++writes;output.assign(static_cast<const char*>(bytes),size);
    return accept?ESP_OK:-1;
}
int main(){
    rxEpisodeReset();micros=100;rxEpisodeAudio();
    rxEpisodeAccount({1,2,3,4,5,6,7});micros=80100;rxEpisodeAudio();
    micros=3000000;rxEpisodeService();
#if CONFIG_CSOS_RX_EPISODES
    CHECK(!writes);micros=3001000;rxEpisodeService();CHECK(writes==1);
    CHECK(output=="[RXGAP] at_us=80100 gap_us=80000 slot_sum_us=1 queue_sum_us=2 stream_read_sum_us=3 idle_sum_us=4 ws_poll_sum_us=unknown video_records=5 video_bytes=6 stream_rx_bytes=7 skipped=0\n");
    micros=4000000;rxEpisodeAudio();micros=5000000;rxEpisodeAudio();
    accept=false;micros=6002000;rxEpisodeService();CHECK(writes==2 && output.find("skipped=1\n")!=std::string::npos);
    accept=true;micros=9003000;rxEpisodeService();CHECK(writes==2); // Refused episode consumed, no log retry loop.
    rxEpisodeReset();micros=12004000;rxEpisodeService();CHECK(writes==2);
    CHECK(rxEpisodeNow()==12004000 && clocks);
#else
    CHECK(!rxEpisodeNow() && !clocks && !writes);
#endif
    std::puts("PASS optional native RX episode: source cadence, frozen/skipped copy, honest unknown poll, best-effort sink and Off zero I/O");
}
