#include "csos/audio_capture.hpp"
#include "csos/desktop_uplink.hpp"
#include <array>
#include <vector>
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); std::exit(1); } } while(false)
using namespace csos;
struct Port final : AudioCapturePort {
    DesktopUplink queue{{7,DesktopJpeg|DesktopInput|DesktopDuplex}};
    bool clearOk=true;
    bool enqueue(const std::uint8_t* p,std::size_t n,std::uint32_t t) override {
        return queue.enqueue({'m',static_cast<std::uint16_t>(n),7},p,n,t)==DesktopUplinkResult::Queued;
    }
    bool clear() override { if(!clearOk)return false;queue.clearMicrophone();return true; }
    std::vector<std::array<std::uint8_t,128>> take(unsigned now) {
        std::array<std::uint8_t,1400> bytes{};const auto size=queue.batch(bytes.data(),bytes.size(),now);
        CHECK(size%136==0);std::vector<std::array<std::uint8_t,128>> packets;
        for(unsigned at=0;at<size;at+=136) {
            CHECK(bytes[at]=='m');std::array<std::uint8_t,128> packet{};
            for(unsigned i=0;i<128;++i)packet[i]=bytes[at+8+i];
            packets.push_back(packet);
        }
        return packets;
    }
};
int main() {
    AudioCodec codec;Port p;AudioCapture capture(p,codec);
    std::array<std::int16_t,256> block{};
    for(unsigned i=0;i<128;++i){block[2*i]=1000;block[2*i+1]=-30000;}
    capture.block(block,65536,0);CHECK(p.take(20).empty());
    CHECK(!capture.begin(0,1) && !capture.begin(1,0));
    CHECK(capture.begin(0x1234,0x5678));capture.block(block,65536,40);
    CHECK(p.take(40).empty() && p.take(59).empty());
    auto packets=p.take(60);CHECK(packets.size()==1 && packets[0][0]==0x34 && packets[0][1]==0x12 &&
        packets[0][2]==0x78 && packets[0][3]==0x56 && !packets[0][4]);
    for(unsigned i=8;i<128;++i)CHECK(packets[0][i]==codec.encode(1000));
    block.fill(-1000);capture.block(block,65536,60);packets=p.take(80);
    CHECK(packets.size()==1 && packets[0][4]==1);
    for(unsigned i=8;i<128;++i)CHECK(packets[0][i]==codec.encode(i<16?1000:-1000));
    for(unsigned i=0;i<13;++i){capture.block(block,65536,80+i*20);p.take(100+i*20);}
    CHECK(capture.packets()==16 && !capture.drops());
    CHECK(capture.end());CHECK(capture.begin(2,3));
    for(unsigned i=0;i<7;++i)capture.block(block,65536,400);
    CHECK(capture.drops()==3);packets=p.take(420);CHECK(packets.size()==2 && packets[0][4]==0 && packets[1][4]==1);
    // Drop advances sequence; after source queue pressure, later packet is7.
    capture.block(block,65536,440);packets=p.take(440);CHECK(packets.size()==2 && packets[0][4]==2 && packets[1][4]==3);
    packets=p.take(460);CHECK(packets.size()==1 && packets[0][4]==7);
    capture.block(block,65536,480);CHECK(capture.end());CHECK(p.take(480).empty());
    capture.block(block,65536,500);CHECK(p.take(500).empty());
    CHECK(capture.begin(2,4));block.fill(32767);capture.block(block,65536,520);packets=p.take(540);
    CHECK(packets.size()==1 && packets[0][2]==4 && !packets[0][4] && capture.limited()==128);
    for(unsigned i=8;i<128;++i)CHECK(packets[0][i]==codec.encode(32000));
    capture.block(block,65536,540);p.clearOk=false;CHECK(!capture.end() && capture.failed());
    CHECK(!capture.begin(2,5));capture.block(block,65536,560);packets=p.take(560);
    CHECK(packets.size()==1 && packets[0][2]==4 && packets[0][4]==1); // Old packet retained; no new generation emitted.
    p.clearOk=true;CHECK(capture.begin(2,5) && !capture.failed());
    // At12kHz,1125 real128-frame input blocks make exactly1200 wire packets.
    // Frequent but unaligned transport turns must not accumulate pacing drift.
    for(unsigned pollMs : {1u,3u,7u,0u}) {
        Port timed;AudioCapture stream(timed,codec);CHECK(stream.begin(7,1));
        block.fill(1000);unsigned inputBlocks=0,received=0;
        for(unsigned ms=1;ms<=12040;++ms) {
            if(inputBlocks<1125 && ms*12000u>=(inputBlocks+1)*128000u) {
                stream.block(block,65536,ms);++inputBlocks;
            }
            // 3ms turns with18ms pauses reproduce lost capacity despite an
            // adequate4-packet queue; ready pairs must use recovery turns.
            if(pollMs?ms%pollMs:(ms%3 || (ms<=12000 && (ms+26)%173<18)))continue;
            const auto sent=timed.take(ms);CHECK(sent.size()<=2);
            for(const auto& packet:sent) {
                const auto sequence=std::uint32_t(packet[4]) | std::uint32_t(packet[5])<<8
                    | std::uint32_t(packet[6])<<16 | std::uint32_t(packet[7])<<24;
                CHECK(sequence==received++);
                for(unsigned i=8;i<128;++i)CHECK(packet[i]==codec.encode(1000));
            }
        }
        std::printf("capture polling=%ums accepted=%u drops=%u received=%u\n",
            pollMs,stream.packets(),stream.drops(),received);
        CHECK(inputBlocks==1125 && stream.drops()==0 && received==1200);
    }
    std::puts("PASS source capture120/128 carry/stereo/gain and actual uplink generation/pressure/sequence/clear failures");
}
