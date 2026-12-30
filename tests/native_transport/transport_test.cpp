#include "csos/desktop_transport.hpp"
#include "csos/desktop_probe.hpp"
#include "csos/desktop_inbox.hpp"
#include "csos/desktop_outbox.hpp"
#include "csos/desktop_handshake.hpp"
#include "csos/desktop_session.hpp"
#include "csos/desktop_audio.hpp"
#include "protocol_fixture.hpp"
#include "esp_websocket_client.h"
#include "esp_transport_ssl.h"
#include "esp_transport_ws.h"
#include <sys/socket.h>
#include <netinet/tcp.h>
#include <cerrno>
#include "fake_idf.hpp"
#include "csos/frame_trace_device.hpp"
#include "csos/rx_audio_episode_device.hpp"
#include "csos/media_telemetry_device.hpp"
#include "csos/input_telemetry_device.hpp"
#include "csos/board.hpp"
#if CONFIG_CSOS_FRAME_TRACE
#include "esp_app_trace.h"
#endif
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <utility>
#include <vector>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
esp_event_base_t WEBSOCKET_EVENTS="websocket";
static unsigned lockDepth;
#if CONFIG_CSOS_INPUT_TELEMETRY
namespace csos {
std::array<int,2> boardKeyboardPins(){CHECK(!lockDepth);return {8,9};}
KeypadFault keyboardFault(){return KeypadFault::None;}
}
#endif
#if CONFIG_CSOS_MEDIA_TELEMETRY
std::size_t heap_caps_get_free_size(unsigned){CHECK(!lockDepth);return 12345;}
std::size_t heap_caps_get_minimum_free_size(unsigned){CHECK(!lockDepth);return 11111;}
std::size_t heap_caps_get_largest_free_block(unsigned){CHECK(!lockDepth);return 9999;}
unsigned uxTaskGetStackHighWaterMark(void* task){CHECK(!task && !lockDepth);return 321;}
#endif
static std::uint32_t now=100;
#if CONFIG_CSOS_FRAME_TRACE
static std::string traceOutput;
esp_err_t esp_apptrace_write(esp_apptrace_dest_t dest,const void* bytes,std::uint32_t size,std::uint32_t timeout){
    CHECK(dest==ESP_APPTRACE_DEST_JTAG && !timeout && size<640 && !lockDepth);
    CHECK(desktopSessionSnapshot().phase==DesktopWorkerPhase::Released || desktopSessionSnapshot().phase==DesktopWorkerPhase::Idle);
    traceOutput.append(static_cast<const char*>(bytes),size);return ESP_OK;
}
static void checkAckTrace(bool failed){
#if CONFIG_CSOS_INPUT_TELEMETRY
    inputTelemetrySession(now,0,RemoteMode::Type);
    CHECK(traceOutput.find(failed?"control_queued=3 control_submitted=1 ":"control_queued=3 control_submitted=3 ")!=std::string::npos);
#endif
    now+=4000;rxEpisodeService();
    CHECK(traceOutput.find("[RXGAP]")==std::string::npos); // Old episode was reset by the actual worker.
#if CONFIG_CSOS_MEDIA_TELEMETRY
    mediaTelemetryService({},0,0);
    CHECK(traceOutput.find("draw_us=0 frames=0 tiles=0")!=std::string::npos);
    CHECK(traceOutput.find("ws_poll_max_us=unknown ws_data_callbacks=")!=std::string::npos);
    CHECK(traceOutput.find("ws_data_callbacks=0\n")==std::string::npos);
#endif
    CHECK(frameTraceDump());
    CHECK(traceOutput.find(failed?"tx_stats,2,1,1,0,0,0\n":"tx_stats,2,2,0,0,0,0\n")!=std::string::npos);
    CHECK(traceOutput.find("ack_tx,4,")!=std::string::npos);
    const auto at=traceOutput.find("ack_tx,8,");CHECK(at!=std::string::npos);
    unsigned started,duration,status;
    CHECK(std::sscanf(traceOutput.c_str()+at,"ack_tx,8,%u,%u,%u",&started,&duration,&status)==3);
    CHECK(status==(failed?2u:1u));
}
#endif
static bool mediaTest=false,mediaCleanupFailure=false,mediaStopped=false;
static unsigned mediaRecords=0,mediaCloses=0;
namespace csos {
bool receiveDesktopAudio(DesktopRecordContext context,const DesktopRecordHeader& record,const std::uint8_t* bytes,std::size_t size) {
    CHECK(mediaTest && (record.kind=='a' || record.kind=='i' || record.kind=='S'));
    CHECK(validateDesktopSmallRecord(record,bytes,size,DesktopRecordDirection::FromHost,context));
    if(record.kind=='S')rxEpisodeAudio();
    ++mediaRecords;return true;
}
bool requestDesktopAudioStop(DesktopOutboxToken token){if(mediaTest){CHECK(token.session==0x12345678 && token.generation);mediaStopped=true;}return true;}
DesktopAudioClose closeDesktopAudio(DesktopOutboxToken token){
    if(!mediaTest)return DesktopAudioClose::Released;
    CHECK(mediaStopped && token.session==0x12345678 && token.generation);
    if(++mediaCloses<=2)return DesktopAudioClose::Busy;
    return mediaCleanupFailure?DesktopAudioClose::Fault:DesktopAudioClose::Released;
}
}
void fakeEnter() { ++lockDepth; }
void fakeExit() { CHECK(lockDepth); --lockDepth; }
static void io() { CHECK(!lockDepth); }
struct Queue { unsigned capacity,size; std::deque<std::vector<std::uint8_t>> items; };
static bool failSessionQueue=false,failSessionTask=false;
static TaskFunction_t sessionWorker=nullptr;
static void* sessionOwner=nullptr;
struct WouldBlock {};
QueueHandle_t xQueueCreate(unsigned count,unsigned size) {
    io(); CHECK((count==8 && size==sizeof(DesktopReceivedRecord)) || (count==1 && size==sizeof(DesktopSessionJob)));
    if(count==1 && failSessionQueue) return nullptr;
    return new Queue{count,size,{}};
}
int xTaskCreatePinnedToCore(TaskFunction_t task,const char*,std::uint32_t stack,void* context,unsigned priority,TaskHandle_t*,int core) {
    io(); CHECK(stack==8192 && priority==5 && core==0);
    if(failSessionTask) return 0;
    CHECK(!sessionWorker); sessionWorker=task; sessionOwner=context; return pdPASS;
}
void vQueueDelete(QueueHandle_t queue) { io(); delete queue; }
int xQueueSend(QueueHandle_t queue,const void* bytes,TickType_t wait) {
    io(); CHECK(!wait); if(queue->items.size()==queue->capacity) return 0;
    const auto* data=static_cast<const std::uint8_t*>(bytes); queue->items.emplace_back(data,data+queue->size); return pdTRUE;
}
int xQueueReceive(QueueHandle_t queue,void* bytes,TickType_t wait) {
    io(); CHECK(!wait || wait==portMAX_DELAY);
    if(queue->items.empty()) { if(wait==portMAX_DELAY) throw WouldBlock{}; return 0; }
    std::memcpy(bytes,queue->items.front().data(),queue->size); queue->items.pop_front(); return pdTRUE;
}
static unsigned inboxAllocations=0;
static void* outboxStorage=nullptr;
static bool failOutboxAllocation=false,failFinalSessionWrite=false;
void* heap_caps_malloc(std::size_t size,unsigned caps) {
    io(); CHECK(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
    if(size==sizeof(DesktopUplink)) { CHECK(!outboxStorage); return failOutboxAllocation?nullptr:(outboxStorage=std::malloc(size)); }
    CHECK(size==8192); ++inboxAllocations; return std::malloc(size);
}
void heap_caps_free(void* bytes) {
    io(); if(bytes==outboxStorage) outboxStorage=nullptr;
    else { CHECK(inboxAllocations); --inboxAllocations; }
    std::free(bytes);
}
static TaskHandle_t current=reinterpret_cast<void*>(1);
TaskHandle_t xTaskGetCurrentTaskHandle() { return current; }
static void (*duringDelay)()=nullptr;
void vTaskDelay(TickType_t ticks) { now+=ticks; if(duringDelay) { auto hook=duringDelay; duringDelay=nullptr; hook(); } }
std::int64_t esp_timer_get_time() { return std::int64_t(now)*1000; }
static std::int64_t wall=1800000000;
int gettimeofday(timeval* value,void*) { value->tv_sec=wall; return 0; }
static int clockInitError=ESP_OK,clockWaitError=ESP_ERR_TIMEOUT;
static unsigned clockInits,clockWaits;
static void (*duringClock)()=nullptr;
int esp_netif_sntp_init(const esp_sntp_config_t* config) {
    io(); ++clockInits; CHECK(config->start && config->wait_for_sync && config->num_of_servers==2);
    CHECK(std::strcmp(config->servers[0],"pool.ntp.org")==0 && std::strcmp(config->servers[1],"time.cloudflare.com")==0);
    return clockInitError;
}
int esp_netif_sntp_sync_wait(TickType_t wait) {
    io(); CHECK(wait>0 && wait<=20); ++clockWaits; now+=wait;
    if(duringClock) duringClock();
    return clockWaitError;
}
int esp_crt_bundle_attach(void*) { return ESP_OK; }
static std::vector<std::pair<std::string,int>> logLevels;
void esp_log_level_set(const char* tag,esp_log_level_t level) { io(); logLevels.emplace_back(tag,level); }
struct StreamBuffer { std::size_t capacity; std::deque<std::uint8_t> bytes; };
static bool failBuffer;
static unsigned buffers,bufferCreates,waits;
static void (*duringWait)()=nullptr;
StreamBufferHandle_t xStreamBufferCreate(std::size_t capacity,std::size_t trigger) {
    io(); ++bufferCreates; CHECK(trigger==1); if(failBuffer) return nullptr;
    ++buffers; return new StreamBuffer{capacity,{}};
}
void vStreamBufferDelete(StreamBufferHandle_t buffer) { io(); CHECK(buffer); --buffers; delete buffer; }
std::size_t xStreamBufferSend(StreamBufferHandle_t buffer,const void* data,std::size_t size,TickType_t wait) {
    io(); CHECK(wait<=10); auto count=std::min(size,buffer->capacity-buffer->bytes.size());
    if(!count && wait) {
        ++waits; now+=wait;
        if(duringWait) { auto hook=duringWait; duringWait=nullptr; hook(); }
        count=std::min(size,buffer->capacity-buffer->bytes.size());
    }
    const auto* bytes=static_cast<const std::uint8_t*>(data);
    buffer->bytes.insert(buffer->bytes.end(),bytes,bytes+count); return count;
}
std::size_t xStreamBufferReceive(StreamBufferHandle_t buffer,void* data,std::size_t size,TickType_t wait) {
#if CONFIG_CSOS_FRAME_TRACE
    if(mediaTest)size=std::min(size,std::size_t(7)); // Actual parser sees fragmented S payloads.
#endif
    io(); CHECK(!wait); const auto count=std::min(size,buffer->bytes.size());
    auto* bytes=static_cast<std::uint8_t*>(data);
    for(std::size_t i=0;i<count;++i) { bytes[i]=buffer->bytes.front(); buffer->bytes.pop_front(); }
    return count;
}
struct esp_websocket_client {
    esp_websocket_client_config_t config{}; esp_event_handler_t callback=nullptr; void* argument=nullptr;
};
static esp_websocket_client clientStorage;
struct esp_transport_item_t { bool live=false,bundle=false;int port=0;std::string path,protocol,headers,auth; } tlsStorage,wsStorage;
static int policySocket=41,policyNoDelay=0;
static bool failTlsTransport=false,failWsTransport=false,failWsConfig=false,failSetOption=false,failGetOption=false,wrongOption=false;
static void (*duringSocketOption)()=nullptr;
static bool failInit;
static int registerError=ESP_OK,startError=ESP_OK,destroyError=ESP_OK,sendResult=-2;
static unsigned inits,starts,destroys,liveClients,sends;
static unsigned platformHeaderWipes;
extern "C" void __real_mbedtls_platform_zeroize(void*,std::size_t);
extern "C" void __wrap_mbedtls_platform_zeroize(void* data,std::size_t size) {
    constexpr char prefix[]="X-GitHub-Token: ";
    const bool header=size>=sizeof prefix && std::memcmp(data,prefix,sizeof prefix-1)==0;
    __real_mbedtls_platform_zeroize(data,size);
    if(header) {
        const auto* bytes=static_cast<const unsigned char*>(data);
        CHECK(std::all_of(bytes,bytes+size,[](unsigned char value){return value==0;}));
        ++platformHeaderWipes;
    }
}

static std::string configuredHost,configuredUser,configuredPassword,configuredHeaders,sent;
static void (*duringDestroy)()=nullptr;
static void (*duringStart)()=nullptr;
static void (*duringSend)(const char*,int)=nullptr;
extern "C" esp_websocket_client_handle_t esp_websocket_client_init(const esp_websocket_client_config_t* config) {
    io(); ++inits; if(failInit) return nullptr;
    CHECK(!liveClients); ++liveClients; clientStorage={*config,nullptr,nullptr};
    configuredHost=config->host; configuredUser=config->username; configuredPassword=config->password;
    // The pinned SDK duplicates config.headers during init, before begin returns.
    configuredHeaders=config->headers?config->headers:"";
    clientStorage.config.headers=configuredHeaders.empty()?nullptr:configuredHeaders.c_str();
    return &clientStorage;
}
extern "C" int esp_websocket_register_events(esp_websocket_client_handle_t client,esp_websocket_event_id_t event,esp_event_handler_t callback,void* argument) {
    io(); CHECK(event==WEBSOCKET_EVENT_ANY); if(registerError!=ESP_OK) return registerError;
    client->callback=callback; client->argument=argument; return ESP_OK;
}
extern "C" int esp_websocket_client_start(esp_websocket_client_handle_t) {
    io(); ++starts; if(startError==ESP_OK && duringStart) duringStart(); return startError;
}
extern "C" int esp_websocket_client_destroy(esp_websocket_client_handle_t client) {
    io(); CHECK(current==reinterpret_cast<void*>(1)); CHECK(client==&clientStorage); ++destroys;
    if(duringDestroy) { auto hook=duringDestroy; duringDestroy=nullptr; hook(); }
    if(destroyError!=ESP_OK) return destroyError;
    CHECK(liveClients); --liveClients; return ESP_OK;
}
extern "C" int esp_websocket_client_send_bin(esp_websocket_client_handle_t client,const char* bytes,int size,TickType_t timeout) {
    io(); CHECK(current==reinterpret_cast<void*>(1) && client==&clientStorage && timeout<=8000);
    ++sends; if(sendResult!=-2) return sendResult;
    sent.append(bytes,size); if(duringSend) duringSend(bytes,size); return size;
}
static auto& transport=nativeDesktopTransport();
extern "C" esp_transport_handle_t esp_transport_ssl_init() {
    io();if(failTlsTransport)return nullptr;CHECK(!tlsStorage.live);tlsStorage={};tlsStorage.live=true;policyNoDelay=0;return &tlsStorage;
}
extern "C" esp_transport_handle_t esp_transport_ws_init(esp_transport_handle_t parent) {
    io();CHECK(parent==&tlsStorage && tlsStorage.live);if(failWsTransport)return nullptr;
    CHECK(!wsStorage.live);wsStorage={};wsStorage.live=true;return &wsStorage;
}
extern "C" void esp_transport_ssl_crt_bundle_attach(esp_transport_handle_t handle,esp_err_t (*attach)(void*)) {
    io();CHECK(handle==&tlsStorage && tlsStorage.live && attach==esp_crt_bundle_attach);tlsStorage.bundle=true;
}
extern "C" esp_err_t esp_transport_set_default_port(esp_transport_handle_t handle,int port) {
    io();CHECK((handle==&tlsStorage || handle==&wsStorage) && port==443);static_cast<esp_transport_item_t*>(handle)->port=port;return ESP_OK;
}
extern "C" esp_err_t esp_transport_ws_set_config(esp_transport_handle_t handle,const esp_transport_ws_config_t* config) {
    io();CHECK(handle==&wsStorage && wsStorage.live && config && config->propagate_control_frames);
    if(failWsConfig)return ESP_ERR_NO_MEM;
    wsStorage.path=config->ws_path;wsStorage.protocol=config->sub_protocol;
    wsStorage.headers=config->headers?config->headers:"";wsStorage.auth=config->auth?config->auth:"";return ESP_OK;
}
extern "C" esp_err_t esp_transport_destroy(esp_transport_handle_t handle) {
    io();CHECK(!liveClients);
    if(handle==&wsStorage){CHECK(wsStorage.live);wsStorage={};}
    else {CHECK(handle==&tlsStorage && tlsStorage.live && !wsStorage.live);tlsStorage={};}
    return ESP_OK;
}
extern "C" int esp_transport_get_socket(esp_transport_handle_t handle) {
    io();CHECK(handle==&tlsStorage && tlsStorage.live);return policySocket;
}
extern "C" int setsockopt(int fd,int level,int option,const void* value,socklen_t size) {
    io();CHECK(fd==policySocket && fd>=0 && level==IPPROTO_TCP && option==TCP_NODELAY && size==sizeof(int));
    if(failSetOption){errno=EIO;return -1;}
    policyNoDelay=*static_cast<const int*>(value);if(duringSocketOption){auto call=duringSocketOption;duringSocketOption=nullptr;call();}return 0;
}
extern "C" int getsockopt(int fd,int level,int option,void* value,socklen_t* size) {
    io();CHECK(fd==policySocket && level==IPPROTO_TCP && option==TCP_NODELAY && size && *size==sizeof(int));
    if(failGetOption){errno=EIO;return -1;}
    *static_cast<int*>(value)=wrongOption?0:policyNoDelay;return 0;
}
static constexpr auto Connected=DesktopTransportState::Connected,Failed=DesktopTransportState::Failed;
static void event(int id,esp_websocket_event_data_t data={}) {
    CHECK(clientStorage.callback); data.client=&clientStorage; data.user_context=clientStorage.config.user_context;
    auto previous=current; current=reinterpret_cast<void*>(3);
    clientStorage.callback(clientStorage.argument,WEBSOCKET_EVENTS,id,&data); current=previous;
}
static void chunk(const std::string& bytes,int total=-1,int offset=0,bool fin=true,int opcode=2) {
    esp_websocket_event_data_t data{}; data.data_ptr=bytes.data(); data.data_len=static_cast<int>(bytes.size());
    data.payload_len=total<0?data.data_len:total; data.payload_offset=offset; data.fin=fin; data.op_code=static_cast<std::uint8_t>(opcode);
    event(WEBSOCKET_EVENT_DATA,data);
}
static bool open() { return transport.begin("example-8089.app.github.dev","service","secret"); }
static void connect() { CHECK(open()); event(WEBSOCKET_EVENT_CONNECTED); CHECK(transport.snapshot().state==Connected); }
static void closeClean() { CHECK(transport.close()); CHECK(!liveClients && !buffers && !tlsStorage.live && !wsStorage.live); }
static std::string read(std::size_t capacity=4096) {
    std::vector<std::uint8_t> bytes(capacity); const auto size=transport.read(bytes.data(),bytes.size());
    return std::string(bytes.begin(),bytes.begin()+size);
}
static void fill() { for(unsigned i=0;i<4;++i) chunk(std::string(1024,char('a'+i))); }


static bool probeCurrent=true;
bool csos::controlJobCurrent(const ControlJob& job) { return probeCurrent && job.request==7 && job.context==9; }
static ControlJob probeJob() {
    ControlJob job; job.operation=ControlOperation::Probe; job.request=7; job.context=9;
    std::strcpy(job.access.name,"example"); std::strcpy(job.access.serviceUser,"service");
    std::strcpy(job.access.githubToken,"probe-platform");
    std::strcpy(job.access.servicePassword,"secret"); std::strcpy(job.access.desktopPin,"fixture-pin"); return job;
}
static void probePeer() {
    duringStart=[] { CHECK(configuredHeaders=="X-GitHub-Token: probe-platform\r\n"); event(WEBSOCKET_EVENT_CONNECTED); chunk(std::string(challenge.begin(),challenge.end())); };
    duringSend=[](const char* bytes,int size) {
        CHECK(size==54 && std::equal(probe_reply.begin(),probe_reply.end(),reinterpret_cast<const std::uint8_t*>(bytes)));
        chunk(std::string(probe_acceptance.begin(),probe_acceptance.end()));
    };
}
static ControlResult runProbe() { ControlResult result; nativeDesktopProbe(probeJob(),result); return result; }
static void ownerDuringWait() {
    auto previous=current; current=reinterpret_cast<void*>(1);
    const std::uint8_t release[]{'K',0}; CHECK(transport.write(release,sizeof release,20));
    CHECK(read(1024)==std::string(1024,'a')); current=previous;
}
static unsigned scenarios;
static void pass(const char* name) { ++scenarios; std::printf("PASS %s\n",name); }
static void closeSessionFixture() {
        const auto status=desktopSessionSnapshot(); CHECK(status.phase==DesktopWorkerPhase::Streaming);
        CHECK(status.session==0x12345678 && status.acceptance.role==DesktopRole::Desktop && desktopSessionCurrent(status.token));
        auto stale=status.token; ++stale.attempt;
        CHECK(!requestDesktopClose(stale) && !finishDesktopClose(stale));
        current=reinterpret_cast<void*>(4);
        CHECK(requestDesktopClose(status.token) && !desktopSessionCurrent(status.token));
        CHECK(desktopSessionSnapshot().phase==DesktopWorkerPhase::Closing && liveClients==1);
        const std::uint8_t release[]{0,0};
#if CONFIG_CSOS_FRAME_TRACE
        const std::uint8_t ack[]{8,0,0,0};
        CHECK(queueDesktopCommand(status.outbox,'A',ack,4,now)==DesktopOutboxResult::Queued);
#endif
        CHECK(queueDesktopCommand(status.outbox,'B',release,2,now)==DesktopOutboxResult::Queued);
        if(failFinalSessionWrite) sendResult=1;
        CHECK(finishDesktopClose(status.token)); current=reinterpret_cast<void*>(1);
    }
void sessionChecks(bool quarantine=false,bool shortWrite=false) {
    inputTelemetryBegin(now);
    mediaDraw(777); // Actual new worker must discard the prior session's counters.
#if CONFIG_CSOS_RX_EPISODES
    rxEpisodeAudio();now+=100;rxEpisodeAudio();
#endif
#if CONFIG_CSOS_FRAME_TRACE
    // The real worker must reset this old episode before its new producers.
    frameTraceAudio(17);
    const std::uint8_t oldAck[]{'A',0,4,0,0x78,0x56,0x34,0x12,12,0,0,0};
    frameTraceBatch({0x12345678,127},oldAck,sizeof oldAck,0,true);
#endif
    if(quarantine) destroyError=ESP_FAIL;
    failFinalSessionWrite=shortWrite;
    failSessionQueue=true; CHECK(!initializeDesktopSessionWorker()); failSessionQueue=false;
    failSessionTask=true; CHECK(!initializeDesktopSessionWorker()); failSessionTask=false;
    CHECK(initializeDesktopSessionWorker() && sessionWorker && desktopSessionSnapshot().initialized);
    DesktopSessionJob job; job.token={1,7}; job.link=10;
    std::strcpy(job.access.name,"example"); std::strcpy(job.access.serviceUser,"user");
    std::strcpy(job.access.githubToken,"session-platform");
    std::strcpy(job.access.servicePassword,"password"); std::strcpy(job.access.desktopPin,"fixture-pin");
    CHECK(!submitDesktopSession(job)); observeDesktopSession(job.token,true,job.link);
    CHECK(submitDesktopSession(job) && !submitDesktopSession(job));
    duringStart=[] { CHECK(configuredHeaders=="X-GitHub-Token: session-platform\r\n"); event(WEBSOCKET_EVENT_CONNECTED); chunk(std::string(challenge.begin(),challenge.end())); };
    duringSend=[](const char* bytes,int size) {
        if(size==54) {
            CHECK(!std::memcmp(bytes,desktop_reply.data(),desktop_reply.size()));
            chunk(std::string(desktop_acceptance.begin(),desktop_acceptance.end()));
        }
    };
#if CONFIG_CSOS_FRAME_TRACE
    duringDelay=[] {
        const auto status=desktopSessionSnapshot();CHECK(status.phase==DesktopWorkerPhase::Streaming);
        current=reinterpret_cast<void*>(4);const std::uint8_t ack[]{4,0,0,0};
        CHECK(queueDesktopCommand(status.outbox,'A',ack,4,now)==DesktopOutboxResult::Queued);
        current=reinterpret_cast<void*>(1);duringDelay=closeSessionFixture;
    };
#else
    duringDelay=closeSessionFixture;
#endif
    try { sessionWorker(sessionOwner); } catch(const WouldBlock&) {}
    const auto status=desktopSessionSnapshot();
    if(quarantine) {
        CHECK(status.phase==DesktopWorkerPhase::Quarantined && status.fault==DesktopSessionFault::Cleanup
            && status.transport.state==DesktopTransportState::Quarantined && status.transport.nativeError==ESP_FAIL);
        CHECK(liveClients==1 && buffers==1 && !inboxAllocations && !outboxStorage);
        if(shortWrite)CHECK(status.firstFault==DesktopSessionFault::Transmit && status.transportCause.fault==DesktopTransportFault::Write);
        CHECK(!submitDesktopSession(job) && !acknowledgeDesktopRelease(job.token) && !initializeDesktopSessionWorker());
#if CONFIG_CSOS_FRAME_TRACE
        CHECK(traceOutput.empty());
#endif
        pass("actual worker retains uncertain callback lifetime and never publishes Released after failed SDK destruction"); return;
    }
    if(shortWrite) {
        CHECK(status.phase==DesktopWorkerPhase::Released && status.fault==DesktopSessionFault::Transmit
            && status.transport.fault==DesktopTransportFault::Write);
        CHECK(!liveClients && !buffers && !inboxAllocations && !outboxStorage);
#if CONFIG_CSOS_FRAME_TRACE
        checkAckTrace(true);
#endif
        pass("actual worker reports a short final essential write while proving cleanup independently"); return;
    }
    CHECK(status.phase==DesktopWorkerPhase::Released && status.fault==DesktopSessionFault::None);
    CHECK(!liveClients && !buffers && !inboxAllocations && !outboxStorage && !lockDepth);
    CHECK(!submitDesktopSession(job)); auto stale=job.token; ++stale.attempt;
    CHECK(!acknowledgeDesktopRelease(stale) && acknowledgeDesktopRelease(job.token));
    CHECK(desktopSessionSnapshot().phase==DesktopWorkerPhase::Idle);
#if CONFIG_CSOS_FRAME_TRACE
    checkAckTrace(false);
    CHECK(traceOutput.find("audio_stats,0,0,0,0,0,0\n")!=std::string::npos);
#endif
    pass("actual serial session worker authenticates and drains release only after matching application cleanup barrier");
}
static void idleSessionApp() {
    const auto status=desktopSessionSnapshot();
    if(status.phase==DesktopWorkerPhase::Streaming) {
        CHECK(status.receiveSampled && status.receivedBytes==0);
        CHECK(now-status.receiveSampleAt<=1000);
        duringDelay=idleSessionApp;return;
    }
    CHECK(status.phase==DesktopWorkerPhase::Closing && status.fault==DesktopSessionFault::ReceiveTimeout);
    CHECK(!desktopSessionCurrent(status.token));
    CHECK(finishDesktopClose(status.token));
}
void sessionIdleChecks() {
    CHECK(initializeDesktopSessionWorker());
    DesktopSessionJob job; job.token={1,7}; job.link=10;
    std::strcpy(job.access.name,"example"); std::strcpy(job.access.serviceUser,"user");
    std::strcpy(job.access.servicePassword,"password"); std::strcpy(job.access.desktopPin,"fixture-pin");
    observeDesktopSession(job.token,true,job.link); CHECK(submitDesktopSession(job));
    duringStart=[] { event(WEBSOCKET_EVENT_CONNECTED); chunk(std::string(challenge.begin(),challenge.end())); };
    duringSend=[](const char*,int size) { if(size==54) chunk(std::string(desktop_acceptance.begin(),desktop_acceptance.end())); };
    duringDelay=idleSessionApp;
    try { sessionWorker(sessionOwner); } catch(const WouldBlock&) {}
    CHECK(desktopSessionSnapshot().phase==DesktopWorkerPhase::Released && !liveClients && !buffers && !inboxAllocations && !outboxStorage);
    CHECK(sends==4); // proof plus P at2/4/6s; no false image ACK
    pass("actual worker enforces eight-second receive idle with two-second P and disables presentation during fault cleanup");
}
void sessionPeerChecks(bool cleanupFailure=false) {
    if(cleanupFailure)destroyError=ESP_FAIL;
    CHECK(initializeDesktopSessionWorker());
    DesktopSessionJob job; job.token={1,7}; job.link=10;
    std::strcpy(job.access.name,"example"); std::strcpy(job.access.serviceUser,"user");
    std::strcpy(job.access.servicePassword,"password"); std::strcpy(job.access.desktopPin,"fixture-pin");
    observeDesktopSession(job.token,true,job.link); CHECK(submitDesktopSession(job));
    duringStart=[] { event(WEBSOCKET_EVENT_CONNECTED); chunk(std::string(challenge.begin(),challenge.end())); };
    duringSend=[](const char*,int size) {
        if(size!=54) return;
        std::string incoming(desktop_acceptance.begin(),desktop_acceptance.end());
        for(unsigned i=0;i<9;++i) incoming.append("H\0\0\0\x78\x56\x34\x12",8);
        incoming.append("X\0\1\0\x78\x56\x34\x12\2",9); chunk(incoming);
    };
    duringDelay=[] {
        const auto status=desktopSessionSnapshot();
        CHECK(status.phase==DesktopWorkerPhase::Closing && status.fault==DesktopSessionFault::Peer && status.goodbye==2);
        CHECK(!desktopSessionCurrent(status.token) && finishDesktopClose(status.token));
    };
    try { sessionWorker(sessionOwner); } catch(const WouldBlock&) {}
    const auto status=desktopSessionSnapshot();
    CHECK(status.firstFault==DesktopSessionFault::Peer);
    CHECK(status.phase==(cleanupFailure?DesktopWorkerPhase::Quarantined:DesktopWorkerPhase::Released) && status.goodbye==2 && !inboxAllocations && !outboxStorage);
    CHECK(liveClients==(cleanupFailure?1u:0u) && buffers==(cleanupFailure?1u:0u));
    if(cleanupFailure)CHECK(status.fault==DesktopSessionFault::Cleanup);
    CHECK(sends==1); // only proof, no frame ACK/presence from a closed session
    CHECK(status.receiveSampled && status.receivedBytes==81);
    pass("actual worker owns heartbeat and typed goodbye instead of filling the application image queue");
}
static DesktopReceivedRecord heldImage;
static void heldLeaseApp() {
    const auto status=desktopSessionSnapshot(); current=reinterpret_cast<void*>(4);
    if(status.phase==DesktopWorkerPhase::Streaming) {
        DesktopReceivedRecord second;
        CHECK(takeDesktopRecord(heldImage) && takeDesktopRecord(second));
        std::size_t size=0; const auto* bytes=desktopImageBytes(heldImage.lease,size);
        CHECK(size==3 && !std::memcmp(bytes,"abc",3) && releaseDesktopImage(second.lease));
        const std::uint8_t release[]{0,0};
        CHECK(queueDesktopCommand(status.outbox,'B',release,2,now)==DesktopOutboxResult::Queued);
        CHECK(requestDesktopClose(status.token) && finishDesktopClose(status.token));
        duringDelay=heldLeaseApp;
    } else {
        CHECK(status.phase==DesktopWorkerPhase::Closing && inboxAllocations==2 && liveClients==1);
        CHECK(!desktopSessionCurrent(status.token) && releaseDesktopImage(heldImage.lease));
    }
    current=reinterpret_cast<void*>(1);
}
void sessionPressureChecks() {
    CHECK(initializeDesktopSessionWorker());
    DesktopSessionJob job; job.token={1,7}; job.link=10;
    std::strcpy(job.access.name,"example"); std::strcpy(job.access.serviceUser,"user");
    std::strcpy(job.access.servicePassword,"password"); std::strcpy(job.access.desktopPin,"fixture-pin");
    observeDesktopSession(job.token,true,job.link); CHECK(submitDesktopSession(job));
    duringStart=[] { event(WEBSOCKET_EVENT_CONNECTED); chunk(std::string(challenge.begin(),challenge.end())); };
    duringSend=[](const char*,int size) {
        if(size!=54) return;
        const std::string tile("T\0\x0f\0\x78\x56\x34\x12\0\0\0\0\x10\0\x10\0\x03\0\0\0" "abc",23);
        chunk(std::string(desktop_acceptance.begin(),desktop_acceptance.end())+tile+tile+tile);
    };
    duringDelay=heldLeaseApp;
    try { sessionWorker(sessionOwner); } catch(const WouldBlock&) {}
    const auto status=desktopSessionSnapshot();
    CHECK(status.phase==DesktopWorkerPhase::Released && status.fault==DesktopSessionFault::None);
    CHECK(sends==2 && sent.size()==64 && sent[54]=='B' && !inboxAllocations && !outboxStorage && !liveClients && !buffers);
    pass("actual worker sends final essential release under two-slot pressure and retains a late application image lease until observed release");
}
static bool changeObservedLink=false;
static void cancelledSessionApp() {
    const auto status=desktopSessionSnapshot();
    if(status.phase==DesktopWorkerPhase::Streaming) {
        observeDesktopSession(status.token,changeObservedLink,changeObservedLink?11:0);
        CHECK(!desktopSessionCurrent(status.token)); duringDelay=cancelledSessionApp; return;
    }
    CHECK(status.phase==DesktopWorkerPhase::Closing && status.fault==DesktopSessionFault::Cancelled);
    CHECK(finishDesktopClose(status.token));
}
void sessionCancelledChecks(bool changedLink) {
    changeObservedLink=changedLink; CHECK(initializeDesktopSessionWorker());
    DesktopSessionJob job; job.token={1,7}; job.link=10;
    std::strcpy(job.access.name,"example"); std::strcpy(job.access.serviceUser,"user");
    std::strcpy(job.access.servicePassword,"password"); std::strcpy(job.access.desktopPin,"fixture-pin");
    observeDesktopSession(job.token,true,job.link); CHECK(submitDesktopSession(job));
    duringStart=[] { event(WEBSOCKET_EVENT_CONNECTED); chunk(std::string(challenge.begin(),challenge.end())); };
    duringSend=[](const char*,int size) { if(size==54) chunk(std::string(desktop_acceptance.begin(),desktop_acceptance.end())); };
    duringDelay=cancelledSessionApp;
    try { sessionWorker(sessionOwner); } catch(const WouldBlock&) {}
    CHECK(desktopSessionSnapshot().phase==DesktopWorkerPhase::Released && !liveClients && !buffers && !inboxAllocations && !outboxStorage);
    pass(changedLink?"actual observed link replacement invalidates session before any stale presentation"
        :"actual observed offline state cancels session while preserving application cleanup barrier");
}
void sessionStartupChecks(bool busy) {
    if(busy) { connect(); chunk("probe-owned"); }
    else failOutboxAllocation=true;
    CHECK(initializeDesktopSessionWorker());
    DesktopSessionJob job; job.token={1,7}; job.link=10;
    std::strcpy(job.access.name,"example"); std::strcpy(job.access.serviceUser,"user");
    std::strcpy(job.access.servicePassword,"password"); std::strcpy(job.access.desktopPin,"fixture-pin");
    observeDesktopSession(job.token,true,job.link); CHECK(submitDesktopSession(job));
    duringStart=[] { event(WEBSOCKET_EVENT_CONNECTED); chunk(std::string(challenge.begin(),challenge.end())); };
    duringSend=[](const char*,int size) { if(size==54) chunk(std::string(desktop_acceptance.begin(),desktop_acceptance.end())); };
    duringDelay=[] { const auto status=desktopSessionSnapshot(); CHECK(status.phase==DesktopWorkerPhase::Closing && !desktopSessionCurrent(status.token)); CHECK(finishDesktopClose(status.token)); };
    try { sessionWorker(sessionOwner); } catch(const WouldBlock&) {}
    const auto status=desktopSessionSnapshot();
    CHECK(status.phase==DesktopWorkerPhase::Released && status.fault==(busy?DesktopSessionFault::Busy:DesktopSessionFault::NoMemory));
    CHECK(!inboxAllocations && !outboxStorage);
    if(busy) { CHECK(liveClients==1 && buffers==1 && read()=="probe-owned"); closeClean(); }
    else CHECK(!liveClients && !buffers);
    pass(busy?"desktop worker cannot close a previously owned probe stream when begin refuses ownership"
        :"partial session outbox allocation failure releases both image slots before native release");
}
static void mediaSessionStep() {
        const auto status=desktopSessionSnapshot();CHECK(status.phase==DesktopWorkerPhase::Streaming);
#if CONFIG_CSOS_RX_EPISODES
        if(mediaRecords==13) {
            now+=100;
            const char header[]{'S',0,char(242),0,0x78,0x56,0x34,0x12};
            chunk(std::string(header,8)+std::string("\xf0\0",2)+std::string(240,char(128)));
            duringDelay=mediaSessionStep;return;
        }
        CHECK(mediaRecords==14);
#else
        CHECK(mediaRecords==13);DesktopReceivedRecord unused;CHECK(!takeDesktopRecord(unused));
#endif
        CHECK(requestDesktopClose(status.token) && finishDesktopClose(status.token));
    }
void sessionMediaChecks(bool cleanupFailure) {
#if CONFIG_CSOS_FRAME_TRACE
    frameTraceAudio(17);
#endif
    mediaTest=true;mediaCleanupFailure=cleanupFailure;
    CHECK(initializeDesktopSessionWorker());
    DesktopSessionJob job;job.token={1,7};job.link=10;job.capabilities=63;
    std::strcpy(job.access.name,"example");std::strcpy(job.access.serviceUser,"user");
    std::strcpy(job.access.servicePassword,"password");std::strcpy(job.access.desktopPin,"fixture-pin");
    observeDesktopSession(job.token,true,job.link);CHECK(submitDesktopSession(job));
    duringStart=[] {event(WEBSOCKET_EVENT_CONNECTED);chunk(std::string(challenge.begin(),challenge.end()));};
    duringSend=[](const char*,int size) {
        if(size!=54)return;
        std::string incoming(desktop_acceptance.begin(),desktop_acceptance.end());incoming[13]=63;
        const auto add=[&](char kind,const std::string& payload){
            const char header[]{kind,0,char(payload.size()),char(payload.size()>>8),0x78,0x56,0x34,0x12};
            incoming.append(header,8);incoming+=payload;
        };
        for(unsigned n=0;n<11;++n)add('a',std::string("\5\xe0\x2e\1\0",5));
        add('i',std::string("\1\0\1\0\1",5));
        add('S',std::string("\xf0\0",2)+std::string(240,char(128)));chunk(incoming);
    };
    duringDelay=mediaSessionStep;
    try {sessionWorker(sessionOwner);}catch(const WouldBlock&){}
    const auto status=desktopSessionSnapshot();
    CHECK(mediaStopped && mediaCloses==3 && !liveClients && !buffers && !inboxAllocations);
    if(cleanupFailure) {
        CHECK(status.phase==DesktopWorkerPhase::Quarantined && status.fault==DesktopSessionFault::Cleanup && outboxStorage);
    }else {
        CHECK(status.phase==DesktopWorkerPhase::Released && !outboxStorage);
#if CONFIG_CSOS_FRAME_TRACE
        CHECK(frameTraceDump());
#if CONFIG_CSOS_RX_EPISODES
        CHECK(traceOutput.find("audio_stats,2,480,1,1,0,0\n")!=std::string::npos);
#else
        CHECK(traceOutput.find("audio_stats,1,240,0,0,0,0\n")!=std::string::npos);
#endif
#if CONFIG_CSOS_RX_EPISODES
        now+=4000;rxEpisodeService();
        CHECK(traceOutput.find("ws_poll_sum_us=unknown video_records=0 video_bytes=0 stream_rx_bytes=250 skipped=0\n")!=std::string::npos);
#endif
#endif
    }
    pass("actual session routes media outside image queue and waits for checked audio release before outbox reuse");
}
static unsigned admissionGrants=0,admissionPhase=0;
static void admissionApp() {
    const auto status=desktopSessionSnapshot();
    CHECK(status.phase==DesktopWorkerPhase::Streaming);
    if(!mediaRecords){CHECK(admissionGrants==1);duringDelay=admissionApp;return;}
    CHECK(mediaRecords==1 && inboxAllocations==2);
    if(!admissionPhase) {
        CHECK(admissionGrants==1);DesktopReceivedRecord a,b;
        current=reinterpret_cast<void*>(4);CHECK(takeDesktopRecord(a) && takeDesktopRecord(b));
        CHECK(releaseDesktopImage(a.lease) && releaseDesktopImage(b.lease));
        now+=20; // The existing microphone batch cadence is20ms.
        for(unsigned i=0;i<16;++i)CHECK(queueDesktopCommand(status.outbox,'P',nullptr,0,now)==DesktopOutboxResult::Queued);
        std::uint8_t mic[128]{1,0,1,0};
        for(unsigned i=0;i<2;++i)CHECK(queueDesktopCommand(status.outbox,'m',mic,sizeof mic,now)==DesktopOutboxResult::Queued);
        current=reinterpret_cast<void*>(1);admissionPhase=1;duringDelay=admissionApp;return;
    }
    CHECK(admissionGrants==2);CHECK(requestDesktopClose(status.token) && finishDesktopClose(status.token));
}
void sessionAdmissionChecks(bool missing,bool shortWrite) {
    mediaTest=true;CHECK(initializeDesktopSessionWorker());
    DesktopSessionJob job;job.token={1,7};job.link=10;job.capabilities=191;
    std::strcpy(job.access.name,"example");std::strcpy(job.access.serviceUser,"user");
    std::strcpy(job.access.servicePassword,"password");std::strcpy(job.access.desktopPin,"fixture-pin");
    observeDesktopSession(job.token,true,job.link);CHECK(submitDesktopSession(job));
    duringStart=missing?+[]{event(WEBSOCKET_EVENT_CONNECTED);chunk(std::string(challenge.begin(),challenge.end()));}:
        +[]{event(WEBSOCKET_EVENT_CONNECTED);auto hello=std::string(challenge.begin(),challenge.end());hello[25]=char(191);chunk(hello);};
    duringSend=missing?+[](const char*,int size){if(size==54){auto accept=std::string(desktop_acceptance.begin(),desktop_acceptance.end());accept[13]=63;chunk(accept);}}:
        shortWrite?+[](const char*,int size){if(size==54){auto accept=std::string(desktop_acceptance.begin(),desktop_acceptance.end());accept[13]=char(191);chunk(accept);sendResult=1;}}:
        +[](const char* data,int size){
            if(size==54){auto accept=std::string(desktop_acceptance.begin(),desktop_acceptance.end());accept[13]=char(191);chunk(accept);return;}
            unsigned pings=0,mic=0;
            for(int at=0;at<size;){
                CHECK(size-at>=8);const auto* bytes=reinterpret_cast<const std::uint8_t*>(data+at);
                DesktopRecordHeader header;CHECK(parseDesktopRecordHeader(bytes,8,DesktopRecordDirection::ToHost,{0x12345678,191},header));
                CHECK(size-at>=8+header.size && validateDesktopSmallRecord(header,bytes+8,header.size,DesktopRecordDirection::ToHost,{0x12345678,191}));
                if(header.kind=='c'){
                    CHECK(header.size==8 && bytes[8]==(admissionGrants?4:2));
                    for(unsigned i=9;i<16;++i)CHECK(!bytes[i]);
                    if(!admissionGrants){
                        const std::string tile("T\0\x0f\0\x78\x56\x34\x12\0\0\0\0\x10\0\x10\0\x03\0\0\0" "abc",23);
                        const char audio[]{'S',0,char(242),0,0x78,0x56,0x34,0x12};
                        chunk(tile+tile+std::string(audio,8)+std::string("\xf0\0",2)+std::string(240,char(128)));
                    }else CHECK(admissionGrants==1 && pings==16 && mic==2);
                    ++admissionGrants;
                }else if(header.kind=='P')++pings;
                else if(header.kind=='m')++mic;
                else CHECK(false);
                at+=8+header.size;
            }
        };
    duringDelay=(missing || shortWrite)?+[]{const auto status=desktopSessionSnapshot();CHECK(status.phase==DesktopWorkerPhase::Closing);CHECK(finishDesktopClose(status.token));}:admissionApp;
    try{sessionWorker(sessionOwner);}catch(const WouldBlock&){}
    const auto status=desktopSessionSnapshot();CHECK(status.phase==DesktopWorkerPhase::Released);
    CHECK(status.fault==(missing?DesktopSessionFault::Authentication:shortWrite?DesktopSessionFault::Transmit:DesktopSessionFault::None));
    CHECK(admissionGrants==(missing || shortWrite?0u:2u));CHECK(!inboxAllocations && !outboxStorage && !liveClients && !buffers);
    pass("actual worker admission: initial grant, coalesced lease returns, saturated controls/microphone, missing feature and failed write cleanup");
}
void socketPolicyChecks() {
    CHECK(open());policySocket=-1;event(WEBSOCKET_EVENT_CONNECTED);
    CHECK(transport.snapshot().state==Failed && transport.snapshot().fault==DesktopTransportFault::Network);
    CHECK(read().empty());closeClean();policySocket=41;
    for(unsigned failure=0;failure<3;++failure) {
        failSetOption=failure==0;failGetOption=failure==1;wrongOption=failure==2;
        CHECK(open());event(WEBSOCKET_EVENT_CONNECTED);
        CHECK(transport.snapshot().state==Failed && transport.snapshot().fault==DesktopTransportFault::Network);closeClean();
        failSetOption=failGetOption=wrongOption=false;
    }
    CHECK(open());CHECK(tlsStorage.bundle && tlsStorage.port==443 && wsStorage.port==443);
    CHECK(clientStorage.config.ext_transport==&wsStorage && wsStorage.path=="/" && wsStorage.protocol=="binary");
    CHECK(wsStorage.auth=="Basic c2VydmljZTpzZWNyZXQ=" && wsStorage.headers.empty());
    event(WEBSOCKET_EVENT_CONNECTED);CHECK(transport.snapshot().state==Connected && policyNoDelay==1);closeClean();
    CHECK(!tlsStorage.live && !wsStorage.live);
    duringSocketOption=[] {transport.cancel();};CHECK(open());event(WEBSOCKET_EVENT_CONNECTED);
    CHECK(transport.snapshot().state==Failed && transport.snapshot().fault==DesktopTransportFault::Cancelled);closeClean();
    for(unsigned failure=0;failure<3;++failure) {
        failTlsTransport=failure==0;failWsTransport=failure==1;failWsConfig=failure==2;
        const auto wipes=platformHeaderWipes;
        CHECK(!transport.begin("example-8089.app.github.dev","service","secret",nullptr,nullptr,"fixture-token"));
        CHECK(platformHeaderWipes==wipes+1);
        CHECK(!tlsStorage.live && !wsStorage.live && !buffers && !liveClients);
        closeClean();failTlsTransport=failWsTransport=failWsConfig=false;
    }
    const std::string maximumUser(64,'u'),maximumPassword(128,'p');
    CHECK(transport.begin("example-8089.app.github.dev",maximumUser.c_str(),maximumPassword.c_str()));
    CHECK(wsStorage.auth.size()==266 && wsStorage.auth.substr(0,6)=="Basic ");closeClean();
    pass("owned socket policy: descriptor/options/readback, TLS/auth parity, cancellation and partial cleanup");
}
int main(int argc,char** argv) {
    if(argc>2 && !std::strcmp(argv[2],"socket-policy")){socketPolicyChecks();return 0;}

    if(argc>2 && !std::strcmp(argv[2],"admission")){sessionAdmissionChecks(false,false);return 0;}
    if(argc>2 && !std::strcmp(argv[2],"admission-missing")){sessionAdmissionChecks(true,false);return 0;}
    if(argc>2 && !std::strcmp(argv[2],"admission-write")){sessionAdmissionChecks(false,true);return 0;}

    if(argc>2 && !std::strcmp(argv[2],"media")){sessionMediaChecks(false);return 0;}
    if(argc>2 && !std::strcmp(argv[2],"media-cleanup")){sessionMediaChecks(true);return 0;}
    if(argc>2 && !std::strcmp(argv[2],"busy")) { sessionStartupChecks(true); return 0; }
    if(argc>2 && !std::strcmp(argv[2],"allocation")) { sessionStartupChecks(false); return 0; }
    if(argc>2 && !std::strcmp(argv[2],"write")) { sessionChecks(false,true); return 0; }
    if(argc>2 && !std::strcmp(argv[2],"write-cleanup")) { sessionChecks(true,true); return 0; }
    if(argc>2 && !std::strcmp(argv[2],"cancel")) { sessionCancelledChecks(false); return 0; }
    if(argc>2 && !std::strcmp(argv[2],"link")) { sessionCancelledChecks(true); return 0; }
    if(argc>2 && !std::strcmp(argv[2],"pressure")) { sessionPressureChecks(); return 0; }
    if(argc>2 && !std::strcmp(argv[2],"cleanup")) { sessionChecks(true); return 0; }
    if(argc>2 && !std::strcmp(argv[2],"peer")) { sessionPeerChecks(); return 0; }
    if(argc>2 && !std::strcmp(argv[2],"peer-cleanup")) { sessionPeerChecks(true); return 0; }
    if(argc>2) { sessionIdleChecks(); return 0; }
    if(argc>1) { sessionChecks(); return 0; }
    CHECK(transport.snapshot().state==DesktopTransportState::Idle && !inits && !bufferCreates);
    CHECK(!transport.begin("https://invalid/path","service","secret"));
    CHECK(transport.snapshot().fault==DesktopTransportFault::InvalidConfig && !inits);
    CHECK(!transport.begin("valid.host","bad:user","secret"));
    CHECK(!transport.begin("valid.host","service","bad\r\nheader"));
    CHECK(!transport.begin("valid.host","service",std::string(129,'a').c_str()));
    closeClean(); pass("explicit bounded host and Basic credential validation");

    CHECK(transport.begin("example-8089.app.github.dev","service","secret",nullptr,nullptr,"fixture-platform"));
    CHECK(configuredHeaders=="X-GitHub-Token: fixture-platform\r\n");
    CHECK(wsStorage.headers=="X-GitHub-Token: fixture-platform\r\n");
    CHECK(configuredUser=="service" && configuredPassword=="secret");
    CHECK(std::strcmp(clientStorage.config.headers,"X-GitHub-Token: fixture-platform\r\n")==0);
    closeClean();
    const auto maximumToken=std::string(255,'t');
    CHECK(transport.begin("example-8089.app.github.dev","service","secret",nullptr,nullptr,maximumToken.c_str()));
    CHECK(configuredHeaders=="X-GitHub-Token: "+maximumToken+"\r\n");
    CHECK(wsStorage.headers=="X-GitHub-Token: "+maximumToken+"\r\n");closeClean();
    const auto platformInits=inits;
    for(const auto& token:std::vector<std::string>{std::string(256,'t'),"bad\r\ninjected","bad token",std::string(1,'\x7f')}) {
        CHECK(!transport.begin("example-8089.app.github.dev","service","secret",nullptr,nullptr,token.c_str()));
        CHECK(transport.snapshot().fault==DesktopTransportFault::InvalidConfig && inits==platformInits);closeClean();
    }
    for(const char* host:{"other.example","example-8089.app.github.dev.evil.invalid","-8089.app.github.dev"}) {
        CHECK(!transport.begin(host,"service","secret",nullptr,nullptr,"fixture-platform"));
        CHECK(transport.snapshot().fault==DesktopTransportFault::InvalidConfig && inits==platformInits);closeClean();
    }
    CHECK(transport.begin("example-8089.app.github.dev","service","secret",nullptr,nullptr,""));
    CHECK(configuredHeaders.empty() && !clientStorage.config.headers);closeClean();
    CHECK(open() && configuredHeaders.empty());closeClean();
    pass("private Codespaces platform header is copied, bounded, scoped and separate from bridge Basic auth");

    failBuffer=true; CHECK(!open()); CHECK(transport.snapshot().fault==DesktopTransportFault::Allocation); failBuffer=false; closeClean();
    failInit=true; CHECK(!open()); CHECK(transport.snapshot().fault==DesktopTransportFault::Initialize); failInit=false; closeClean();
    registerError=ESP_FAIL; CHECK(!open()); CHECK(transport.snapshot().fault==DesktopTransportFault::Register); registerError=ESP_OK; closeClean();
    startError=ESP_FAIL; CHECK(!open()); CHECK(transport.snapshot().fault==DesktopTransportFault::Start); startError=ESP_OK; closeClean();
    pass("every partial startup failure releases proven resources");

    CHECK(open()); const auto config=clientStorage.config;
    CHECK(configuredHost=="example-8089.app.github.dev" && configuredUser=="service" && configuredPassword=="secret");
    CHECK(!config.uri && config.port==443 && config.transport==WEBSOCKET_TRANSPORT_OVER_SSL);
    CHECK(std::strcmp(config.path,"/")==0 && std::strcmp(config.subprotocol,"binary")==0);
    CHECK(config.disable_auto_reconnect && !config.enable_close_reconnect && !config.skip_cert_common_name_check);
    CHECK(config.crt_bundle_attach==esp_crt_bundle_attach && config.network_timeout_ms==8000 && config.buffer_size==1024);
    CHECK(std::find(logLevels.begin(),logLevels.end(),std::make_pair(std::string("transport_ws"),int(ESP_LOG_NONE)))!=logLevels.end());
    CHECK(transport.snapshot().state==DesktopTransportState::Connecting);
    const auto generation=transport.snapshot().generation; CHECK(!open() && transport.snapshot().generation==generation);
    event(WEBSOCKET_EVENT_CONNECTED); CHECK(transport.snapshot().state==Connected); closeClean();
    CHECK(transport.snapshot().state==DesktopTransportState::Closed);
    pass("verified TLS WSS configuration and explicit transport-only connection");

    wall=0; clockInitError=ESP_FAIL; CHECK(!open()); CHECK(transport.snapshot().fault==DesktopTransportFault::Clock); closeClean();
    clockInitError=ESP_OK; duringClock=[] { transport.cancel(); }; const auto beforeWait=clockWaits;
    CHECK(!open()); CHECK(transport.snapshot().fault==DesktopTransportFault::Cancelled && clockWaits==beforeWait+1); closeClean();
    duringClock=nullptr; const auto timeoutStart=now; CHECK(!open()); CHECK(now-timeoutStart==20000);
    CHECK(transport.snapshot().fault==DesktopTransportFault::Clock); closeClean();
    clockWaitError=ESP_OK; CHECK(!open()); CHECK(transport.snapshot().fault==DesktopTransportFault::Clock); closeClean();
    duringClock=[] { wall=1800000000; }; CHECK(open()); closeClean(); duringClock=nullptr;
    CHECK(clockInits==2); pass("shared clock cancellation timeout and actual wall-time validation");

    const bool openingJobCurrent=false; const auto beforeStale=inits;
    CHECK(!transport.begin("example-8089.app.github.dev","service","secret",
        [](const void* current){return *static_cast<const bool*>(current);},&openingJobCurrent));
    CHECK(transport.snapshot().fault==DesktopTransportFault::Cancelled && inits==beforeStale); closeClean();
    pass("changed opening job is cancelled even before transport owns a socket");

    CHECK(open()); now+=15000; CHECK(transport.snapshot().fault==DesktopTransportFault::Timeout);
    event(WEBSOCKET_EVENT_CONNECTED); CHECK(transport.snapshot().state==Failed); closeClean();
    pass("late connected event cannot revive timed-out attempt");

    connect(); chunk("abc"); chunk("de",5,0); chunk("fgh",5,2);
    chunk("ij",2,0,false); chunk("k",1,0,false,0); chunk("",0,0,true,0);
    CHECK(read()=="abcdefghijk"); CHECK(read().empty()); closeClean();
    pass("binary slices and continuation frames preserve byte order");

    for(unsigned kind=0;kind<8;++kind) {
        connect();
        if(kind==0) chunk("x",1,0,true,1);
        if(kind==1) chunk("x",2,1);
        if(kind==2) { chunk("a",2); chunk("b",2,0); }
        if(kind==3) { chunk("a",2); chunk("b",2,1,false); }
        if(kind==4) chunk("x",4097);
        if(kind==5) chunk("x",1,0,true,0);
        if(kind==6) { chunk("a",4096,0,false); chunk("x",1,0,true,0); }
        if(kind==7) { esp_websocket_event_data_t bad{}; bad.data_len=-1; event(WEBSOCKET_EVENT_DATA,bad); }
        CHECK(transport.snapshot().fault==DesktopTransportFault::Protocol && read().empty()); closeClean();
    }
    pass("malformed metadata text sequence and oversized message fail closed");

    connect();
    for(int offset=0;offset<4096;offset+=1024) chunk(std::string(1024,'x'),4096,offset,false);
    chunk("y",1,0,true,0);
    CHECK(transport.snapshot().fault==DesktopTransportFault::Protocol && read().empty()); closeClean();
    connect(); chunk("one",3,0,false); chunk("two",3,0,true,0); chunk("next");
    CHECK(read()=="onetwonext"); closeClean();
    pass("message bounds span completed continuation frames and reset at FIN");

    connect(); chunk("ab",2,0,false); esp_websocket_event_data_t ping{}; ping.fin=true; ping.op_code=9; event(WEBSOCKET_EVENT_DATA,ping);
    chunk("cd",2,0,true,0); CHECK(read()=="abcd"); closeClean();
    pass("SDK control frames do not reset fragmented binary state");

    connect(); fill(); const auto before=waits; duringWait=ownerDuringWait; chunk("z");
    CHECK(waits>before && transport.snapshot().state==Connected);
    CHECK(read()==std::string(1024,'b')+std::string(1024,'c')+std::string(1024,'d')+"z");
    CHECK(sent==std::string("K\0",2)); closeClean();
    pass("bounded full buffer permits owner drain and essential uplink");

    connect(); fill(); duringWait=[] { transport.cancel(); }; chunk("z");
    CHECK(transport.snapshot().fault==DesktopTransportFault::Cancelled && read().empty()); closeClean();
    connect(); fill(); const auto stalledAt=now; chunk("z");
    CHECK(now-stalledAt==8000 && transport.snapshot().fault==DesktopTransportFault::Backpressure); closeClean();
    pass("receive cancellation and consumer stall terminate bounded waits");

    connect(); chunk("keep"); current=reinterpret_cast<void*>(2); std::uint8_t byte=0;
    CHECK(!transport.close() && !transport.begin("other","u","p") && !transport.write(&byte,1,10) && !transport.read(&byte,1));
    CHECK(transport.snapshot().state==Connected); current=reinterpret_cast<void*>(1); CHECK(read()=="keep"); closeClean();
    pass("wrong task cannot consume send reinitialize or close live owner");

    connect(); const std::uint8_t bytes[]{1,2,3}; sendResult=2;
    CHECK(!transport.write(bytes,3,20) && transport.snapshot().fault==DesktopTransportFault::Write); sendResult=-2; closeClean();
    pass("short send faults byte stream instead of replaying duplicate prefix");

    for(int status:{401,403,502}) {
        CHECK(open()); esp_websocket_event_data_t error{};
        error.error_handle.error_type=WEBSOCKET_ERROR_TYPE_HANDSHAKE; error.error_handle.esp_ws_handshake_status_code=status;
        event(WEBSOCKET_EVENT_ERROR,error); event(WEBSOCKET_EVENT_DISCONNECTED);
        CHECK(transport.snapshot().httpStatus==status);
        CHECK(transport.snapshot().fault==(status==401?DesktopTransportFault::Unauthorized:status==403?DesktopTransportFault::Forbidden:DesktopTransportFault::Network)); closeClean();
    }
    CHECK(open()); esp_websocket_event_data_t tls{}; tls.error_handle.error_type=WEBSOCKET_ERROR_TYPE_TCP_TRANSPORT;
    tls.error_handle.esp_tls_cert_verify_flags=8; event(WEBSOCKET_EVENT_ERROR,tls);
    CHECK(transport.snapshot().fault==DesktopTransportFault::Tls); closeClean();
    pass("service HTTP refusal TLS fault and disconnect retain precise cause");

    connect(); chunk("old"); duringDestroy=[] { chunk("late"); event(WEBSOCKET_EVENT_CONNECTED); }; closeClean();
    connect(); CHECK(read().empty()); esp_websocket_event_data_t stale{};
    stale.client=reinterpret_cast<esp_websocket_client_handle_t>(std::uintptr_t(123)); stale.user_context=clientStorage.config.user_context;
    stale.data_ptr="bad"; stale.data_len=3; stale.payload_len=3; stale.fin=true; stale.op_code=2;
    clientStorage.callback(clientStorage.argument,WEBSOCKET_EVENTS,WEBSOCKET_EVENT_DATA,&stale);
    CHECK(read().empty() && transport.snapshot().state==Connected);
    stale.client=&clientStorage; stale.user_context=nullptr;
    clientStorage.callback(clientStorage.argument,WEBSOCKET_EVENTS,WEBSOCKET_EVENT_DATA,&stale);
    CHECK(read().empty() && transport.snapshot().state==Connected);
    event(WEBSOCKET_EVENT_CLOSED); CHECK(transport.snapshot().state==DesktopTransportState::Closed); closeClean();
    pass("close joins callback lifetime and reopening discards previous bytes");

    connect(); CHECK(openDesktopInbox({0x12345678,127}));
    DesktopReceiver receiver({0x12345678,127},nativeDesktopReceivePort());
    const std::string tile("T\0\x0f\0\x78\x56\x34\x12\0\0\0\0\x10\0\x10\0\x03\0\0\0" "abc",23);
    chunk(tile+tile+tile); const auto received=read();
    auto pressure=receiver.push(reinterpret_cast<const std::uint8_t*>(received.data()),received.size(),now);
    CHECK(pressure.status==DesktopReceiveStatus::Backpressure && pressure.consumed==66);
    const auto sentBefore=sends; DesktopOutboxToken outbound;
    CHECK(openDesktopOutbox({0x12345678,127},outbound));
    const std::uint8_t releaseBytes[]{'B',0,2,0,0x78,0x56,0x34,0x12,0,0};
    current=reinterpret_cast<void*>(4);
    CHECK(queueDesktopCommand(outbound,'B',releaseBytes+8,2,now)==DesktopOutboxResult::Queued && sends==sentBefore);
    current=reinterpret_cast<void*>(1);
    std::array<std::uint8_t,DesktopUplink::MaxBatchBytes> outgoing{}; std::size_t outgoingSize=0;
    CHECK(takeDesktopBatch(outbound,outgoing.data(),outgoing.size(),outgoingSize) && outgoingSize==sizeof releaseBytes);
    CHECK(!std::memcmp(outgoing.data(),releaseBytes,sizeof releaseBytes));
    CHECK(transport.write(outgoing.data(),outgoingSize,20) && sends==sentBefore+1);
    CHECK(receiver.tick(now+1).status==DesktopReceiveStatus::Backpressure);
    DesktopReceivedRecord firstImage,secondImage,thirdImage;
    current=reinterpret_cast<void*>(4); CHECK(takeDesktopRecord(firstImage) && releaseDesktopImage(firstImage.lease));
    current=reinterpret_cast<void*>(1); CHECK(receiver.tick(now+2).status==DesktopReceiveStatus::NeedData);
    CHECK(receiver.push(reinterpret_cast<const std::uint8_t*>(received.data()+pressure.consumed),3,now+3).consumed==3);
    current=reinterpret_cast<void*>(4); CHECK(takeDesktopRecord(secondImage) && takeDesktopRecord(thirdImage));
    CHECK(releaseDesktopImage(secondImage.lease) && releaseDesktopImage(thirdImage.lease));
    current=reinterpret_cast<void*>(1); receiver.cancel(); CHECK(closeDesktopInbox()==DesktopInboxResult::Ok && !inboxAllocations);
    CHECK(closeDesktopOutbox(outbound) && !outboxStorage); closeClean();
    pass("actual WSS receiver inbox and tokenized outbox send essential release with both image slots occupied");

    connect(); chunk(std::string(challenge.begin(),challenge.end()));
    duringSend=[](const char* bytes,int size) {
        CHECK(size==static_cast<int>(desktop_reply.size()) && !std::memcmp(bytes,desktop_reply.data(),desktop_reply.size()));
        chunk(std::string(desktop_acceptance.begin(),desktop_acceptance.end()));
    };
    DesktopHandshakeRequest request{DesktopRole::Desktop,3,7,"fixture-pin",[](const void*) { return true; },nullptr};
    auto authenticated=nativeDesktopHandshake(transport,request);
    CHECK(authenticated.ok && authenticated.session==0x12345678 && authenticated.acceptance.role==DesktopRole::Desktop
        && authenticated.acceptance.capabilities==3 && authenticated.acceptance.attempt==7);
    CHECK(transport.snapshot().state==Connected && buffers==1 && liveClients==1);
    duringSend=nullptr; closeClean();
    pass("shared desktop authentication uses actual proof role1 8192 and leaves owned stream alive without producers");

    connect(); const auto configTime=now; const auto configSends=sends;
    auto invalidRequest=request; invalidRequest.attempt=0;
    CHECK(nativeDesktopHandshake(transport,invalidRequest).fault==DesktopHandshakeFault::Configuration);
    invalidRequest=request; invalidRequest.current=nullptr;
    CHECK(nativeDesktopHandshake(transport,invalidRequest).fault==DesktopHandshakeFault::Configuration);
    invalidRequest=request; invalidRequest.requestedCapabilities=0x80000003u;
    CHECK(nativeDesktopHandshake(transport,invalidRequest).fault==DesktopHandshakeFault::Configuration);
    invalidRequest=request; invalidRequest.pin="";
    CHECK(nativeDesktopHandshake(transport,invalidRequest).fault==DesktopHandshakeFault::Configuration);
    CHECK(now==configTime && sends==configSends && transport.snapshot().state==Connected); closeClean();
    pass("shared authentication rejects invalid attempt callback PIN and capability config before stream I/O");

    for(unsigned offset:{8u,4u,13u,17u}) {
        connect(); chunk(std::string(challenge.begin(),challenge.end()));
        static unsigned changed; changed=offset;
        duringSend=[](const char*,int) {
            auto bad=desktop_acceptance; bad[changed]^=1; chunk(std::string(bad.begin(),bad.end()));
        };
        authenticated=nativeDesktopHandshake(transport,request);
        CHECK(!authenticated.ok && authenticated.fault==DesktopHandshakeFault::Protocol && !authenticated.session
            && !authenticated.acceptance.attempt && transport.snapshot().state==Connected);
        duringSend=nullptr; closeClean();
    }
    pass("role session negotiated capabilities and attempt mismatch cannot publish desktop acceptance");

    connect(); now=0xfffffff0u; auto deadlineStart=now;
    authenticated=nativeDesktopHandshake(transport,request);
    CHECK(!authenticated.ok && authenticated.fault==DesktopHandshakeFault::Timeout && now-deadlineStart==3000u); closeClean();
    connect(); chunk(std::string(challenge.begin(),challenge.end()));
    duringSend=[](const char*,int) { chunk("O"); }; deadlineStart=now;
    authenticated=nativeDesktopHandshake(transport,request);
    CHECK(!authenticated.ok && authenticated.fault==DesktopHandshakeFault::Timeout && now-deadlineStart==4000u);
    duringSend=nullptr; closeClean();
    connect(); chunk(std::string(challenge.begin(),challenge.end()));
    duringSend=[](const char*,int) { chunk(std::string(desktop_acceptance.begin(),desktop_acceptance.begin()+8)); }; deadlineStart=now;
    authenticated=nativeDesktopHandshake(transport,request);
    CHECK(!authenticated.ok && authenticated.fault==DesktopHandshakeFault::Timeout && now-deadlineStart==2000u);
    duringSend=nullptr; closeClean();
    pass("challenge verdict and acceptance-body deadlines retain source 3s 4s 2s including clock wrap");

    connect(); chunk(std::string(challenge.begin(),challenge.end()));
    static bool handshakeCurrent=true;
    request.current=[](const void*) { return handshakeCurrent; };
    duringSend=[](const char*,int) { handshakeCurrent=false; chunk(std::string(desktop_acceptance.begin(),desktop_acceptance.end())); };
    authenticated=nativeDesktopHandshake(transport,request);
    CHECK(!authenticated.ok && authenticated.fault==DesktopHandshakeFault::Cancelled && !authenticated.session);
    CHECK(liveClients==1 && buffers==1); handshakeCurrent=true; duringSend=nullptr; closeClean();
    pass("cancellation after proof leaves no accepted session and cleanup stays with the opening caller");

    probePeer(); auto probed=runProbe();
    CHECK(probed.ok && probed.fault==ControlFault::None && !buffers && !liveClients);
    duringStart=[] {
        auto unavailable=challenge; unavailable[25]=0;
        event(WEBSOCKET_EVENT_CONNECTED); chunk(std::string(unavailable.begin(),unavailable.end()));
    };
    duringSend=[](const char*,int) { chunk(std::string(probe_acceptance.begin(),probe_acceptance.end())); };
    probed=runProbe();
    CHECK(!probed.ok && probed.fault==ControlFault::DesktopUnavailable && !buffers && !liveClients);
    probePeer();
    duringSend=[](const char*,int) { chunk("X\x01"); }; probed=runProbe();
    CHECK(!probed.ok && probed.authRejected && probed.fault==ControlFault::DesktopPinRejected && !buffers && !liveClients);
    duringStart=[] { event(WEBSOCKET_EVENT_CONNECTED); chunk("X\x05"); }; probed=runProbe();
    CHECK(!probed.ok && !probed.authRejected && probed.fault==ControlFault::DesktopUnavailable && !buffers && !liveClients);
    probePeer(); duringSend=[](const char*,int) {
        auto bad=probe_acceptance; bad[4]^=1; chunk(std::string(bad.begin(),bad.end()));
    }; probed=runProbe();
    CHECK(!probed.ok && probed.fault==ControlFault::Protocol && !buffers && !liveClients);
    probePeer(); duringSend=[](const char*,int) { chunk("O"); event(WEBSOCKET_EVENT_CLOSED); }; probed=runProbe();
    CHECK(!probed.ok && !buffers && !liveClients);
    pass("native probe verifies actual proof complete acceptance and precise refusal before success");

    duringStart=nullptr; duringSend=nullptr; duringDelay=[] { probeCurrent=false; }; probed=runProbe(); probeCurrent=true;
    CHECK(!probed.ok && probed.fault==ControlFault::Cancelled && !buffers && !liveClients);
    probed=runProbe(); CHECK(!probed.ok && probed.fault==ControlFault::TransportTimeout && !buffers && !liveClients);
    wall=0; duringClock=[] { probeCurrent=false; }; const auto beforeClockProbe=inits;
    probed=runProbe(); duringClock=nullptr; probeCurrent=true; wall=1800000000;
    CHECK(!probed.ok && probed.fault==ControlFault::Cancelled && inits==beforeClockProbe && !buffers && !liveClients);
    pass("native probe context cancellation covers connection and shared clock without UI wait");

    duringStart=[] { esp_websocket_event_data_t error{}; error.error_handle.esp_ws_handshake_status_code=401; event(WEBSOCKET_EVENT_ERROR,error); };
    probed=runProbe(); CHECK(!probed.ok && probed.http==401 && probed.fault==ControlFault::ServiceUnauthorized);
    duringStart=nullptr; connect(); chunk("owned"); probed=runProbe();
    CHECK(!probed.ok && probed.fault==ControlFault::Busy && transport.snapshot().state==Connected && read()=="owned"); closeClean();
    pass("native probe keeps service credentials distinct and cannot close another attempt");

    probePeer(); destroyError=ESP_FAIL; probed=runProbe();
    CHECK(!probed.ok && probed.fault==ControlFault::Cleanup && probed.manualRetry);
    CHECK(transport.snapshot().state==DesktopTransportState::Quarantined && liveClients==1 && buffers==1 && tlsStorage.live && wsStorage.live);
    const auto attempts=inits; CHECK(!open() && inits==attempts); chunk("late"); CHECK(read().empty());
    pass("uncertain SDK destruction retains callback storage and quarantines reuse");
    std::printf("%u native transport scenarios passed (SDK I/O replay, no radio qualification).\n",scenarios);
}
