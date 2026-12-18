#include "csos/tls_clock.hpp"
#include "esp_netif_sntp.h"
#include "freertos/FreeRTOS.h"
#include <sys/time.h>
#include <algorithm>
namespace csos {
namespace {
bool initialized=false;
bool ready() {
    timeval value{};
    return gettimeofday(&value,nullptr)==0 && value.tv_sec>=1767225600;
}
}
bool synchronizeTlsClock(std::uint32_t waitMs,std::int32_t& error,TlsClockCancelled cancelled,void* context) {
    error=ESP_OK;
    if(cancelled && cancelled(context)) { error=ESP_ERR_INVALID_STATE; return false; }
    if(ready()) return true;
    if(!initialized) {
        const esp_sntp_config_t config=ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(2,ESP_SNTP_SERVER_LIST("pool.ntp.org","time.cloudflare.com"));
        error=esp_netif_sntp_init(&config);
        if(error!=ESP_OK) return false;
        initialized=true;
    }
    do {
        const auto slice=cancelled?std::min(waitMs,std::uint32_t(20)):waitMs;
        error=esp_netif_sntp_sync_wait(pdMS_TO_TICKS(slice));
        if(cancelled && cancelled(context)) { error=ESP_ERR_INVALID_STATE; return false; }
        if(ready() && (cancelled || error==ESP_OK)) return true;
        waitMs-=slice;
    } while(cancelled && waitMs && error==ESP_ERR_TIMEOUT);
    if(error==ESP_OK) error=ESP_FAIL;
    return false;
}
} // namespace csos
