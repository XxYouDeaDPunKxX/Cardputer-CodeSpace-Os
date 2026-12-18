#include "csos/desktop_inbox.hpp"
#include "csos/rx_audio_episode_device.hpp"
#include "csos/media_telemetry_device.hpp"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <algorithm>
#include <cstring>
#include <limits>
#if CONFIG_CSOS_FRAME_TRACE
#include "esp_timer.h"
#endif
namespace csos {
namespace {
#if CONFIG_CSOS_RX_EPISODES || CONFIG_CSOS_MEDIA_TELEMETRY
std::uint32_t waitNow(){
#if CONFIG_CSOS_RX_EPISODES
    return rxEpisodeNow();
#else
    return mediaNow();
#endif
}
#endif
struct Lock {
    portMUX_TYPE& mutex;
    explicit Lock(portMUX_TYPE& value):mutex(value) { portENTER_CRITICAL(&mutex); }
    ~Lock() { portEXIT_CRITICAL(&mutex); }
};
enum class SlotState { Free,Filling,Queued,Presenting };
struct Slot {
    std::uint8_t* bytes=nullptr;
    std::uint32_t ticket=0;
    std::size_t size=0;
    SlotState state=SlotState::Free;
    DesktopImageRecord image{};
};
class Inbox final : public DesktopReceivePort {
public:
    bool open(DesktopRecordContext);
    bool grant(DesktopRecordContext,std::uint64_t&);
    DesktopInboxResult close();
    bool take(DesktopReceivedRecord&);
    const std::uint8_t* bytes(const DesktopImageLease&,std::size_t&);
    bool release(const DesktopImageLease&);
    DesktopTransferResult reserve(const DesktopImageRecord&,DesktopImageLease&) override;
    DesktopTransferResult publishImage(const DesktopRecordHeader&,const DesktopImageRecord&,const DesktopImageLease&) override;
    DesktopTransferResult publishSmall(const DesktopRecordHeader&,const std::uint8_t*,std::size_t) override;
    bool discard(const DesktopImageLease&) override;
private:
#if CONFIG_CSOS_RX_EPISODES || CONFIG_CSOS_MEDIA_TELEMETRY
    std::uint32_t slotWaitAt_=0,queueWaitAt_=0;
    bool slotWaiting_=false,queueWaiting_=false;
    bool publish(QueueHandle_t queue,const DesktopReceivedRecord& record) {
        if(!queueWaiting_)queueWaitAt_=waitNow();
        const bool accepted=xQueueSend(queue,&record,0)==pdTRUE;
        if(accepted){const auto elapsed=waitNow()-queueWaitAt_;rxEpisodeAccount({0,elapsed});mediaQueueWait(elapsed);queueWaiting_=false;}
        else queueWaiting_=true;
        return accepted;
    }
#else
    static bool publish(QueueHandle_t queue,const DesktopReceivedRecord& record){return xQueueSend(queue,&record,0)==pdTRUE;}
#endif
    bool producer(TaskHandle_t task) const { return task && producer_==task && queue_ && !broken_; }
    bool matches(const DesktopImageLease& lease,SlotState state) const {
        return lease.slot<2 && lease.session==context_.session && lease.ticket
            && lease.ticket==slots_[lease.slot].ticket && lease.bytes==slots_[lease.slot].bytes
            && lease.capacity==desktopImageLimit && slots_[lease.slot].state==state;
    }
    portMUX_TYPE mutex_=portMUX_INITIALIZER_UNLOCKED;
    DesktopRecordContext context_{};
    TaskHandle_t producer_=nullptr,consumer_=nullptr;
    QueueHandle_t queue_=nullptr;
    Slot slots_[2]{};
    std::uint32_t nextTicket_=0;
    std::uint64_t imageLimit_=2,issuedImages_=0,receivedImages_=0;
#if CONFIG_CSOS_FRAME_TRACE
    TraceFrameRx receivedTrace_{},pendingTrace_{};
    bool traceFramePending_=false;
#endif
#if CONFIG_CSOS_FRAME_TRACE || CONFIG_CSOS_RX_EPISODES
    std::uint32_t traceTicket_=0;
#endif
    unsigned consumersActive_=0;
    bool closing_=false,broken_=false;
} inbox;
bool Inbox::open(DesktopRecordContext context) {
    const auto task=xTaskGetCurrentTaskHandle(); std::array<std::uint8_t,8> header;
    if(!task || !makeDesktopRecordHeader('H',0,DesktopRecordDirection::FromHost,context,header)) return false;
    { Lock lock(mutex_); if(producer_ || queue_ || broken_) return false; producer_=task; closing_=true; }
    auto* first=static_cast<std::uint8_t*>(heap_caps_malloc(desktopImageLimit,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
    auto* second=first?static_cast<std::uint8_t*>(heap_caps_malloc(desktopImageLimit,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)):nullptr;
    auto queue=second?xQueueCreate(8,sizeof(DesktopReceivedRecord)):nullptr;
    if(!queue) {
        if(first) heap_caps_free(first);
        if(second) heap_caps_free(second);
        Lock lock(mutex_); producer_=nullptr; closing_=false; return false;
    }
    Lock lock(mutex_); context_=context; slots_[0]={first,0,0,SlotState::Free,{}}; slots_[1]={second,0,0,SlotState::Free,{}};
    queue_=queue; consumer_=nullptr; consumersActive_=0; closing_=false;
    imageLimit_=2;issuedImages_=receivedImages_=0;
#if CONFIG_CSOS_FRAME_TRACE
    receivedTrace_=pendingTrace_={};traceFramePending_=false;
#endif
#if CONFIG_CSOS_FRAME_TRACE || CONFIG_CSOS_RX_EPISODES
    traceTicket_=0;
#endif
#if CONFIG_CSOS_RX_EPISODES || CONFIG_CSOS_MEDIA_TELEMETRY
    slotWaitAt_=queueWaitAt_=0;slotWaiting_=queueWaiting_=false;
#endif
    return true;
}
bool Inbox::grant(DesktopRecordContext context,std::uint64_t& out) {
    out=0; const auto task=xTaskGetCurrentTaskHandle(); Lock lock(mutex_);
    if(!producer(task) || closing_ || context.session!=context_.session || context.capabilities!=context_.capabilities
        || !(context_.capabilities&DesktopImageAdmission)) return false;
    out=issuedImages_=imageLimit_; return true;
}
DesktopTransferResult Inbox::reserve(const DesktopImageRecord& image,DesktopImageLease& out) {
    out={};const auto task=xTaskGetCurrentTaskHandle();
#if CONFIG_CSOS_RX_EPISODES || CONFIG_CSOS_MEDIA_TELEMETRY
    const auto started=waitNow();
#endif
    auto result=DesktopTransferResult::Busy;
    {
        Lock lock(mutex_);
        std::array<std::uint8_t,8> header;
        if(!producer(task) || closing_ || nextTicket_==std::numeric_limits<std::uint32_t>::max()
            || (image.packed && !image.lossless)
            || !image.encodedBytes || image.encodedBytes>desktopImageLimit || image.x>=320 || image.y>=240
            || !image.width || !image.height || image.width>320-image.x || image.height>240-image.y
            || (image.lossless && !image.packed && image.height>16)
            || !makeDesktopRecordHeader(image.packed?'b':image.lossless?'J':'T',image.encodedBytes+12,DesktopRecordDirection::FromHost,context_,header))
            return DesktopTransferResult::Fault;
        if((context_.capabilities&DesktopImageAdmission) && receivedImages_>=issuedImages_)return DesktopTransferResult::Fault;
        for(unsigned i=0;i<2;++i) if(slots_[i].state==SlotState::Free) {
            auto& slot=slots_[i]; slot.state=SlotState::Filling; slot.ticket=++nextTicket_; slot.size=image.encodedBytes; slot.image=image;
            out={slot.bytes,desktopImageLimit,context_.session,slot.ticket,static_cast<std::uint8_t>(i)};
            ++receivedImages_;result=DesktopTransferResult::Accepted;break;
        }
        if(result==DesktopTransferResult::Busy && (context_.capabilities&DesktopImageAdmission))return DesktopTransferResult::Fault;
    }
#if CONFIG_CSOS_RX_EPISODES || CONFIG_CSOS_MEDIA_TELEMETRY
    if(result==DesktopTransferResult::Busy){if(!slotWaiting_)slotWaitAt_=started;slotWaiting_=true;}
    else {const auto elapsed=waitNow()-(slotWaiting_?slotWaitAt_:started);rxEpisodeAccount({elapsed});mediaSlotWait(elapsed);slotWaiting_=false;}
#endif
    return result;
}
DesktopTransferResult Inbox::publishImage(const DesktopRecordHeader& header,const DesktopImageRecord& image,const DesktopImageLease& lease) {
    const auto task=xTaskGetCurrentTaskHandle(); QueueHandle_t queue;
    {
        Lock lock(mutex_);
        if(!producer(task) || closing_ || !matches(lease,SlotState::Filling) || header.session!=context_.session
            || header.kind!=(image.packed?'b':image.lossless?'J':'T')
            || image.encodedBytes!=slots_[lease.slot].size || header.size!=image.encodedBytes+12)
            return DesktopTransferResult::Fault;
        const auto& reserved=slots_[lease.slot].image;
        if(image.x!=reserved.x || image.y!=reserved.y || image.width!=reserved.width
            || image.height!=reserved.height || image.lossless!=reserved.lossless || image.packed!=reserved.packed) return DesktopTransferResult::Fault;
        queue=queue_; slots_[lease.slot].state=SlotState::Queued;
    }
    DesktopReceivedRecord record; record.header=header; record.image=image; record.lease=lease;
#if CONFIG_CSOS_FRAME_TRACE || CONFIG_CSOS_RX_EPISODES
    // RX-only state. Capture completion once, before the first queue attempt;
    // retrying the same validated lease cannot alter timing or tile count.
    if(traceTicket_!=lease.ticket) {
#if CONFIG_CSOS_FRAME_TRACE
        const auto at=static_cast<std::uint32_t>(esp_timer_get_time());
        if(!receivedTrace_.tiles)receivedTrace_.firstUs=at;
        receivedTrace_.lastUs=at;if(receivedTrace_.tiles!=65535u)++receivedTrace_.tiles;
#endif
#if CONFIG_CSOS_RX_EPISODES
        rxEpisodeAccount({0,0,0,0,1,image.encodedBytes});
#endif
        traceTicket_=lease.ticket;
    }
#endif
    if(publish(queue,record)) return DesktopTransferResult::Accepted;
    Lock lock(mutex_); slots_[lease.slot].state=SlotState::Filling; return DesktopTransferResult::Busy;
}
DesktopTransferResult Inbox::publishSmall(const DesktopRecordHeader& header,const std::uint8_t* bytes,std::size_t size) {
    const auto task=xTaskGetCurrentTaskHandle(); QueueHandle_t queue; DesktopRecordContext context;
    { Lock lock(mutex_); if(!producer(task) || closing_) return DesktopTransferResult::Fault; queue=queue_; context=context_; }
    if(size>421 || !validateDesktopSmallRecord(header,bytes,size,DesktopRecordDirection::FromHost,context)) return DesktopTransferResult::Fault;
    DesktopReceivedRecord record; record.header=header;
    if(size) std::copy_n(bytes,size,record.small.begin());
#if CONFIG_CSOS_FRAME_TRACE
    if(header.kind=='F') {
        if(!traceFramePending_) {
            pendingTrace_=receivedTrace_;pendingTrace_.frameUs=static_cast<std::uint32_t>(esp_timer_get_time());traceFramePending_=true;
        }
        record.trace=pendingTrace_;
    }
#endif
    if(!publish(queue,record))return DesktopTransferResult::Busy;
#if CONFIG_CSOS_FRAME_TRACE
    if(header.kind=='F'){receivedTrace_=pendingTrace_={};traceFramePending_=false;}
#endif
    return DesktopTransferResult::Accepted;
}
bool Inbox::discard(const DesktopImageLease& lease) {
    const auto task=xTaskGetCurrentTaskHandle(); Lock lock(mutex_);
    if(!producer(task) || !matches(lease,SlotState::Filling)) return false;
    slots_[lease.slot].state=SlotState::Free; return true;
}
bool Inbox::take(DesktopReceivedRecord& out) {
    out={}; const auto task=xTaskGetCurrentTaskHandle(); QueueHandle_t queue;
    {
        Lock lock(mutex_);
        if(!queue_ || closing_ || broken_ || !task || (consumer_ && consumer_!=task)) return false;
        if(!consumer_) consumer_=task;
        ++consumersActive_; queue=queue_;
    }
    DesktopReceivedRecord record; const bool received=xQueueReceive(queue,&record,0)==pdTRUE;
    Lock lock(mutex_); --consumersActive_;
    if(!received || closing_) return false;
    if(record.lease.bytes) {
        if(!matches(record.lease,SlotState::Queued)) { broken_=true; return false; }
        slots_[record.lease.slot].state=SlotState::Presenting;
    }
    out=record; return true;
}
const std::uint8_t* Inbox::bytes(const DesktopImageLease& lease,std::size_t& size) {
    size=0; const auto task=xTaskGetCurrentTaskHandle(); Lock lock(mutex_);
    if(task!=consumer_ || !queue_ || broken_ || !matches(lease,SlotState::Presenting)) return nullptr;
    size=slots_[lease.slot].size; return slots_[lease.slot].bytes;
}
bool Inbox::release(const DesktopImageLease& lease) {
    const auto task=xTaskGetCurrentTaskHandle(); Lock lock(mutex_);
    if(task!=consumer_ || !queue_ || !matches(lease,SlotState::Presenting)) return false;
    slots_[lease.slot].state=SlotState::Free;
    if(!closing_ && !broken_ && (context_.capabilities&DesktopImageAdmission))++imageLimit_;
    return true;
}
DesktopInboxResult Inbox::close() {
    const auto task=xTaskGetCurrentTaskHandle(); QueueHandle_t queue;
    {
        Lock lock(mutex_);
        if(broken_) return DesktopInboxResult::Fault;
        if(!producer_ && !queue_) return DesktopInboxResult::Ok;
        if(!producer(task)) return DesktopInboxResult::Fault;
        closing_=true;
        if(consumersActive_) return DesktopInboxResult::Busy;
        for(const auto& slot:slots_) if(slot.state==SlotState::Filling || slot.state==SlotState::Presenting) return DesktopInboxResult::Busy;
        queue=queue_;
    }
    // Producer is stopped, new take calls are refused and no consumer holds a
    // buffer. Queued work has not been presented/ACKed; discard it on teardown.
    DesktopReceivedRecord discarded;
    while(xQueueReceive(queue,&discarded,0)==pdTRUE) {}
    vQueueDelete(queue);
    for(auto& slot:slots_) heap_caps_free(slot.bytes);
    Lock lock(mutex_); queue_=nullptr; slots_[0]={}; slots_[1]={}; producer_=consumer_=nullptr;
    context_={}; closing_=false; return DesktopInboxResult::Ok;
}
}
bool openDesktopInbox(DesktopRecordContext context) { return inbox.open(context); }
DesktopReceivePort& nativeDesktopReceivePort() { return inbox; }
bool prepareDesktopImageGrant(DesktopRecordContext context,std::uint64_t& out) { return inbox.grant(context,out); }
bool takeDesktopRecord(DesktopReceivedRecord& out) { return inbox.take(out); }
const std::uint8_t* desktopImageBytes(const DesktopImageLease& lease,std::size_t& size) { return inbox.bytes(lease,size); }
bool releaseDesktopImage(const DesktopImageLease& lease) { return inbox.release(lease); }
DesktopInboxResult closeDesktopInbox() { return inbox.close(); }
} // namespace csos
