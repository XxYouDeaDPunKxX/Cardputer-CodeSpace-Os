#include "csos/rx_audio_episode.hpp"
namespace csos {
void RxAudioEpisode::reset(){
    record_={};interval_={};ready_.store(false,std::memory_order_relaxed);skipped_.store(0,std::memory_order_relaxed);
    previousAt_=previousPoll_=0;primed_=previousPollKnown_=false;
}
void RxAudioEpisode::account(RxEpisodeTotals value){
    interval_.slotUs+=value.slotUs;interval_.queueUs+=value.queueUs;interval_.readUs+=value.readUs;interval_.idleUs+=value.idleUs;
    interval_.videoRecords+=value.videoRecords;interval_.videoBytes+=value.videoBytes;interval_.rxBytes+=value.rxBytes;
}
void RxAudioEpisode::audio(std::uint32_t at,std::uint32_t poll,bool known){
    if(primed_ && at-previousAt_>=80000u) {
        if(!ready_.load(std::memory_order_acquire)) {
            const bool valid=known && previousPollKnown_;
            record_={at,at-previousAt_,interval_,valid?poll-previousPoll_:0,valid};
            ready_.store(true,std::memory_order_release);
        }else skipped_.fetch_add(1,std::memory_order_relaxed);
    }
    previousAt_=at;previousPoll_=poll;previousPollKnown_=known;primed_=true;interval_={};
}
bool RxAudioEpisode::take(RxEpisodeRecord& out){
    out={};if(!ready_.load(std::memory_order_acquire))return false;
    out=record_;ready_.store(false,std::memory_order_release);return true;
}
} // namespace csos
