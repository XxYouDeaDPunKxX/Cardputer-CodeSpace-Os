#include "csos/rx_audio_episode_device.hpp"
#if CONFIG_CSOS_RX_EPISODES
#include "esp_app_trace.h"
#include "esp_timer.h"
#include <cstdio>
namespace csos {
namespace {
RxAudioEpisode episode;
std::uint32_t servicedAt=0;
}
std::uint32_t rxEpisodeNow(){return static_cast<std::uint32_t>(esp_timer_get_time());}
void rxEpisodeReset(){episode.reset();servicedAt=0;}
void rxEpisodeAccount(RxEpisodeTotals value){episode.account(value);}
void rxEpisodeAudio(){episode.audio(rxEpisodeNow());}
void rxEpisodeService(){
    const auto now=static_cast<std::uint32_t>(esp_timer_get_time()/1000);
    if(now-servicedAt<=3000u)return;
    servicedAt=now;RxEpisodeRecord row;if(!episode.take(row))return;
    const auto skipped=episode.takeSkipped();
    char line[320];
    const auto size=std::snprintf(line,sizeof line,
        "[RXGAP] at_us=%lu gap_us=%lu slot_sum_us=%lu queue_sum_us=%lu stream_read_sum_us=%lu idle_sum_us=%lu ws_poll_sum_us=unknown video_records=%lu video_bytes=%lu stream_rx_bytes=%lu skipped=%lu\n",
        static_cast<unsigned long>(row.atUs),static_cast<unsigned long>(row.gapUs),static_cast<unsigned long>(row.totals.slotUs),
        static_cast<unsigned long>(row.totals.queueUs),static_cast<unsigned long>(row.totals.readUs),static_cast<unsigned long>(row.totals.idleUs),
        static_cast<unsigned long>(row.totals.videoRecords),static_cast<unsigned long>(row.totals.videoBytes),
        static_cast<unsigned long>(row.totals.rxBytes),static_cast<unsigned long>(skipped));
    if(size>0 && std::size_t(size)<sizeof line)esp_apptrace_write(ESP_APPTRACE_DEST_JTAG,line,size,0);
}
} // namespace csos
#endif
