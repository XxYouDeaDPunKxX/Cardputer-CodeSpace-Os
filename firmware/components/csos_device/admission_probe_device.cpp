#include "csos/admission_probe_device.hpp"
#if CONFIG_CSOS_ADMISSION_PROBE
#include "csos/diagnostic_usb_console.hpp"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_transport.h"
#include <atomic>
#include <cerrno>
#include <cinttypes>
#include <cstdio>
extern "C" int __real_esp_transport_write(esp_transport_handle_t,const char*,int,int);
namespace csos {
namespace {
constexpr unsigned Internal=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
constexpr unsigned Dma=MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA;
struct Allocation {std::uint32_t at,window,bytes,caps;};
struct Write {std::uint32_t at,window,endWindow,generation,bytes,elapsed;std::int32_t result,error;};
template<class T> struct Mailbox {
    std::atomic<std::uint32_t> slot{0},count{0},lost{0};
    T value{};
};
struct State {
    Mailbox<Allocation> allocation;
    Mailbox<Write> write;
    std::atomic<void*> transport{nullptr};
    std::atomic<std::uint32_t> generation{0},window{1},ready{0},usbDrops{0},phaseLost{0};
    std::atomic<std::int32_t> resetError{0};
    // BLE-worker phase owner; App owns only sampledAt. Mailboxes are latched
    // until successful output, never overwritten by a concurrent producer.
    std::uint32_t serial=1,run=0,phase=255,sampledAt=0;
} state;
static_assert(sizeof(State)<=256 && std::atomic<std::uint32_t>::is_always_lock_free
    && std::atomic<void*>::is_always_lock_free);
std::uint32_t microseconds(){return static_cast<std::uint32_t>(esp_timer_get_time());}
void IRAM_ATTR allocationFailed(std::size_t bytes,std::uint32_t caps,const char*) {
    if(!state.ready.load(std::memory_order_relaxed))return;
    auto& box=state.allocation;box.count.fetch_add(1,std::memory_order_relaxed);
    std::uint32_t empty=0;
    if(!box.slot.compare_exchange_strong(empty,1,std::memory_order_acquire)) {
        box.lost.fetch_add(1,std::memory_order_relaxed);return;
    }
    box.value={static_cast<std::uint32_t>(esp_timer_get_time()),state.window.load(std::memory_order_relaxed),
        static_cast<std::uint32_t>(bytes),caps};
    box.slot.store(2,std::memory_order_release);
}
bool emit(const char* line,int bytes,std::size_t capacity) {
    if(bytes>0 && static_cast<std::size_t>(bytes)<capacity && tryWriteDiagnosticUsb(line,bytes))return true;
    state.usbDrops.fetch_add(1,std::memory_order_relaxed);return false;
}
}
bool initializeAdmissionProbe(){
    if(state.ready.load(std::memory_order_acquire))return true;
    auto error=heap_caps_register_failed_alloc_callback(allocationFailed);
    if(error==ESP_OK)error=heap_caps_monitor_local_minimum_free_size_start();
    state.resetError.store(error,std::memory_order_relaxed);
    if(error!=ESP_OK)return false;
    state.ready.store(1,std::memory_order_release);
    char line[96];
    const auto n=std::snprintf(line,sizeof line,"D0 ready=1 state_bytes=%u win=1\n",unsigned(sizeof state));
    emit(line,n,sizeof line);return true;
}
void admissionProbeTransport(void* handle,std::uint32_t generation){
    // Caller joins the previous SDK client before releasing/rebinding its handle.
    state.transport.store(nullptr,std::memory_order_release);
    state.generation.store(generation,std::memory_order_relaxed);
    state.transport.store(handle,std::memory_order_release);
}
void admissionProbePhase(std::uint32_t run,std::uint8_t phase){
    if(!state.ready.load(std::memory_order_acquire) || (state.run==run && state.phase==phase))return;
    const auto previous=state.window.exchange(0,std::memory_order_acq_rel);
    const auto minimum=heap_caps_get_minimum_free_size(Internal),dmaMinimum=heap_caps_get_minimum_free_size(Dma);
    // Pinned5.4.4 reuses its early-boot backing array. No stop/reallocation
    // under radio pressure. Native characterization guards this SDK behavior.
    const auto error=heap_caps_monitor_local_minimum_free_size_start();
    state.resetError.store(error,std::memory_order_relaxed);
    const auto next=error==ESP_OK?++state.serial:0;
    state.window.store(next,std::memory_order_release);
    char line[256];
    const auto n=std::snprintf(line,sizeof line,
        "D1 ms=%" PRIu32 " win=%" PRIu32 " run=%" PRIu32 " phase=%" PRIu32
        " min=%zu dmin=%zu next=%" PRIu32 " nrun=%" PRIu32 " nphase=%u reset=%d\n",
        static_cast<std::uint32_t>(esp_timer_get_time()/1000),previous,state.run,state.phase,minimum,dmaMinimum,next,run,unsigned(phase),int(error));
    if(!emit(line,n,sizeof line))state.phaseLost.fetch_add(1,std::memory_order_relaxed);
    state.run=run;state.phase=phase;
}
void sampleAdmissionProbe(std::uint32_t now,std::uint32_t context,std::uint32_t attempt,std::uint8_t media){
    if(!state.ready.load(std::memory_order_acquire) || !diagnosticUsbConsoleReady() || now-state.sampledAt<2000)return;
    state.sampledAt=now;
    const auto first=state.window.load(std::memory_order_acquire);
    const auto free=heap_caps_get_free_size(Internal),minimum=heap_caps_get_minimum_free_size(Internal),big=heap_caps_get_largest_free_block(Internal);
    const auto dma=heap_caps_get_free_size(Dma),dmaBig=heap_caps_get_largest_free_block(Dma);
    const auto last=state.window.load(std::memory_order_acquire);
    char line[320];
    auto n=std::snprintf(line,sizeof line,
        "M1 ms=%" PRIu32 " ctx=%" PRIu32 " try=%" PRIu32 " win=%" PRIu32 " gen=%" PRIu32
        " free=%zu min=%zu big=%zu dma=%zu dbig=%zu af=%" PRIu32 " alost=%" PRIu32
        " wf=%" PRIu32 " wlost=%" PRIu32 " drop=%" PRIu32 " plost=%" PRIu32 " reset=%d media=%u\n",
        now,context,attempt,first==last?first:0,state.generation.load(),free,minimum,big,dma,dmaBig,
        state.allocation.count.load(),state.allocation.lost.load(),state.write.count.load(),state.write.lost.load(),
        state.usbDrops.load(),state.phaseLost.load(),int(state.resetError.load()),unsigned(media));
    emit(line,n,sizeof line);
    // At most one retained exception per cadence, in addition to the memory row.
    // A refused USB write retains the mailbox. Counts expose coalesced failures.
    if(state.allocation.slot.load(std::memory_order_acquire)==2) {
        const auto value=state.allocation.value;
        n=std::snprintf(line,sizeof line,"F1 us=%" PRIu32 " win=%" PRIu32 " bytes=%" PRIu32 " caps=%" PRIu32 "\n",value.at,value.window,value.bytes,value.caps);
        if(emit(line,n,sizeof line))state.allocation.slot.store(0,std::memory_order_release);
    } else if(state.write.slot.load(std::memory_order_acquire)==2) {
        const auto value=state.write.value;
        n=std::snprintf(line,sizeof line,"W1 us=%" PRIu32 " win=%" PRIu32 " end=%" PRIu32
            " gen=%" PRIu32 " bytes=%" PRIu32 " ret=%d elapsed=%" PRIu32 " errno=%d\n",
            value.at,value.window,value.endWindow,value.generation,value.bytes,int(value.result),value.elapsed,int(value.error));
        if(emit(line,n,sizeof line))state.write.slot.store(0,std::memory_order_release);
    }
}
extern "C" int __wrap_esp_transport_write(esp_transport_handle_t t,const char* bytes,int n,int timeout){
    if(!t || n<=0 || !state.ready.load(std::memory_order_acquire) || state.transport.load(std::memory_order_acquire)!=t)
        return __real_esp_transport_write(t,bytes,n,timeout);
    const auto at=microseconds(),window=state.window.load(std::memory_order_acquire),generation=state.generation.load();
    const auto result=__real_esp_transport_write(t,bytes,n,timeout);
    const auto error=errno;
    const auto elapsed=microseconds()-at;
    if(result!=n) {
        auto& box=state.write;box.count.fetch_add(1,std::memory_order_relaxed);
        std::uint32_t empty=0;
        if(box.slot.compare_exchange_strong(empty,1,std::memory_order_acquire)) {
            box.value={at,window,state.window.load(std::memory_order_acquire),generation,static_cast<std::uint32_t>(n),elapsed,result,error};
            box.slot.store(2,std::memory_order_release);
        } else box.lost.fetch_add(1,std::memory_order_relaxed);
    }
    errno=error;return result;
}
}
#endif
