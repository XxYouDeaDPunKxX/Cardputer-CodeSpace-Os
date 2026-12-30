#include "csos/desktop_outbox.hpp"
#include "csos/input_telemetry_device.hpp"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <limits>
#include <new>
namespace csos {
namespace {
portMUX_TYPE mutex=portMUX_INITIALIZER_UNLOCKED;
struct Lock {
    Lock() { portENTER_CRITICAL(&mutex); }
    ~Lock() { portEXIT_CRITICAL(&mutex); }
};
DesktopUplink* queue=nullptr;
TaskHandle_t owner=nullptr;
DesktopOutboxToken active{};
std::uint32_t generation=0;
bool sealed=false;
bool matches(DesktopOutboxToken token) {
    return queue && token.generation && token.generation==active.generation && token.session==active.session;
}
}
bool openDesktopOutbox(DesktopRecordContext context,DesktopOutboxToken& out) {
    out={}; std::array<std::uint8_t,8> header{};
    const auto task=xTaskGetCurrentTaskHandle();
    if(!task || !makeDesktopRecordHeader('H',0,DesktopRecordDirection::FromHost,context,header)) return false;
    { Lock lock; if(owner || generation==std::numeric_limits<std::uint32_t>::max()) return false; owner=task; }
    auto* storage=heap_caps_malloc(sizeof(DesktopUplink),MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    if(!storage) { Lock lock; owner=nullptr; return false; }
    auto* created=new(storage) DesktopUplink(context);
    Lock lock; queue=created; sealed=false; active={context.session,++generation}; out=active; return true;
}
DesktopOutboxResult queueDesktopCommand(DesktopOutboxToken token,std::uint8_t kind,
    const std::uint8_t* bytes,std::size_t size,std::uint32_t now) {
    Lock lock;
    if(!matches(token) || sealed) return DesktopOutboxResult::Closed;
    if(size>65535) return DesktopOutboxResult::Invalid;
    const auto result=queue->enqueue({kind,static_cast<std::uint16_t>(size),token.session},bytes,size,now);
    switch(result) {
    case DesktopUplinkResult::Queued: inputTelemetryControlQueued(kind);return DesktopOutboxResult::Queued;
    case DesktopUplinkResult::Busy: return DesktopOutboxResult::Busy;
    case DesktopUplinkResult::Invalid: return DesktopOutboxResult::Invalid;
    default: return DesktopOutboxResult::Fault;
    }
}
bool takeDesktopBatch(DesktopOutboxToken token,std::uint8_t* bytes,std::size_t capacity,
    std::size_t& size) {
    size=0; const auto task=xTaskGetCurrentTaskHandle(); Lock lock;
    if(!matches(token) || task!=owner || !bytes || capacity<DesktopUplink::MaxBatchBytes || queue->failed()) return false;
    // Sample after exclusion: an earlier snapshot can predate a concurrent
    // enqueue and make unsigned packet age appear to exceed the expiry limit.
    const auto now=static_cast<std::uint32_t>(esp_timer_get_time()/1000);
    size=queue->batch(bytes,capacity,now); return true;
}
bool clearDesktopMicrophone(DesktopOutboxToken token) {
    Lock lock; if(!matches(token)) return false;
    queue->clearMicrophone(); return true;
}
bool sealDesktopOutbox(DesktopOutboxToken token) {
    const auto task=xTaskGetCurrentTaskHandle(); Lock lock;
    if(!matches(token) || task!=owner) return false;
    sealed=true; return true;
}
bool closeDesktopOutbox(DesktopOutboxToken token) {
    const auto task=xTaskGetCurrentTaskHandle(); DesktopUplink* released;
    {
        Lock lock; if(!matches(token) || task!=owner) return false;
        released=queue; queue=nullptr; owner=nullptr; active={};
    }
    released->~DesktopUplink(); heap_caps_free(released); return true;
}
} // namespace csos
