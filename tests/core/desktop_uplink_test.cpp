#include "csos/desktop_uplink.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
constexpr DesktopRecordContext context{0x12345678,127};
DesktopUplinkResult send(DesktopUplink& queue,char kind,const std::uint8_t* bytes,std::size_t size,std::uint32_t at=0) {
    return queue.enqueue({static_cast<std::uint8_t>(kind),static_cast<std::uint16_t>(size),context.session},bytes,size,at);
}
unsigned scenarios;
void pass(const char* name) { ++scenarios; std::printf("PASS %s\n",name); }
int main() {
    std::array<std::uint8_t,DesktopUplink::MaxBatchBytes> batch{};
    const std::uint8_t ack[]{1,0,0,0},motion[]{1,0,2,0},off[]{0};
    {
        DesktopUplink queue(context);const std::uint8_t on[]{1};
        CHECK(send(queue,'U',on,1)==DesktopUplinkResult::Queued && send(queue,'U',off,1)==DesktopUplinkResult::Queued);
        CHECK(queue.batch(batch.data(),batch.size(),0)==18 && batch[0]=='U' && batch[8]==1 && batch[9]=='U' && batch[17]==0);
        const std::uint8_t start[]{1,0,1,0,1},stop[]{1,0,1,0,0},next[]{1,0,2,0,1};
        CHECK(send(queue,'u',start,5)==DesktopUplinkResult::Queued && send(queue,'u',stop,5)==DesktopUplinkResult::Queued && send(queue,'u',next,5)==DesktopUplinkResult::Queued);
        CHECK(queue.batch(batch.data(),batch.size(),0)==39 && batch[12]==1 && batch[23]==1 && batch[25]==0 && batch[36]==2 && batch[38]==1);
        pass("queued playback on/off and capture stop/new epoch preserve the requested final state");
    }
    {
        for(unsigned head=0;head<16;++head) {
            DesktopUplink queue(context);const std::uint8_t on[]{1},start[]{1,0,1,0,1},second[]{2,0,0,0};
            for(unsigned n=0;n<head;++n)CHECK(send(queue,'A',ack,4)==DesktopUplinkResult::Queued);
            CHECK(queue.batch(batch.data(),batch.size(),0)==head*12);
            CHECK(send(queue,'A',ack,4)==DesktopUplinkResult::Queued);
            CHECK(send(queue,'U',on,1)==DesktopUplinkResult::Queued);
            CHECK(send(queue,'P',nullptr,0)==DesktopUplinkResult::Queued);
            CHECK(send(queue,'u',start,5)==DesktopUplinkResult::Queued);
            CHECK(send(queue,'U',off,1)==DesktopUplinkResult::Queued);
            CHECK(send(queue,'A',second,4)==DesktopUplinkResult::Queued);
            CHECK(queue.batch(batch.data(),batch.size(),0)==63);
            CHECK(batch[0]=='U' && batch[8]==1 && batch[9]=='u' && batch[22]=='U' && !batch[30]);
            CHECK(batch[31]=='A' && batch[39]==1 && batch[43]=='P' && batch[51]=='A' && batch[59]==2);
        }
        pass("stable audio priority and ordinary FIFO work at all16 circular control heads");
    }
    {
        DesktopUplink queue(context); std::uint8_t key[]{1,'a'};
        CHECK(send(queue,'K',key,2)==DesktopUplinkResult::Queued); key[1]='z';
        CHECK(send(queue,'A',ack,4)==DesktopUplinkResult::Queued);
        CHECK(queue.batch(batch.data(),batch.size(),0)==22);
        const std::uint8_t expected[]{'K',0,2,0,0x78,0x56,0x34,0x12,1,'a','A',0,4,0,0x78,0x56,0x34,0x12,1,0,0,0};
        CHECK(!std::memcmp(batch.data(),expected,sizeof expected) && !queue.batch(batch.data(),batch.size(),0));
        pass("literal paired headers and copied key/ACK payload preserve FIFO without borrowed storage");
    }
    {
        DesktopUplink queue(context);
        for(unsigned i=0;i<12;++i) CHECK(send(queue,'M',motion,4)==DesktopUplinkResult::Queued);
        CHECK(send(queue,'M',motion,4)==DesktopUplinkResult::Busy && !queue.failed());
        for(unsigned i=0;i<4;++i) CHECK(send(queue,'A',ack,4)==DesktopUplinkResult::Queued);
        CHECK(queue.batch(batch.data(),batch.size(),0)==16*12 && !queue.failed());
        pass("continuous movement leaves four ordered slots for essential ACK and release records");
    }
    {
        DesktopUplink queue(context);
        for(unsigned i=0;i<16;++i) CHECK(send(queue,'A',ack,4)==DesktopUplinkResult::Queued);
        CHECK(send(queue,'A',ack,4)==DesktopUplinkResult::Fault && queue.failed());
        CHECK(!queue.batch(batch.data(),batch.size(),0) && send(queue,'P',nullptr,0)==DesktopUplinkResult::Fault);
        pass("essential FIFO overflow faults the attempt instead of dropping a transition invisibly");
    }
    {
        DesktopUplink queue(context); const std::uint8_t start[]{1,0,2,0,1};
        CHECK(send(queue,'A',ack,4)==DesktopUplinkResult::Queued);
        CHECK(send(queue,'U',off,1)==DesktopUplinkResult::Queued);
        CHECK(send(queue,'u',start,5)==DesktopUplinkResult::Queued);
        CHECK(queue.batch(batch.data(),batch.size(),0)==34 && batch[0]=='U' && batch[9]=='u' && batch[22]=='A');
        for(unsigned i=0;i<16;++i) CHECK(send(queue,'A',ack,4)==DesktopUplinkResult::Queued);
        CHECK(send(queue,'U',off,1)==DesktopUplinkResult::Busy && !queue.failed());
        CHECK(queue.batch(batch.data(),batch.size(),0)==192);
        CHECK(send(queue,'U',off,1)==DesktopUplinkResult::Queued);
        pass("audio control keeps stable priority and retriable pressure without fatal input loss");
    }
    {
        DesktopUplink queue(context); std::array<std::uint8_t,128> mic{}; mic[0]=1; mic[2]=2;
        for(unsigned i=0;i<4;++i) { mic[4]=i; CHECK(send(queue,'m',mic.data(),mic.size(),0)==DesktopUplinkResult::Queued); }
        CHECK(send(queue,'m',mic.data(),mic.size(),0)==DesktopUplinkResult::Busy);
        CHECK(queue.batch(batch.data(),batch.size(),0)==272 && batch[12]==0 && batch[148]==1);
        CHECK(queue.batch(batch.data(),batch.size(),0)==272 && batch[12]==2 && batch[148]==3);
        CHECK(!queue.batch(batch.data(),batch.size(),0));
        pass("four copied microphone packets recover on successive turns with at most two per batch");
    }
    {
        DesktopUplink queue(context); std::array<std::uint8_t,128> mic{}; mic[0]=1; mic[2]=2;
        CHECK(send(queue,'m',mic.data(),mic.size(),97)==DesktopUplinkResult::Queued);
        CHECK(!queue.batch(batch.data(),batch.size(),116));
        CHECK(queue.batch(batch.data(),batch.size(),117)==136);
        CHECK(send(queue,'m',mic.data(),mic.size(),1000)==DesktopUplinkResult::Queued);
        mic[4]=1;CHECK(send(queue,'m',mic.data(),mic.size(),1001)==DesktopUplinkResult::Queued);
        mic[4]=2;CHECK(send(queue,'m',mic.data(),mic.size(),1001)==DesktopUplinkResult::Queued);
        CHECK(send(queue,'A',ack,4)==DesktopUplinkResult::Queued);
        CHECK(queue.batch(batch.data(),batch.size(),1001)==12+272 && batch[0]=='A' && batch[12]=='m');
        CHECK(!queue.batch(batch.data(),batch.size(),1020));
        CHECK(queue.batch(batch.data(),batch.size(),1021)==136 && batch[12]==2);
        DesktopUplink wrapped(context);
        CHECK(send(wrapped,'m',mic.data(),mic.size(),0xfffffff0u)==DesktopUplinkResult::Queued);
        CHECK(!wrapped.batch(batch.data(),batch.size(),3));
        CHECK(wrapped.batch(batch.data(),batch.size(),4)==136);
        pass("singleton deadline uses its own age including rollover and control-first pair draining");
    }
    {
        DesktopUplink queue(context);std::array<std::uint8_t,128> mic{};mic[0]=mic[2]=1;
        for(unsigned i=0;i<4;++i){mic[4]=i;CHECK(send(queue,'m',mic.data(),mic.size(),i<2?0:130)==DesktopUplinkResult::Queued);}
        CHECK(!queue.batch(batch.data(),batch.size(),130));
        CHECK(queue.batch(batch.data(),batch.size(),130)==272 && batch[12]==2 && batch[148]==3);
        pass("stale disposal stays bounded and does not replay expired audio before fresh pairs");
    }
    {
        DesktopUplink queue(context); std::array<std::uint8_t,128> mic{}; mic[0]=1; mic[2]=2;
        CHECK(send(queue,'m',mic.data(),mic.size(),0xfffffff0u)==DesktopUplinkResult::Queued);
        CHECK(queue.batch(batch.data(),batch.size(),0x68u)==136); // exactly120ms, not stale
        CHECK(send(queue,'m',mic.data(),mic.size(),0xfffffff0u)==DesktopUplinkResult::Queued);
        CHECK(!queue.batch(batch.data(),batch.size(),0x80u));
        CHECK(send(queue,'m',mic.data(),mic.size(),200)==DesktopUplinkResult::Queued);
        queue.clearMicrophone(); CHECK(!queue.batch(batch.data(),batch.size(),220));
        pass("microphone age uses wrap-safe elapsed time and explicit clear prevents queued replay");
    }
    {
        DesktopUplink queue(context); const DesktopRecordHeader stale{'A',4,context.session+1};
        CHECK(queue.enqueue(stale,ack,4,0)==DesktopUplinkResult::Invalid);
        CHECK(send(queue,'A',ack,3)==DesktopUplinkResult::Invalid);
        CHECK(send(queue,'T',ack,4)==DesktopUplinkResult::Invalid);
        CHECK(send(queue,'A',nullptr,4)==DesktopUplinkResult::Invalid && !queue.failed());
        DesktopUplink basic({context.session,DesktopJpeg|DesktopInput});
        CHECK(send(basic,'U',off,1)==DesktopUplinkResult::Invalid);
        CHECK(send(queue,'A',ack,4)==DesktopUplinkResult::Queued);
        CHECK(!queue.batch(batch.data(),batch.size()-1,0) && !queue.batch(nullptr,batch.size(),0));
        CHECK(queue.batch(batch.data(),batch.size(),0)==12);
        pass("identity direction capabilities and output capacity fail before consuming queued records");
    }
    {
        DesktopUplink queue(context); std::array<std::uint8_t,128> mic{}; mic[0]=mic[2]=1;
        for(unsigned i=0;i<16;++i) CHECK(send(queue,'A',ack,4)==DesktopUplinkResult::Queued);
        for(unsigned i=0;i<4;++i) CHECK(send(queue,'m',mic.data(),mic.size(),20)==DesktopUplinkResult::Queued);
        CHECK(queue.batch(batch.data(),batch.size(),20)==192+272 && batch[192]=='m');
        pass("bounded control-first batch cannot grow with microphone backlog");
    }
    std::printf("Desktop uplink: %u source-policy and actual wire/copy scenarios passed.\n",scenarios);
}
