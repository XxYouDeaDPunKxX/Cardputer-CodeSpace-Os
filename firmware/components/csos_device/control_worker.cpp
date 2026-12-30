#include "csos/control_worker.hpp"
#include "csos/tls_clock.hpp"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "mbedtls/platform_util.h"
#include <sys/time.h>
#include <cJSON.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
namespace csos {
namespace {
constexpr std::size_t BodyLimit=24576;
std::uint32_t milliseconds() { return static_cast<std::uint32_t>(esp_timer_get_time()/1000); }
std::int64_t wallSeconds() { timeval value{}; return gettimeofday(&value,nullptr)==0?value.tv_sec:0; }
struct Lock {
    portMUX_TYPE& mux;
    explicit Lock(portMUX_TYPE& value):mux(value) { portENTER_CRITICAL(&mux); }
    ~Lock() { portEXIT_CRITICAL(&mux); }
};
char lower(char c) { return c>='A' && c<='Z'?static_cast<char>(c-'A'+'a'):c; }
bool equalFold(const char* a,const char* b) {
    if(!a || !b) return false;
    while(*a && *b && lower(*a)==lower(*b)) { ++a; ++b; }
    return !*a && !*b;
}
bool startsFold(const char* text,const char* prefix) {
    while(*prefix) { if(lower(*text++)!=lower(*prefix++)) return false; }
    return true;
}
bool containsFold(const char* text,const char* pattern) {
    for(;*text;++text) if(startsFold(text,pattern)) return true;
    return false;
}
bool decimal(const char* text,std::uint64_t& value) {
    if(!text) return false;
    while(*text==' ' || *text=='\t') ++text;
    if(*text<'0' || *text>'9') return false;
    value=0;
    while(*text>='0' && *text<='9') {
        const auto digit=static_cast<unsigned>(*text++-'0');
        const auto maximum=std::numeric_limits<std::uint64_t>::max();
        value=value>(maximum-digit)/10?maximum:value*10+digit;
    }
    while(*text==' ' || *text=='\t') ++text;
    return !*text;
}
struct Headers { std::uint64_t retry=0,reset=0; bool exhausted=false; };
esp_err_t header(esp_http_client_event_t* event) {
    if(event->event_id!=HTTP_EVENT_ON_HEADER || !event->header_key || !event->header_value) return ESP_OK;
    auto& out=*static_cast<Headers*>(event->user_data); std::uint64_t number=0;
    if(!decimal(event->header_value,number)) return ESP_OK;
    if(equalFold(event->header_key,"Retry-After")) out.retry=std::max(out.retry,number);
    else if(equalFold(event->header_key,"x-ratelimit-reset")) out.reset=std::max(out.reset,number);
    else if(equalFold(event->header_key,"x-ratelimit-remaining") && number==0) out.exhausted=true;
    return ESP_OK;
}
bool validName(const char* text) {
    if(!text[0]) return false;
    for(;*text;++text) if(!((*text>='a' && *text<='z') || (*text>='A' && *text<='Z') || (*text>='0' && *text<='9') || *text=='-')) return false;
    return true;
}
HostPhase hostPhase(const char* state) {
    if(std::strcmp(state,"Available")==0) return HostPhase::Running;
    if(std::strcmp(state,"Shutdown")==0) return HostPhase::Stopped;
    if(std::strcmp(state,"Starting")==0 || std::strcmp(state,"Provisioning")==0 || std::strcmp(state,"Rebuilding")==0 || std::strcmp(state,"Updating")==0) return HostPhase::Starting;
    if(std::strcmp(state,"ShuttingDown")==0) return HostPhase::Stopping;
    return HostPhase::Unknown;
}
class NativeControl final : public ControlPort {
public:
    bool initialize(ControlProbe);
    bool submit(const ControlJob&) override;
    bool poll(ControlResult&) override;
    void observe(std::uint32_t,const StationObservation&);
    NativeControlDiagnostic diagnostic() { Lock lock(mux_); return diagnostic_; }
    bool allowed(const ControlJob&);
private:
    static void task(void* self) { static_cast<NativeControl*>(self)->worker(); }
    void worker();
    bool clockReady(ControlResult&);
    void github(const ControlJob&,ControlResult&);
    bool body(esp_http_client_handle_t,const ControlJob&,std::unique_ptr<char[]>&,std::size_t&,ControlResult&);
    void fail(ControlFault fault,std::int32_t error) { Lock lock(mux_); diagnostic_.fault=fault; diagnostic_.nativeError=error; }
    portMUX_TYPE mux_=portMUX_INITIALIZER_UNLOCKED;
    QueueHandle_t requests_=nullptr,results_=nullptr;
    ControlProbe probe_=nullptr;
    NativeControlDiagnostic diagnostic_{};
    std::uint32_t context_=0,outstandingRequest_=0;
    char network_[33]{};
    bool online_=false,outstanding_=false;
} control;
bool NativeControl::initialize(ControlProbe probe) {
    { Lock lock(mux_); if(diagnostic_.initialized) return !diagnostic_.quarantined && probe_==probe; }
    // Pinned SDK DEBUG traces include full request headers. Keep those tags
    // below that level even when application diagnostics enable verbose logs.
    esp_log_level_set("HTTP_CLIENT",ESP_LOG_WARN); esp_log_level_set("HTTP_HEADER",ESP_LOG_WARN);
    requests_=xQueueCreate(1,sizeof(ControlJob)); results_=xQueueCreate(1,sizeof(ControlResult));
    if(!requests_ || !results_) {
        if(requests_) vQueueDelete(requests_);
        if(results_) vQueueDelete(results_);
        requests_=results_=nullptr; fail(ControlFault::NoMemory,ESP_ERR_NO_MEM); return false;
    }
    probe_=probe;
    if(xTaskCreatePinnedToCore(task,"csos-control",12288,this,1,nullptr,0)!=pdPASS) {
        vQueueDelete(requests_); vQueueDelete(results_); requests_=results_=nullptr;
        fail(ControlFault::NoMemory,ESP_ERR_NO_MEM); return false;
    }
    Lock lock(mux_); diagnostic_={true,false,ControlFault::None,0}; return true;
}
void NativeControl::observe(std::uint32_t context,const StationObservation& observation) {
    Lock lock(mux_); context_=context;
    online_=observation.phase==StationPhase::Online && observation.link && std::memchr(observation.ssid,0,sizeof observation.ssid);
    std::memcpy(network_,observation.ssid,sizeof network_);
}
bool NativeControl::submit(const ControlJob& job) {
    if(!job.request || !job.access.valid() || !std::memchr(job.network,0,sizeof job.network)) return false;
    const bool lifecycle=job.operation==ControlOperation::Start || job.operation==ControlOperation::Stop;
    if(!lifecycle && job.operation!=ControlOperation::Status && job.operation!=ControlOperation::Probe) return false;
    std::uint32_t previous;
    {
        Lock lock(mux_);
        if(!diagnostic_.initialized || diagnostic_.quarantined || outstanding_ || !online_
            || (job.context!=context_ && (!lifecycle || job.context!=std::uint32_t(context_+1)))) return false;
        previous=context_; context_=job.context; outstanding_=true; outstandingRequest_=job.request;
    }
    if(xQueueSend(requests_,&job,0)==pdTRUE) return true;
    Lock lock(mux_); outstanding_=false; context_=previous; return false;
}
bool NativeControl::poll(ControlResult& result) {
    { Lock lock(mux_); if(!diagnostic_.initialized || !outstanding_) return false; }
    if(xQueueReceive(results_,&result,0)!=pdTRUE) return false;
    Lock lock(mux_);
    if(result.request!=outstandingRequest_) return false;
    outstanding_=false; return true;
}
bool NativeControl::allowed(const ControlJob& job) {
    const auto now=milliseconds(); Lock lock(mux_);
    return outstanding_ && job.request==outstandingRequest_ && online_ && context_==job.context && !diagnostic_.quarantined &&
        (job.operation!=ControlOperation::Stop || (std::strcmp(network_,job.network)==0 && now-job.hostObservedAt<=30000u));
}
bool NativeControl::clockReady(ControlResult& result) {
    if(synchronizeTlsClock(15000,result.nativeError)) return true;
    result.fault=ControlFault::Clock; return false;
}
bool NativeControl::body(esp_http_client_handle_t client,const ControlJob& job,std::unique_ptr<char[]>& bytes,std::size_t& size,ControlResult& result) {
    bytes.reset(new(std::nothrow) char[BodyLimit+1]);
    if(!bytes) { result.fault=ControlFault::NoMemory; result.nativeError=ESP_ERR_NO_MEM; return false; }
    const auto started=milliseconds(); size=0;
    for(;;) {
        if(!allowed(job)) { result.fault=ControlFault::Cancelled; return false; }
        if(milliseconds()-started>=8000u) { result.fault=ControlFault::Transport; result.nativeError=ESP_ERR_TIMEOUT; return false; }
        // Drain cached bytes even if the parser already received the complete
        // response while fetching headers; only read==0 ends this consumer.
        const auto count=esp_http_client_read(client,bytes.get()+size,static_cast<int>(std::min<std::size_t>(512,BodyLimit+1-size)));
        if(count<0) { result.fault=ControlFault::Transport; result.nativeError=count; return false; }
        if(count==0) {
            if(!esp_http_client_is_complete_data_received(client)) { result.fault=ControlFault::BadResponse; return false; }
            bytes[size]=0; return true;
        }
        size+=static_cast<unsigned>(count);
        if(size>BodyLimit) { result.fault=ControlFault::BadResponse; return false; }
    }
}
void NativeControl::github(const ControlJob& job,ControlResult& result) {
    if(!job.access.hasGithubCredentials() || !validName(job.access.name)) { result.fault=ControlFault::Configuration; return; }
    if(!clockReady(result)) return;
    if(!allowed(job)) { result.fault=ControlFault::Cancelled; return; }
    Headers advice; char url[160]{},authorization[264]{};
    const char* suffix=job.operation==ControlOperation::Start?"/start":job.operation==ControlOperation::Stop?"/stop":"";
    std::snprintf(url,sizeof url,"https://api.github.com/user/codespaces/%s%s",job.access.name,suffix);
    esp_http_client_config_t config{}; config.url=url; config.timeout_ms=8000; config.disable_auto_redirect=true;
    config.method=job.operation==ControlOperation::Status?HTTP_METHOD_GET:HTTP_METHOD_POST;
    config.transport_type=HTTP_TRANSPORT_OVER_SSL; config.crt_bundle_attach=esp_crt_bundle_attach;
    config.event_handler=header; config.user_data=&advice;
    auto client=esp_http_client_init(&config);
    if(!client) { result.fault=ControlFault::NoMemory; result.nativeError=ESP_ERR_NO_MEM; return; }
    std::snprintf(authorization,sizeof authorization,"Bearer %s",job.access.githubToken);
    auto error=esp_http_client_set_header(client,"Authorization",authorization);
    mbedtls_platform_zeroize(authorization,sizeof authorization);
    const char* keys[]{"Accept","X-GitHub-Api-Version","User-Agent"};
    const char* values[]{"application/vnd.github+json","2026-03-10","CS-OS-Cardputer"};
    for(unsigned i=0;i<3 && error==ESP_OK;++i) error=esp_http_client_set_header(client,keys[i],values[i]);
    if(error==ESP_OK && !allowed(job)) result.fault=ControlFault::Cancelled;
    else if(error==ESP_OK) error=esp_http_client_open(client,0);
    if(error!=ESP_OK) { result.fault=ControlFault::Transport; result.nativeError=error; }
    if(error==ESP_OK && result.fault==ControlFault::None) {
        const auto length=esp_http_client_fetch_headers(client);
        if(length<0) { result.fault=ControlFault::Transport; result.nativeError=static_cast<std::int32_t>(length); }
        else {
            result.http=esp_http_client_get_status_code(client);
            if(result.http==403 || result.http==429) {
                auto seconds=advice.retry; const auto wall=wallSeconds();
                if(advice.exhausted && wall>0 && advice.reset>static_cast<std::uint64_t>(wall)) seconds=std::max(seconds,advice.reset-static_cast<std::uint64_t>(wall));
                result.retryAfterMs=seconds>0x7fffffffu/1000?0x7fffffffu:static_cast<std::uint32_t>(seconds*1000);
                result.rateLimited=result.http==429 || advice.exhausted || advice.retry>0;
            }
            const bool success=result.http>=200 && result.http<300;
            const bool parse=(success && job.operation==ControlOperation::Status) || (result.http==403 && !result.rateLimited);
            if(parse) {
                std::unique_ptr<char[]> bytes; std::size_t size=0;
                if(length>static_cast<std::int64_t>(BodyLimit)) result.fault=ControlFault::BadResponse;
                else if(body(client,job,bytes,size,result)) {
                    using Json=std::unique_ptr<cJSON,decltype(&cJSON_Delete)>;
                    Json json(cJSON_ParseWithLengthOpts(bytes.get(),size+1,nullptr,true),cJSON_Delete);
                    const char* key=success?"state":"message"; unsigned matches=0;
                    if(json && cJSON_IsObject(json.get()))
                        for(const auto* item=json->child;item;item=item->next)
                            if(item->string && std::strcmp(item->string,key)==0) ++matches;
                    const auto* field=matches==1?cJSON_GetObjectItemCaseSensitive(json.get(),key):nullptr;
                    if(!cJSON_IsString(field) || !field->valuestring) result.fault=ControlFault::BadResponse;
                    else if(success) { result.ok=true; result.host=hostPhase(field->valuestring); }
                    else {
                        result.rateLimited=containsFold(field->valuestring,"rate limit");
                        result.authRejected=!result.rateLimited && startsFold(field->valuestring,"resource not accessible");
                    }
                }
            } else if(success) result.ok=true;
            if(result.http==401) result.authRejected=true;
            if(!success && result.fault==ControlFault::None) result.fault=ControlFault::OperationFailed;
        }
    }
    const auto closed=esp_http_client_close(client),cleaned=esp_http_client_cleanup(client);
    if(cleaned!=ESP_OK || (closed!=ESP_OK && result.fault==ControlFault::None)) {
        result.ok=false; result.fault=ControlFault::Cleanup; result.nativeError=cleaned!=ESP_OK?cleaned:closed;
        if(cleaned!=ESP_OK) { Lock lock(mux_); diagnostic_.quarantined=true; }
    }
}
void NativeControl::worker() {
    ControlJob job;
    for(;;) if(xQueueReceive(requests_,&job,portMAX_DELAY)==pdTRUE) {
        ControlResult result; result.operation=job.operation; result.request=job.request; result.context=job.context;
        if(!allowed(job)) result.fault=ControlFault::Cancelled;
        else if(job.operation==ControlOperation::Probe) {
            if(!probe_) { result.fault=ControlFault::Unsupported; result.manualRetry=true; }
            else probe_(job,result); // WSS owns its source20s cancellable clock wait.
        } else github(job,result);
        if(job.operation==ControlOperation::Probe) {
            if(result.fault==ControlFault::Cleanup) { Lock lock(mux_); diagnostic_.quarantined=true; result.manualRetry=true; }
            else if(!allowed(job)) {
                result.ok=false; result.fault=ControlFault::Cancelled; result.nativeError=0;
                result.authRejected=false; result.manualRetry=false;
            }
        }
        result.operation=job.operation; result.request=job.request; result.context=job.context;
        mbedtls_platform_zeroize(&job.access,sizeof job.access);
        fail(result.fault,result.nativeError);
        xQueueOverwrite(results_,&result);
    }
}
}
bool initializeControlWorker(ControlProbe probe) { return control.initialize(probe); }
ControlPort& nativeControlPort() { return control; }
void observeControlContext(std::uint32_t context,const StationObservation& observation) { control.observe(context,observation); }
NativeControlDiagnostic nativeControlDiagnostic() { return control.diagnostic(); }
bool controlJobCurrent(const ControlJob& job) { return control.allowed(job); }
} // namespace csos
