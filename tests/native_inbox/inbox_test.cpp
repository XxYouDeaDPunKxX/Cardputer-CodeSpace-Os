#include "csos/desktop_inbox.hpp"
#include "fake_idf.hpp"
#include "csos/rx_audio_episode_device.hpp"
#include "csos/media_telemetry_device.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <vector>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
static unsigned lockDepth=0,allocations=0,allocationCalls=0,failAllocationAt=0,queues=0;
#if CONFIG_CSOS_FRAME_TRACE || CONFIG_CSOS_RX_EPISODES || CONFIG_CSOS_MEDIA_TELEMETRY
static std::uint32_t traceMicros;
std::int64_t esp_timer_get_time(){CHECK(!lockDepth);return traceMicros;}
#endif
#if CONFIG_CSOS_MEDIA_TELEMETRY
static std::uint32_t slotPeak,queuePeak;
namespace csos {
std::uint32_t mediaNow(){CHECK(!lockDepth);return traceMicros;}
void mediaSlotWait(std::uint32_t us){slotPeak=std::max(slotPeak,us);}
void mediaQueueWait(std::uint32_t us){queuePeak=std::max(queuePeak,us);}
}
#endif
#if CONFIG_CSOS_RX_EPISODES
static RxEpisodeTotals rxTotals;
namespace csos {
std::uint32_t rxEpisodeNow(){CHECK(!lockDepth);return traceMicros;}
void rxEpisodeAccount(RxEpisodeTotals value){
    rxTotals.slotUs+=value.slotUs;rxTotals.queueUs+=value.queueUs;
    rxTotals.videoRecords+=value.videoRecords;rxTotals.videoBytes+=value.videoBytes;
}
}
#endif
static bool failQueue=false;
static TaskHandle_t task=reinterpret_cast<void*>(1);
void fakeEnter() { ++lockDepth; }
void fakeExit() { CHECK(lockDepth); --lockDepth; }
void io() { CHECK(!lockDepth); }
TaskHandle_t xTaskGetCurrentTaskHandle() { return task; }
void* heap_caps_malloc(std::size_t size,unsigned caps) {
    io(); CHECK(size==8192 && caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
    if(++allocationCalls==failAllocationAt) return nullptr;
    ++allocations; return std::malloc(size);
}
void heap_caps_free(void* data) { io(); CHECK(data && allocations); --allocations; std::free(data); }
struct Queue { unsigned count,size; std::deque<std::vector<std::uint8_t>> items; };
static void (*duringTake)()=nullptr;
QueueHandle_t xQueueCreate(unsigned count,unsigned size) { io(); CHECK(count==8 && size==sizeof(DesktopReceivedRecord)); if(failQueue) return nullptr; ++queues; return new Queue{count,size,{}}; }
void vQueueDelete(QueueHandle_t queue) { io(); CHECK(queue && queues); --queues; delete queue; }
int xQueueSend(QueueHandle_t queue,const void* bytes,TickType_t wait) {
    io(); CHECK(!wait); if(queue->items.size()==queue->count) return 0;
    const auto* data=static_cast<const std::uint8_t*>(bytes); queue->items.emplace_back(data,data+queue->size); return pdTRUE;
}
int xQueueReceive(QueueHandle_t queue,void* bytes,TickType_t wait) {
    io(); CHECK(!wait); if(duringTake) { auto hook=duringTake; duringTake=nullptr; hook(); }
    if(queue->items.empty()) return 0;
    std::memcpy(bytes,queue->items.front().data(),queue->size); queue->items.pop_front(); return pdTRUE;
}
constexpr DesktopRecordContext context{0x12345678,127};
static const std::vector<std::uint8_t> tile{'T',0,15,0,0x78,0x56,0x34,0x12,0,0,0,0,16,0,16,0,3,0,0,0,'a','b','c'};
static const std::vector<std::uint8_t> heartbeat{'H',0,0,0,0x78,0x56,0x34,0x12};
static bool take(DesktopReceivedRecord& out) { task=reinterpret_cast<void*>(2); const bool result=takeDesktopRecord(out); task=reinterpret_cast<void*>(1); return result; }
static bool release(const DesktopImageLease& lease) { task=reinterpret_cast<void*>(2); const bool result=releaseDesktopImage(lease); task=reinterpret_cast<void*>(1); return result; }
static void closed() { CHECK(closeDesktopInbox()==DesktopInboxResult::Ok && !allocations && !queues); }
static unsigned scenarios=0;
static void pass(const char* name) { ++scenarios; std::printf("PASS %s\n",name); }
int main() {
    CHECK(!openDesktopInbox({0,127}) && !allocationCalls);
    failAllocationAt=allocationCalls+1; CHECK(!openDesktopInbox(context) && !allocations && !queues);
    failAllocationAt=allocationCalls+2; CHECK(!openDesktopInbox(context) && !allocations && !queues);
    failAllocationAt=0; failQueue=true; CHECK(!openDesktopInbox(context) && !allocations && !queues); failQueue=false;
    CHECK(openDesktopInbox(context) && allocations==2 && queues==1); CHECK(!openDesktopInbox(context)); closed();
    pass("partial slot and SDK queue allocation failures leave no active inbox");
    const DesktopRecordContext admitted{context.session,255};
    CHECK(openDesktopInbox(admitted));
    DesktopImageLease unissued; DesktopImageRecord smallImage{0,0,16,16,3,false};
    CHECK(nativeDesktopReceivePort().reserve(smallImage,unissued)==DesktopTransferResult::Fault && !unissued.bytes);
    closed(); pass("unissued image cannot enter an admission-controlled inbox");
    CHECK(openDesktopInbox(admitted)); std::uint64_t grant=99;
    CHECK(prepareDesktopImageGrant(admitted,grant) && grant==2);
    task=reinterpret_cast<void*>(2);CHECK(!prepareDesktopImageGrant(admitted,grant) && !grant);task=reinterpret_cast<void*>(1);
    CHECK(!prepareDesktopImageGrant({9,255},grant) && !grant);
    CHECK(!prepareDesktopImageGrant(context,grant) && !grant);
    DesktopReceiver capacity(admitted,nativeDesktopReceivePort());
    CHECK(capacity.push(tile.data(),tile.size(),0).consumed==tile.size());
    auto losslessTile=tile;losslessTile[0]='J';
    CHECK(capacity.push(losslessTile.data(),losslessTile.size(),0).consumed==losslessTile.size());
    CHECK(nativeDesktopReceivePort().reserve(smallImage,unissued)==DesktopTransferResult::Fault);
    DesktopReceivedRecord creditedFirst,creditedSecond,creditedThird;
    CHECK(take(creditedFirst) && take(creditedSecond));
    CHECK(prepareDesktopImageGrant(admitted,grant) && grant==2);
    auto invalidReturn=creditedFirst.lease;++invalidReturn.ticket;CHECK(!release(invalidReturn));
    CHECK(prepareDesktopImageGrant(admitted,grant) && grant==2);
    CHECK(release(creditedFirst.lease) && !release(creditedFirst.lease));
    CHECK(nativeDesktopReceivePort().reserve(smallImage,unissued)==DesktopTransferResult::Fault); // Return not issued yet.
    CHECK(prepareDesktopImageGrant(admitted,grant) && grant==3);
    CHECK(capacity.push(tile.data(),tile.size(),0).consumed==tile.size());
    CHECK(take(creditedThird));
    CHECK(prepareDesktopImageGrant(admitted,grant) && grant==3);
    CHECK(closeDesktopInbox()==DesktopInboxResult::Busy);
    CHECK(!prepareDesktopImageGrant(admitted,grant) && !grant);
    CHECK(release(creditedSecond.lease) && release(creditedThird.lease));closed();
    CHECK(openDesktopInbox(admitted));CHECK(prepareDesktopImageGrant(admitted,grant) && grant==2);
    CHECK(!release(creditedThird.lease));closed();
    pass("capacity follows validated T/J lease returns, issued limits and close/session ownership only");


    CHECK(openDesktopInbox(context)); DesktopReceiver receiver(context,nativeDesktopReceivePort());
    CHECK(receiver.push(tile.data(),tile.size(),0).consumed==tile.size());
    CHECK(receiver.push(tile.data(),tile.size(),0).consumed==tile.size());
    auto blocked=receiver.push(tile.data(),tile.size(),1);
    CHECK(blocked.status==DesktopReceiveStatus::Backpressure && blocked.consumed==20);
    DesktopReceivedRecord first,second,third;
    CHECK(take(first) && take(second)); std::size_t size=999;
    task=reinterpret_cast<void*>(2); const auto* data=desktopImageBytes(first.lease,size); task=reinterpret_cast<void*>(1);
    CHECK(size==3 && data && std::memcmp(data,"abc",3)==0);
    auto stale=first.lease; ++stale.ticket; CHECK(!release(stale));
    task=reinterpret_cast<void*>(3); CHECK(!releaseDesktopImage(first.lease) && !takeDesktopRecord(third)); task=reinterpret_cast<void*>(1);
    CHECK(receiver.tick(2).status==DesktopReceiveStatus::Backpressure);
    CHECK(release(first.lease) && !release(first.lease));
    CHECK(receiver.tick(3).status==DesktopReceiveStatus::NeedData);
    CHECK(receiver.push(tile.data()+20,3,4).consumed==3 && take(third));
    CHECK(third.lease.ticket!=first.lease.ticket && !release(first.lease));
    CHECK(receiver.end(5).status==DesktopReceiveStatus::Ended);
    CHECK(closeDesktopInbox()==DesktopInboxResult::Busy && allocations==2 && queues==1);
    CHECK(!take(first)); CHECK(release(second.lease) && release(third.lease)); closed();
    pass("actual receiver and SDK inbox preserve two-slot ownership until consumer release");

    CHECK(openDesktopInbox(context)); DesktopReceiver small(context,nativeDesktopReceivePort());
    for(unsigned i=0;i<8;++i) CHECK(small.push(heartbeat.data(),heartbeat.size(),0).consumed==8);
    CHECK(small.push(heartbeat.data(),heartbeat.size(),10).status==DesktopReceiveStatus::Backpressure);
    CHECK(take(first) && first.header.kind=='H');
    CHECK(small.tick(11).status==DesktopReceiveStatus::NeedData);
    CHECK(small.cancel().fault==DesktopReceiveFault::Cancelled); closed();
    pass("SDK queue8 backpressure retains one complete receiver record and drains safely");

    CHECK(openDesktopInbox(context)); DesktopImageLease reserved;
    CHECK(nativeDesktopReceivePort().reserve({0,0,16,16,3,false},reserved)==DesktopTransferResult::Accepted);
    CHECK(nativeDesktopReceivePort().publishImage({'T',15,context.session},{0,0,17,16,3,false},reserved)==DesktopTransferResult::Fault);
    CHECK(nativeDesktopReceivePort().discard(reserved)); closed();
    CHECK(openDesktopInbox({context.session,3}));
    CHECK(nativeDesktopReceivePort().reserve({0,0,16,16,3,true},reserved)==DesktopTransferResult::Fault); closed();
    pass("handoff cannot change reserved image geometry or bypass negotiated codec support");

    CHECK(openDesktopInbox(context)); DesktopReceiver copied(context,nativeDesktopReceivePort());
    const std::uint8_t status[]{'i',0,5,0,0x78,0x56,0x34,0x12,1,0,2,0,2};
    CHECK(copied.push(status,sizeof status,0).consumed==sizeof status);
    CHECK(copied.push(heartbeat.data(),heartbeat.size(),1).consumed==8);
    CHECK(take(first) && first.header.kind=='i' && first.small[4]==2);
    CHECK(take(second) && second.header.kind=='H');
    CHECK(copied.cancel().fault==DesktopReceiveFault::Cancelled); closed();
    pass("small media record is copied before receiver scratch storage is reused");

    CHECK(openDesktopInbox(context)); DesktopReceiver partial(context,nativeDesktopReceivePort());
    CHECK(partial.push(tile.data(),21,0).status==DesktopReceiveStatus::NeedData);
    CHECK(closeDesktopInbox()==DesktopInboxResult::Busy && allocations==2);
    CHECK(partial.cancel().fault==DesktopReceiveFault::Cancelled); closed();
    CHECK(openDesktopInbox({0x12345679,127})); CHECK(!release(third.lease)); closed();
    pass("closing does not free a partial image and a new session rejects old release");

    CHECK(openDesktopInbox(context)); DesktopReceiver pending(context,nativeDesktopReceivePort());
    CHECK(pending.push(heartbeat.data(),heartbeat.size(),0).consumed==8);
    duringTake=[] { task=reinterpret_cast<void*>(1); CHECK(closeDesktopInbox()==DesktopInboxResult::Busy && queues==1); task=reinterpret_cast<void*>(2); };
    take(first); CHECK(pending.cancel().fault==DesktopReceiveFault::Cancelled); closed();
    pass("queue deletion waits for an application take already in progress");

    CHECK(openDesktopInbox(context)); task=reinterpret_cast<void*>(3);
    CHECK(closeDesktopInbox()==DesktopInboxResult::Fault);
    DesktopImageLease lease; CHECK(nativeDesktopReceivePort().reserve({0,0,16,16,3,false},lease)==DesktopTransferResult::Fault);
    task=reinterpret_cast<void*>(1); closed();
    pass("wrong producer task cannot acquire or close another worker inbox");
#if CONFIG_CSOS_FRAME_TRACE || CONFIG_CSOS_RX_EPISODES || CONFIG_CSOS_MEDIA_TELEMETRY
#if CONFIG_CSOS_RX_EPISODES
    rxTotals={};
#endif
    CHECK(openDesktopInbox(context));auto& port=nativeDesktopReceivePort();
    for(unsigned i=0;i<8;++i)CHECK(port.publishSmall({'H',0,context.session},nullptr,0)==DesktopTransferResult::Accepted);
    CHECK(port.reserve({0,0,16,16,3,false},reserved)==DesktopTransferResult::Accepted);
    std::memcpy(reserved.bytes,"abc",3);
    traceMicros=100;CHECK(port.publishImage({'T',15,context.session},{0,0,16,16,3,false},reserved)==DesktopTransferResult::Busy);
    traceMicros=200;CHECK(port.publishImage({'T',15,context.session},{0,0,16,16,3,false},reserved)==DesktopTransferResult::Busy);
    CHECK(take(first));traceMicros=300;
    CHECK(port.publishImage({'T',15,context.session},{0,0,16,16,3,false},reserved)==DesktopTransferResult::Accepted);
    const std::uint8_t completeFrame[]{4,0,0,0,100,0,0,1,1,1,16};
    traceMicros=400;CHECK(port.publishSmall({'F',11,context.session},completeFrame,11)==DesktopTransferResult::Busy);
    traceMicros=500;CHECK(port.publishSmall({'F',11,context.session},completeFrame,11)==DesktopTransferResult::Busy);
    CHECK(take(first));traceMicros=600;
    CHECK(port.publishSmall({'F',11,context.session},completeFrame,11)==DesktopTransferResult::Accepted);
    for(unsigned i=0;i<6;++i)CHECK(take(first) && first.header.kind=='H');
    CHECK(take(first) && first.header.kind=='T' && release(first.lease));
    CHECK(take(first) && first.header.kind=='F');
#if CONFIG_CSOS_FRAME_TRACE
    CHECK(first.trace.tiles==1 && first.trace.firstUs==100 && first.trace.lastUs==100 && first.trace.frameUs==400);
#endif
    closed();
#if CONFIG_CSOS_RX_EPISODES
    CHECK(rxTotals.queueUs==400 && rxTotals.videoRecords==1 && rxTotals.videoBytes==3);
#endif
#if CONFIG_CSOS_RX_EPISODES || CONFIG_CSOS_MEDIA_TELEMETRY
    CHECK(openDesktopInbox(context));DesktopImageLease one,two,three;
    traceMicros=100;CHECK(port.reserve({0,0,16,16,3,false},one)==DesktopTransferResult::Accepted);
    CHECK(port.reserve({0,0,16,16,3,false},two)==DesktopTransferResult::Accepted);
    traceMicros=200;CHECK(port.reserve({0,0,16,16,3,false},three)==DesktopTransferResult::Busy);
    traceMicros=300;CHECK(port.reserve({0,0,16,16,3,false},three)==DesktopTransferResult::Busy);
    CHECK(port.discard(one));traceMicros=500;
    CHECK(port.reserve({0,0,16,16,3,false},three)==DesktopTransferResult::Accepted);
#if CONFIG_CSOS_RX_EPISODES
    CHECK(rxTotals.slotUs==300);
#endif
#if CONFIG_CSOS_MEDIA_TELEMETRY
    CHECK(slotPeak==300 && queuePeak==200);
#endif
    CHECK(port.discard(two) && port.discard(three));closed();
#endif
    CHECK(openDesktopInbox(context));traceMicros=700;
    CHECK(port.publishSmall({'F',11,context.session},completeFrame,11)==DesktopTransferResult::Accepted);
    CHECK(take(first));
#if CONFIG_CSOS_FRAME_TRACE
    CHECK(!first.trace.tiles && first.trace.frameUs==700);
#endif
    closed();
    pass("optional traces freeze full payload/F times and RX waits across Busy retries, without recounting images");
#endif
    std::printf("Native inbox: %u receiver/SDK handoff replay scenarios passed (simulated SDK I/O).\n",scenarios);
}
