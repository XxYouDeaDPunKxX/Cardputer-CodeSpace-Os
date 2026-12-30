#include "csos/rx_audio_episode.hpp"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
int main(){
    RxAudioEpisode probe;RxEpisodeRecord row;
    CHECK(!probe.take(row));probe.account({1,2,3,4,5,6,7});probe.audio(100,50,true);CHECK(!probe.take(row));
    probe.account({9,8,7,6,5,4,3});probe.audio(80099,99,true);CHECK(!probe.take(row));
    probe.account({10,20,30,40,50,60,70});probe.account({1,2,3,4,5,6,7});probe.audio(160099,110,true);
    probe.account({99,98,97,96,95,94,93});probe.audio(240099,120,true);CHECK(probe.takeSkipped()==1);
    CHECK(probe.take(row) && row.atUs==160099 && row.gapUs==80000 && row.pollKnown && row.pollUs==11);
    CHECK(row.totals.slotUs==11 && row.totals.queueUs==22 && row.totals.readUs==33 && row.totals.idleUs==44);
    CHECK(row.totals.videoRecords==55 && row.totals.videoBytes==66 && row.totals.rxBytes==77);
    CHECK(!probe.take(row));probe.audio(320099);CHECK(probe.take(row) && !row.pollKnown && !row.pollUs && !row.totals.rxBytes);
    probe.reset();probe.audio(0xfffffff0u,0xfffffffau,true);probe.account({7,8,9,10,11,12,13});probe.audio(79984,5,true);
    CHECK(probe.take(row) && row.gapUs==80000 && row.pollKnown && row.pollUs==11 && row.totals.rxBytes==13);
    probe.audio(159984,16,true);probe.audio(239984,27,true);probe.reset();
    CHECK(!probe.take(row) && !probe.takeSkipped());probe.audio(319984);CHECK(!probe.take(row));

    probe.reset();probe.audio(0,0,true);std::atomic<bool> done{false};
    constexpr unsigned count=60000;
    std::thread producer([&]{
        for(unsigned i=1;i<=count;++i){probe.account({i,i+1,i+2,i+3,i+4,i+5,i+6});probe.audio(i*80000u,i*11u,true);}
        done.store(true,std::memory_order_release);
    });
    unsigned copied=0,skipped=0;
    const auto consume=[&]{
        if(!probe.take(row))return false;
        const auto i=row.totals.slotUs;
        CHECK(i && i<=count && row.atUs==i*80000u && row.gapUs==80000 && row.pollKnown && row.pollUs==11);
        CHECK(row.totals.queueUs==i+1 && row.totals.readUs==i+2 && row.totals.idleUs==i+3);
        CHECK(row.totals.videoRecords==i+4 && row.totals.videoBytes==i+5 && row.totals.rxBytes==i+6);
        ++copied;return true;
    };
    while(!done.load(std::memory_order_acquire)){consume();skipped+=probe.takeSkipped();std::this_thread::yield();}
    producer.join();while(consume()){}skipped+=probe.takeSkipped();CHECK(copied+skipped==count && copied);
    static_assert(sizeof(RxAudioEpisode)<=128,"Source frozen episode remains bounded");
    std::puts("PASS source RX audio episode: frozen interval, 80ms/wrap, pending skips/reset, known/unknown poll and real SPSC coherent copies");
}
