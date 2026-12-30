#include "desktop_presentation_owner.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "sdkconfig.h"
namespace csos {
namespace {
portMUX_TYPE mutex=portMUX_INITIALIZER_UNLOCKED;
struct Lock { Lock(){portENTER_CRITICAL(&mutex);} ~Lock(){portEXIT_CRITICAL(&mutex);} };
DesktopPresentationOwner owner;
PresentationSnapshot status;
PresentationOptions options;
bool stop=false;
bool same(SessionToken a,SessionToken b){return a.context==b.context && a.attempt==b.attempt;}
void run(void*) {
#if CONFIG_CSOS_USB_HEALTH
    std::uint32_t sampledAt=0;int stackFree=-1;
#endif
    for(;;) {
        serviceDesktopPresentation(owner);
        owner.step(std::uint32_t(esp_timer_get_time()/1000));
        auto snapshot=owner.snapshot();
#if CONFIG_CSOS_USB_HEALTH
        const auto now=std::uint32_t(esp_timer_get_time()/1000);
        if(stackFree<0 || now-sampledAt>=2000){sampledAt=now;stackFree=int(uxTaskGetStackHighWaterMark(nullptr));}
        snapshot.stackFreeBytes=stackFree;
#endif
        {Lock lock;status=snapshot;}
        if(snapshot.phase==PresentationPhase::Released)break;
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    // No owner access after publishing Released; a later generation can start.
    vTaskDelete(nullptr);
}
}
void serviceDesktopPresentation(DesktopPresentationOwner& target) {
    PresentationOptions next;bool stopping;
    {Lock lock;next=options;stopping=stop;}
    target.configure(next);if(stopping)target.stop();
    target.sampleTouch(std::uint32_t(esp_timer_get_time()/1000));
    const auto snapshot=target.snapshot();
    {Lock lock;
        const auto stackFree=status.stackFreeBytes;
        status=snapshot;status.stackFreeBytes=stackFree;
    }
}
bool startDesktopPresentation(const PresentationJob& job) {
    {Lock lock;
        if(status.phase!=PresentationPhase::Idle && status.phase!=PresentationPhase::Released)return false;
        if(!owner.begin(job))return false;
        status=owner.snapshot();options=job.options;stop=false;
    }
    if(xTaskCreatePinnedToCore(run,"csos-present",4096,nullptr,1,nullptr,1)==pdPASS)return true;
    // No task was created. Return the borrowed band through the normal fence.
    owner.stop();owner.step(std::uint32_t(esp_timer_get_time()/1000));
    Lock lock;status=owner.snapshot();status.fault=PresentationFault::Memory;return false;
}
PresentationSnapshot desktopPresentationSnapshot(SessionToken token) {
    Lock lock;return same(token,status.token)?status:PresentationSnapshot{};
}
bool configureDesktopPresentation(SessionToken token,PresentationOptions value) {
    Lock lock;if(!same(token,status.token) || status.phase==PresentationPhase::Released || stop)return false;
    options=value;return true;
}
bool stopDesktopPresentation(SessionToken token) {
    Lock lock;if(!same(token,status.token))return false;
    stop=true;return true;
}
} // namespace csos
