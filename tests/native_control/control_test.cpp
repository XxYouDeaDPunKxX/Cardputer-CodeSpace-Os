#include "csos/control_worker.hpp"
#include "fake_idf.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
static unsigned lockDepth;
void fakeEnter() { ++lockDepth; }
void fakeExit() { CHECK(lockDepth); --lockDepth; }
static void io() { CHECK(lockDepth==0); }
static std::vector<std::pair<std::string,int>> logLevels;
void esp_log_level_set(const char* tag,esp_log_level_t level) { io(); logLevels.emplace_back(tag,level); }
struct Queue { unsigned size; std::vector<unsigned char> bytes; bool held=false; };
static unsigned queueCalls,queueAlive,failQueueAt,taskCalls;
static bool taskFail,sendFail;
static TaskFunction_t worker; static void* workerOwner;
struct WouldBlock {};
QueueHandle_t xQueueCreate(unsigned count,unsigned size) {
    io(); CHECK(count==1); if(++queueCalls==failQueueAt) return nullptr;
    ++queueAlive; return new Queue{size,std::vector<unsigned char>(size),false};
}
void vQueueDelete(QueueHandle_t queue) { io(); CHECK(queue); delete queue; --queueAlive; }
int xQueueSend(QueueHandle_t queue,const void* data,TickType_t timeout) {
    io(); CHECK(timeout==0); if(queue->held || sendFail) return 0;
    std::memcpy(queue->bytes.data(),data,queue->size); queue->held=true; return pdTRUE;
}
int xQueueReceive(QueueHandle_t queue,void* data,TickType_t timeout) {
    io(); if(!queue->held) { if(timeout==portMAX_DELAY) throw WouldBlock{}; return 0; }
    std::memcpy(data,queue->bytes.data(),queue->size); queue->held=false; return pdTRUE;
}
int xQueueOverwrite(QueueHandle_t queue,const void* data) {
    io(); std::memcpy(queue->bytes.data(),data,queue->size); queue->held=true; return pdTRUE;
}
int xTaskCreatePinnedToCore(TaskFunction_t task,const char*,std::uint32_t bytes,void* owner,unsigned priority,TaskHandle_t*,int core) {
    io(); CHECK(bytes==12288 && priority==1 && core==0); ++taskCalls;
    if(taskFail) return 0;
    CHECK(!worker); worker=task; workerOwner=owner; return pdPASS;
}
static std::uint32_t now=100;
static std::int64_t wall=1800000000;
static unsigned sntpCalls;
static int clockWait=ESP_ERR_TIMEOUT;
std::int64_t esp_timer_get_time() { return std::int64_t(now)*1000; }
int gettimeofday(timeval* out,void*) { out->tv_sec=wall; out->tv_usec=0; return 0; }
int esp_netif_sntp_init(const esp_sntp_config_t* config) {
    io(); CHECK(config->num_of_servers==2 && config->start && config->wait_for_sync);
    CHECK(std::strcmp(config->servers[0],"pool.ntp.org")==0 && std::strcmp(config->servers[1],"time.cloudflare.com")==0);
    ++sntpCalls; return ESP_OK;
}
int esp_netif_sntp_sync_wait(TickType_t wait) { io(); CHECK(wait==15000); return clockWait; }
void mbedtls_platform_zeroize(void* data,std::size_t size) { volatile auto* p=static_cast<volatile unsigned char*>(data); while(size--) *p++=0; }
int esp_crt_bundle_attach(void*) { return ESP_OK; }
struct HttpClient { esp_http_client_config_t config; std::size_t at=0; };
static int responseStatus=200;
static std::string body="{\"state\":\"Available\"}",lastUrl,lastAuthorization,lastVersion,lastAccept;
static std::vector<std::pair<std::string,std::string>> headers;
static std::int64_t declaredLength=-1;
static bool truncated,failCleanup,failInit,completeAtHeaders,failHeader;
static bool refuseBody;
extern "C" void* __real_malloc(std::size_t);
extern "C" void* __wrap_malloc(std::size_t size) {
    return refuseBody && size==24577 ? nullptr : __real_malloc(size);
}
static int closeError=ESP_OK;
static unsigned liveHandles,opens,cleans;
static esp_http_client_method_t lastMethod;
static void (*duringRead)()=nullptr;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t* config) {
    io(); CHECK(config->disable_auto_redirect && config->timeout_ms==8000);
    CHECK(config->transport_type==HTTP_TRANSPORT_OVER_SSL && config->crt_bundle_attach==esp_crt_bundle_attach);
    if(failInit) return nullptr;
    ++liveHandles; lastUrl=config->url; lastMethod=config->method; return new HttpClient{*config,0};
}
int esp_http_client_set_header(HttpClient*,const char* name,const char* value) {
    io(); if(failHeader) return ESP_ERR_NO_MEM;
    if(std::strcmp(name,"Authorization")==0) lastAuthorization=value;
    if(std::strcmp(name,"X-GitHub-Api-Version")==0) lastVersion=value;
    if(std::strcmp(name,"Accept")==0) lastAccept=value;
    return ESP_OK;
}
int esp_http_client_open(HttpClient*,int length) { io(); CHECK(length==0); ++opens; return ESP_OK; }
std::int64_t esp_http_client_fetch_headers(HttpClient* client) {
    io(); for(auto& entry:headers) {
        esp_http_client_event_t event{HTTP_EVENT_ON_HEADER,client,nullptr,0,client->config.user_data,entry.first.data(),entry.second.data()};
        CHECK(client->config.event_handler && client->config.event_handler(&event)==ESP_OK);
    }
    return declaredLength>=0?declaredLength:static_cast<std::int64_t>(body.size());
}
int esp_http_client_get_status_code(HttpClient*) { return responseStatus; }
int esp_http_client_read(HttpClient* client,char* out,int size) {
    io(); if(duringRead) { auto action=duringRead; duringRead=nullptr; action(); }
    const auto n=std::min(body.size()-client->at,static_cast<std::size_t>(size));
    std::memcpy(out,body.data()+client->at,n); client->at+=n; return static_cast<int>(n);
}
bool esp_http_client_is_complete_data_received(HttpClient* client) { return !truncated && (completeAtHeaders || client->at==body.size()); }
int esp_http_client_close(HttpClient*) { io(); return closeError; }
int esp_http_client_cleanup(HttpClient* client) {
    io(); ++cleans; if(failCleanup) return ESP_FAIL;
    delete client; --liveHandles; return ESP_OK;
}
static void online(std::uint32_t context) {
    StationObservation observation; observation.phase=StationPhase::Online; observation.attempt=1; observation.link=1;
    std::strcpy(observation.ssid,"sample-network"); observeControlContext(context,observation);
}
static ControlJob job(ControlOperation operation=ControlOperation::Status,std::uint32_t context=1) {
    static std::uint32_t sequence=0; ControlJob out; out.request=++sequence; out.context=context; out.operation=operation;
    std::strcpy(out.access.name,"sample"); std::strcpy(out.access.githubToken,"sample-token");
    std::strcpy(out.network,"sample-network"); out.hostObservedAt=now; return out;
}
static void runWorker() { CHECK(worker); try { worker(workerOwner); } catch(const WouldBlock&) {} }
static bool probeMode;
static unsigned probeBehavior;
static void probeAdapter(const ControlJob& input,ControlResult& result) {
    if(probeBehavior==0) { result.fault=ControlFault::Clock; result.nativeError=314; }
    else if(probeBehavior==1) { result.ok=true; online(input.context+1); }
    else { result.fault=ControlFault::Cleanup; result.nativeError=ESP_FAIL; }
}
static ControlResult execute(const ControlJob& input) {
    auto& port=nativeControlPort(); CHECK(port.submit(input)); CHECK(!port.submit(input));
    ControlResult result; CHECK(!port.poll(result)); runWorker(); CHECK(port.poll(result));
    CHECK(result.request==input.request && result.context==input.context && result.operation==input.operation);
    CHECK(!port.poll(result)); return result;
}
static void initialization_failure_releases_allocations_and_one_worker_owns_jobs() {
    CHECK(!nativeControlPort().submit(job()) && queueCalls==0);
    failQueueAt=queueCalls+1; CHECK(!initializeControlWorker() && queueAlive==0);
    failQueueAt=queueCalls+2; CHECK(!initializeControlWorker() && queueAlive==0);
    failQueueAt=0; taskFail=true; CHECK(!initializeControlWorker() && queueAlive==0);
    taskFail=false; CHECK(initializeControlWorker(probeMode?probeAdapter:nullptr) && queueAlive==2 && worker);
    const auto hasLevel=[](const char* tag) {
        return std::any_of(logLevels.begin(),logLevels.end(),[&](const auto& entry){return entry.first==tag && entry.second==ESP_LOG_WARN;});
    };
    CHECK(hasLevel("HTTP_CLIENT") && hasLevel("HTTP_HEADER"));
    const auto tasks=taskCalls; CHECK(initializeControlWorker(probeMode?probeAdapter:nullptr) && taskCalls==tasks);
}
static void fixed_authenticated_status_and_post_meaning_use_real_adapter_cleanup() {
    online(1); completeAtHeaders=true; auto result=execute(job()); completeAtHeaders=false;
    CHECK(result.ok && result.host==HostPhase::Running && result.http==200);
    CHECK(lastUrl=="https://api.github.com/user/codespaces/sample" && lastMethod==HTTP_METHOD_GET);
    CHECK(lastAuthorization=="Bearer sample-token" && lastVersion=="2026-03-10" && lastAccept=="application/vnd.github+json");
    CHECK(liveHandles==0 && cleans==1);
    result=execute(job(ControlOperation::Start,2)); CHECK(result.ok && result.host==HostPhase::Unknown);
    CHECK(lastUrl=="https://api.github.com/user/codespaces/sample/start" && lastMethod==HTTP_METHOD_POST && liveHandles==0);
}
static void changed_context_and_expired_stop_never_open_an_http_request() {
    online(3); auto request=job(ControlOperation::Stop,4); CHECK(nativeControlPort().submit(request));
    online(5); const auto before=opens; runWorker(); ControlResult result; CHECK(nativeControlPort().poll(result));
    CHECK(!result.ok && result.fault==ControlFault::Cancelled && opens==before);
    online(6); request=job(ControlOperation::Stop,7); CHECK(nativeControlPort().submit(request));
    now+=30001; runWorker(); CHECK(nativeControlPort().poll(result) && !result.ok && opens==before);
}
static void rate_advice_auth_and_redirects_remain_distinct() {
    online(8); responseStatus=403; headers={{"Retry-After","5"},{"X-RateLimit-Remaining","0"},{"x-ratelimit-reset",std::to_string(wall+120)}};
    body="{\"message\":\"rate limit exceeded\"}"; auto result=execute(job(ControlOperation::Status,8));
    CHECK(!result.ok && result.rateLimited && result.retryAfterMs==120000 && !result.authRejected);
    headers.clear(); body="{\"message\":\"Resource not accessible by token\"}";
    result=execute(job(ControlOperation::Status,8)); CHECK(result.authRejected && !result.rateLimited);
    responseStatus=302; body.clear(); const auto before=opens;
    result=execute(job(ControlOperation::Status,8)); CHECK(!result.ok && result.http==302 && opens==before+1);
    responseStatus=200; body="{\"state\":\"Available\"}";
}
static void bounded_body_json_and_missing_probe_cannot_fabricate_readiness() {
    online(9); for(const auto& invalid:{std::string("{\"state\":5}"),std::string("{\"state\":\"Available\"} trailing"),
        std::string("{\"state\":\"Available\",\"state\":\"Shutdown\"}"),
        std::string("{\"state\":\"Available\",\"nested\":")+std::string(40,'[')+"0"+std::string(40,']')+"}",std::string(24577,'x')}) {
        body=invalid; const auto result=execute(job(ControlOperation::Status,9)); CHECK(!result.ok && result.fault==ControlFault::BadResponse && liveHandles==0);
    }
    body="{\"state\":\"Available\"}"; truncated=true;
    auto result=execute(job(ControlOperation::Status,9)); CHECK(!result.ok && result.fault==ControlFault::BadResponse); truncated=false;
    body="{\"state\":\"Unrecognized\"}"; result=execute(job(ControlOperation::Status,9)); CHECK(result.ok && result.host==HostPhase::Unknown);
    result=execute(job(ControlOperation::Probe,9)); CHECK(!result.ok && result.fault==ControlFault::Unsupported);
}
static void context_change_during_body_and_failed_submission_release_no_false_facts() {
    online(11); body="{\"state\":\"Available\"}"; sendFail=true;
    CHECK(!nativeControlPort().submit(job(ControlOperation::Start,12))); sendFail=false;
    // A refused staged lifecycle must restore the old context for other jobs.
    auto result=execute(job(ControlOperation::Status,11)); CHECK(result.ok && liveHandles==0);
    duringRead=[] { online(12); }; result=execute(job(ControlOperation::Status,11));
    CHECK(!result.ok && result.fault==ControlFault::Cancelled && liveHandles==0);
    online(13); failInit=true; result=execute(job(ControlOperation::Status,13)); failInit=false;
    CHECK(!result.ok && result.fault==ControlFault::NoMemory && liveHandles==0);
    failHeader=true; closeError=ESP_FAIL; result=execute(job(ControlOperation::Status,13));
    failHeader=false; closeError=ESP_OK;
    CHECK(!result.ok && result.fault==ControlFault::Transport && result.nativeError==ESP_ERR_NO_MEM && liveHandles==0);
}
static void clock_and_cleanup_failures_cannot_be_reported_as_success() {
    online(10); wall=0; const auto before=opens; auto result=execute(job(ControlOperation::Status,10));
    CHECK(!result.ok && result.fault==ControlFault::Clock && opens==before && sntpCalls==1);
    result=execute(job(ControlOperation::Status,10)); CHECK(!result.ok && sntpCalls==1);
    wall=1800000000; body="{\"state\":\"Available\"}"; failCleanup=true;
    result=execute(job(ControlOperation::Status,10)); CHECK(!result.ok && result.fault==ControlFault::Cleanup);
    CHECK(nativeControlDiagnostic().quarantined && !nativeControlPort().submit(job(ControlOperation::Status,10)));
}
static void response_allocation_failure_closes_http_and_worker_can_recover() {
    online(14); body="{\"state\":\"Available\"}";
    refuseBody=true; auto result=execute(job(ControlOperation::Status,14)); refuseBody=false;
    CHECK(!result.ok && result.fault==ControlFault::NoMemory && result.nativeError==ESP_ERR_NO_MEM);
    CHECK(liveHandles==0 && !nativeControlDiagnostic().quarantined);
    result=execute(job(ControlOperation::Status,14));
    CHECK(result.ok && result.host==HostPhase::Running && liveHandles==0);
}
int main(int argc,char**) {
    probeMode=argc>1;
    initialization_failure_releases_allocations_and_one_worker_owns_jobs();
    if(probeMode) {
        online(1); wall=0; auto input=job(ControlOperation::Probe,1);
        CHECK(nativeControlPort().submit(input)); CHECK(controlJobCurrent(input));
        auto foreign=input; ++foreign.request; CHECK(!controlJobCurrent(foreign));
        runWorker(); ControlResult result; CHECK(nativeControlPort().poll(result));
        CHECK(!result.ok && result.fault==ControlFault::Clock && result.nativeError==314 && !sntpCalls);
        CHECK(!controlJobCurrent(input));
        wall=1800000000; probeBehavior=1; online(2); result=execute(job(ControlOperation::Probe,2));
        CHECK(!result.ok && result.fault==ControlFault::Cancelled);
        probeBehavior=2; online(4); result=execute(job(ControlOperation::Probe,4));
        CHECK(!result.ok && result.fault==ControlFault::Cleanup && result.manualRetry && nativeControlDiagnostic().quarantined);
        CHECK(!nativeControlPort().submit(job(ControlOperation::Status,4)));
        std::puts("Native control probe: current-job cancellation, probe-owned clock and cleanup quarantine passed (adapter I/O replay).");
        return 0;
    }
    fixed_authenticated_status_and_post_meaning_use_real_adapter_cleanup();
    changed_context_and_expired_stop_never_open_an_http_request();
    rate_advice_auth_and_redirects_remain_distinct();
    bounded_body_json_and_missing_probe_cannot_fabricate_readiness();
    context_change_during_body_and_failed_submission_release_no_false_facts();
    response_allocation_failure_closes_http_and_worker_can_recover();
    clock_and_cleanup_failures_cannot_be_reported_as_success();
    std::puts("Native control: 8 actual worker/HTTP/cJSON/clock/cleanup replay scenarios passed (simulated SDK I/O).");
}
