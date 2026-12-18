#pragma once
#include <atomic>
#include <cstdint>
namespace csos {
struct RxEpisodeTotals {
    std::uint32_t slotUs=0,queueUs=0,readUs=0,idleUs=0,videoRecords=0,videoBytes=0,rxBytes=0;
};
struct RxEpisodeRecord {
    std::uint32_t atUs=0,gapUs=0;
    RxEpisodeTotals totals{};
    std::uint32_t pollUs=0;
    bool pollKnown=false;
};
// Exactly one RX producer and one audio consumer. Reset only while both stop.
// The ready release publishes an immutable copy; the consumer releases the slot
// only after copying it. A full slot keeps its original episode and counts skips.
class RxAudioEpisode {
public:
    void reset();
    void account(RxEpisodeTotals);
    void audio(std::uint32_t at,std::uint32_t cumulativePoll=0,bool pollKnown=false);
    bool take(RxEpisodeRecord&);
    std::uint32_t takeSkipped(){return skipped_.exchange(0,std::memory_order_relaxed);}
private:
    RxEpisodeRecord record_{};
    RxEpisodeTotals interval_{};
    std::atomic<bool> ready_{false};
    std::atomic<std::uint32_t> skipped_{0};
    std::uint32_t previousAt_=0,previousPoll_=0;
    bool primed_=false,previousPollKnown_=false;
};
} // namespace csos
