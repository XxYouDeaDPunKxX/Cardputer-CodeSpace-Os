#include "csos/desktop_receiver.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
constexpr DesktopRecordContext context{0x12345678,127};
constexpr auto Need=DesktopReceiveStatus::NeedData,Busy=DesktopReceiveStatus::Backpressure,Failed=DesktopReceiveStatus::Failed;
struct Item { char kind; std::vector<std::uint8_t> bytes; DesktopImageLease lease; };
struct Port final : DesktopReceivePort {
    std::array<std::array<std::uint8_t,8192>,2> slots{};
    std::array<unsigned,2> held{};
    std::vector<Item> items;
    unsigned nextTicket=0,discards=0,acknowledgements=0;
    bool blocked=false,failReserve=false,failPublish=false,failDiscard=false,invalidLease=false;
    DesktopTransferResult reserve(const DesktopImageRecord&,DesktopImageLease& out) override {
        out={}; if(failReserve) return DesktopTransferResult::Fault;
        for(unsigned slot=0;slot<2;++slot) if(!held[slot]) {
            held[slot]=++nextTicket;
            out={slots[slot].data(),slots[slot].size(),invalidLease?999:context.session,nextTicket,static_cast<std::uint8_t>(slot)};
            return DesktopTransferResult::Accepted;
        }
        return DesktopTransferResult::Busy;
    }
    DesktopTransferResult publishImage(const DesktopRecordHeader& head,const DesktopImageRecord& image,const DesktopImageLease& lease) override {
        if(failPublish) return DesktopTransferResult::Fault;
        if(blocked) return DesktopTransferResult::Busy;
        CHECK(lease.ticket && held[lease.slot]==lease.ticket && lease.session==context.session);
        items.push_back({char(head.kind),std::vector<std::uint8_t>(lease.bytes,lease.bytes+image.encodedBytes),lease});
        return DesktopTransferResult::Accepted;
    }
    DesktopTransferResult publishSmall(const DesktopRecordHeader& head,const std::uint8_t* bytes,std::size_t size) override {
        if(failPublish) return DesktopTransferResult::Fault;
        if(blocked) return DesktopTransferResult::Busy;
        items.push_back({char(head.kind),std::vector<std::uint8_t>(bytes,bytes+size),{}}); return DesktopTransferResult::Accepted;
    }
    bool discard(const DesktopImageLease& lease) override {
        ++discards; if(failDiscard) return false;
        CHECK(lease.slot<2 && held[lease.slot]==lease.ticket); held[lease.slot]=0; return true;
    }
    void release(unsigned index) { const auto lease=items[index].lease; CHECK(lease.ticket==held[lease.slot]); held[lease.slot]=0; }
};
// Literal source geometry and manually encoded new envelope, not production builders.
const std::vector<std::uint8_t> tile{'T',0,15,0,0x78,0x56,0x34,0x12,0,0,0,0,16,0,16,0,3,0,0,0,'a','b','c'};
const std::vector<std::uint8_t> heartbeat{'H',0,0,0,0x78,0x56,0x34,0x12};
const std::vector<std::uint8_t> frame{'F',0,11,0,0x78,0x56,0x34,0x12,1,0,0,0,200,0,0,3,1,1,0};
unsigned scenarios;
void pass(const char* name) { ++scenarios; std::printf("PASS %s\n",name); }
int main() {
    {
        Port port; DesktopReceiver receiver(context,port);
        for(std::size_t i=0;i<tile.size();++i) {
            const auto result=receiver.push(&tile[i],1,100);
            CHECK(result.consumed==1 && result.status==Need);
            CHECK(port.items.size()==(i+1==tile.size()?1u:0u));
        }
        CHECK(port.items[0].bytes==std::vector<std::uint8_t>({'a','b','c'}) && port.discards==0);
        CHECK(receiver.push(frame.data(),frame.size(),101).consumed==frame.size());
        CHECK(port.items[1].kind=='F' && port.acknowledgements==0);
        CHECK(receiver.end(102).status==DesktopReceiveStatus::Ended);
        CHECK(receiver.push(heartbeat.data(),heartbeat.size(),103).consumed==0);
        port.release(0); pass("one-byte image handoff then frame has no packet-reception ACK");
    }
    {
        Port port; DesktopReceiver receiver(context,port);
        auto bytes=tile; bytes.insert(bytes.end(),tile.begin(),tile.end()); bytes.insert(bytes.end(),tile.begin(),tile.end());
        auto result=receiver.push(bytes.data(),bytes.size(),0xfffffff0u);
        CHECK(result.status==Busy && result.consumed==2*tile.size()+20 && port.items.size()==2);
        CHECK(receiver.tick(0x20).status==Busy);
        port.release(0); CHECK(receiver.tick(0x21).status==Need);
        CHECK(receiver.push(bytes.data()+result.consumed,bytes.size()-result.consumed,0x22).consumed==3);
        CHECK(port.items.size()==3 && port.items[2].bytes==std::vector<std::uint8_t>({'a','b','c'}));
        CHECK(port.items[0].lease.ticket!=port.items[2].lease.ticket);
        receiver.cancel(); port.release(1); port.release(2);
        pass("two occupied image slots return pressure without eating next image body");
    }
    {
        Port port; DesktopReceiver receiver(context,port); port.blocked=true;
        auto bytes=heartbeat; bytes.insert(bytes.end(),frame.begin(),frame.end());
        auto result=receiver.push(bytes.data(),bytes.size(),0xfffffff0u);
        CHECK(result.status==Busy && result.consumed==8 && port.items.empty());
        CHECK(receiver.tick(0x7bf).status==Busy);
        CHECK(receiver.tick(0x7c0).fault==DesktopReceiveFault::BackpressureTimeout);
        CHECK(receiver.push(frame.data(),frame.size(),0x800).consumed==0);
        pass("full delivery queue has exact wrap-safe two-second deadline");
    }
    {
        Port port; port.held={123,124}; DesktopReceiver receiver(context,port);
        CHECK(receiver.push(tile.data(),20,0).status==Busy);
        CHECK(receiver.end(1).fault==DesktopReceiveFault::Truncated && !port.discards);
        pass("EOF while waiting for an image slot is still an incomplete image");
    }
    {
        Port port; DesktopReceiver receiver(context,port); port.blocked=true;
        CHECK(receiver.push(tile.data(),tile.size(),10).status==Busy && port.discards==0);
        CHECK(receiver.end(11).status==Busy); port.blocked=false;
        CHECK(receiver.tick(12).status==DesktopReceiveStatus::Ended && port.items.size()==1);
        CHECK(receiver.cancel().fault==DesktopReceiveFault::Cancelled && port.discards==0);
        port.release(0); pass("EOF drains a complete image while cancellation never reclaims published storage");
    }
    for(unsigned size=1;size<tile.size();++size) {
        Port port; DesktopReceiver receiver(context,port);
        CHECK(receiver.push(tile.data(),size,0).status==Need);
        CHECK(receiver.end(1).fault==DesktopReceiveFault::Truncated && port.items.empty());
        CHECK(port.discards==(size>=20?1u:0u));
    }
    pass("every partial header metadata and body EOF fails without a published tile");
    {
        Port port; DesktopReceiver receiver(context,port);
        auto bad=tile; bad[4]^=1;
        CHECK(receiver.push(bad.data(),bad.size(),0).fault==DesktopReceiveFault::Protocol && port.nextTicket==0);
        Port other; DesktopReceiver dimensions(context,other); bad=tile; bad[12]=0; bad[13]=0;
        CHECK(dimensions.push(bad.data(),bad.size(),0).fault==DesktopReceiveFault::Protocol && !other.nextTicket);
        Port sink; DesktopReceiver broken(context,sink); sink.failReserve=true;
        CHECK(broken.push(tile.data(),tile.size(),0).fault==DesktopReceiveFault::Sink);
        pass("invalid identity geometry and refused allocation fail before image publication");
    }
    {
        Port port; DesktopReceiver receiver(context,port);
        CHECK(receiver.push(tile.data(),21,0).status==Need); port.failDiscard=true;
        CHECK(receiver.cancel().fault==DesktopReceiveFault::Cleanup && port.held[0]);
        CHECK(receiver.tick(2).status==Failed && receiver.end(3).fault==DesktopReceiveFault::Cleanup);
        Port other; DesktopReceiver invalid(context,other); other.invalidLease=true;
        CHECK(invalid.push(tile.data(),tile.size(),0).fault==DesktopReceiveFault::Sink && other.discards==1);
        pass("failed cleanup retains unknown image lifetime and foreign leases fail closed");
    }
    {
        Port port; DesktopReceiver receiver(context,port); port.failPublish=true;
        CHECK(receiver.push(tile.data(),tile.size(),0).fault==DesktopReceiveFault::Sink && port.discards==1);
        Port empty; DesktopReceiver noData(context,empty);
        CHECK(noData.end(0).status==DesktopReceiveStatus::Ended);
        pass("failed image delivery returns its fill lease and empty EOF is clean");
    }
    std::printf("Desktop receiver: %u bounded stream/ownership scenarios passed.\n",scenarios);
}
