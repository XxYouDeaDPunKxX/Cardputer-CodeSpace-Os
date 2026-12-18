#include "csos/desktop_transport.hpp"
#include "csos/admission_probe_device.hpp"
#include "csos/media_telemetry_device.hpp"
#include "csos/tls_clock.hpp"
#include "esp_websocket_client.h"
#include "esp_transport_ssl.h"
#include "esp_transport_ws.h"
#include "mbedtls/base64.h"
#include <sys/socket.h>
#include <netinet/tcp.h>
#include <cerrno>
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include "mbedtls/platform_util.h"
#include <atomic>
#include <cstring>
#include "sdkconfig.h"
#if !CONFIG_ESP_WS_CLIENT_SEPARATE_TX_LOCK
#error "The desktop stream requires the upstream separate transmit lock"
#endif
// IDF5.4.4 uses this buffer for the complete HTTP Upgrade response as well as
// the request. The actual private Codespaces response exceeds2KiB with status.
static_assert(CONFIG_WS_BUFFER_SIZE>=4096,"CS OS private Codespaces requires a4KiB WebSocket handshake buffer");
namespace csos {
namespace {
constexpr std::size_t receiveCapacity=4096;
constexpr std::uint32_t ioTimeoutMs=8000,connectTimeoutMs=15000;
struct NativeStream {
    portMUX_TYPE mutex=portMUX_INITIALIZER_UNLOCKED;
    DesktopTransportSnapshot status{};
    std::atomic<bool> cancelled{false};
    TaskHandle_t owner=nullptr;
    esp_websocket_client_handle_t client=nullptr;
    esp_transport_handle_t tls=nullptr,wss=nullptr;
    StreamBufferHandle_t receive=nullptr;
    char host[128]{},user[65]{},password[129]{};
    std::uint32_t connectStarted=0;
    bool connectArmed=false;
    bool frameActive=false,fragmented=false,frameFin=false;
    std::uint8_t frameOpcode=0;
    int frameLength=0,frameOffset=0;
    std::size_t messageLength=0;
};
NativeStream stream;
bool githubPortHost(const char* host) {
    constexpr char suffix[]="-8089.app.github.dev";
    const auto length=std::strlen(host), tail=sizeof suffix-1;
    if(length<=tail || length-tail>80)return false;
    for(std::size_t i=0;i<length-tail;++i) {
        const auto c=host[i];
        if(!((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='-'))return false;
    }
    for(std::size_t i=0;i<tail;++i) {
        auto c=host[length-tail+i];if(c>='A' && c<='Z')c=static_cast<char>(c-'A'+'a');
        if(c!=suffix[i])return false;
    }
    return true;
}
std::uint32_t milliseconds() { return static_cast<std::uint32_t>(esp_timer_get_time()/1000); }
DesktopTransportSnapshot observed() {
    const auto now=milliseconds();
    portENTER_CRITICAL(&stream.mutex);
    if(stream.status.state==DesktopTransportState::Connecting && !stream.cancelled.load()
        && stream.connectArmed && now-stream.connectStarted>=connectTimeoutMs) {
        stream.status.state=DesktopTransportState::Failed;
        stream.status.fault=DesktopTransportFault::Timeout;
        stream.cancelled.store(true);
    }
    const auto result=stream.status;
    portEXIT_CRITICAL(&stream.mutex);
    return result;
}
void fault(DesktopTransportFault cause,std::int32_t error=0,int http=0) {
    portENTER_CRITICAL(&stream.mutex);
    if(stream.status.state!=DesktopTransportState::Quarantined
        && stream.status.state!=DesktopTransportState::Failed) {
        stream.status.state=DesktopTransportState::Failed;
        stream.status.fault=cause; stream.status.nativeError=error; stream.status.httpStatus=http;
    }
    stream.cancelled.store(true);
    portEXIT_CRITICAL(&stream.mutex);
}
bool owns() {
    const auto task=xTaskGetCurrentTaskHandle();
    portENTER_CRITICAL(&stream.mutex);
    const bool result=task && stream.owner==task;
    portEXIT_CRITICAL(&stream.mutex);
    return result;
}
struct OpeningProgress { DesktopTransportProgress current; const void* context; };
bool clockCancelled(void* context) {
    const auto& progress=*static_cast<const OpeningProgress*>(context);
    if(!stream.cancelled.load() && progress.current && !progress.current(progress.context))
        fault(DesktopTransportFault::Cancelled);
    return stream.cancelled.load();
}
template<std::size_t N> bool copyField(char (&out)[N],const char* value,bool hostname=false,bool username=false) {
    if(!value || !value[0]) return false;
    for(std::size_t i=0;i<N;++i) {
        const auto c=static_cast<unsigned char>(value[i]);
        if(!c) { out[i]=0; return true; }
        if(c<32 || c>126 || (username && c==':')) return false;
        if(hostname && !((c>='a' && c<='z') || (c>='A' && c<='Z')
            || (c>='0' && c<='9') || c=='-' || c=='.')) return false;
        out[i]=static_cast<char>(c);
    }
    return false;
}
// Called by the opening worker only. SDK destroy joins its task; callback
// storage and stream buffer remain valid until it returns successfully.
bool release() {
    portENTER_CRITICAL(&stream.mutex);
    stream.cancelled.store(true); stream.connectArmed=false;
    if(stream.status.state!=DesktopTransportState::Failed && stream.status.state!=DesktopTransportState::Quarantined)
        stream.status.state=DesktopTransportState::Closed;
    portEXIT_CRITICAL(&stream.mutex);
    if(stream.client) {
        const auto error=esp_websocket_client_destroy(stream.client);
        if(error!=ESP_OK) {
            portENTER_CRITICAL(&stream.mutex);
            stream.status.state=DesktopTransportState::Quarantined;
            stream.status.fault=DesktopTransportFault::Cleanup; stream.status.nativeError=error;
            portEXIT_CRITICAL(&stream.mutex);
            return false;
        }
        stream.client=nullptr;
    }
    // The pinned client joins its task before returning from destroy. Supplied
    // transport handles belong to us; WS destruction does not free its parent.
    admissionProbeTransport(nullptr,0);
    if(stream.wss){esp_transport_destroy(stream.wss);stream.wss=nullptr;}
    if(stream.tls){esp_transport_destroy(stream.tls);stream.tls=nullptr;}
    if(stream.receive) { vStreamBufferDelete(stream.receive); stream.receive=nullptr; }
    mbedtls_platform_zeroize(stream.password,sizeof stream.password);
    mbedtls_platform_zeroize(stream.user,sizeof stream.user);
    stream.host[0]=0;
    stream.frameActive=false; stream.fragmented=false; stream.messageLength=0;
    portENTER_CRITICAL(&stream.mutex);
    stream.owner=nullptr;
    portEXIT_CRITICAL(&stream.mutex);
    return true;
}
bool startFailure(DesktopTransportFault cause,std::int32_t error=0) { fault(cause,error); release(); return false; }
esp_err_t configureTransport(const char* platformHeaders) {
    stream.tls=esp_transport_ssl_init();
    if(!stream.tls)return ESP_ERR_NO_MEM;
    admissionProbeTransport(stream.tls,stream.status.generation);
    esp_transport_ssl_crt_bundle_attach(stream.tls,esp_crt_bundle_attach);
    auto error=esp_transport_set_default_port(stream.tls,443);
    if(error!=ESP_OK)return error;
    stream.wss=esp_transport_ws_init(stream.tls);
    if(!stream.wss)return ESP_ERR_NO_MEM;
    error=esp_transport_set_default_port(stream.wss,443);
    if(error!=ESP_OK)return error;
    constexpr auto rawCapacity=sizeof stream.user-1+1+sizeof stream.password-1;
    unsigned char raw[rawCapacity]{};
    char basic[6+4*((rawCapacity+2)/3)+1]{};
    const auto userLength=std::strlen(stream.user),passwordLength=std::strlen(stream.password);
    std::memcpy(raw,stream.user,userLength);raw[userLength]=':';
    std::memcpy(raw+userLength+1,stream.password,passwordLength);
    std::memcpy(basic,"Basic ",6);std::size_t encoded=0;
    error=mbedtls_base64_encode(reinterpret_cast<unsigned char*>(basic+6),sizeof basic-6,&encoded,
        raw,userLength+1+passwordLength);
    mbedtls_platform_zeroize(raw,sizeof raw);
    if(error==0) {
        esp_transport_ws_config_t config{};config.ws_path="/";config.sub_protocol="binary";
        config.headers=platformHeaders;config.auth=basic;config.propagate_control_frames=true;
        error=esp_transport_ws_set_config(stream.wss,&config);
    }
    // Pinned SDK setters copy both fields. No pointer to these temporary
    // credentials survives; TLS still validates the actual host and root bundle.
    mbedtls_platform_zeroize(basic,sizeof basic);return error;
}
bool configureSocket() {
    const int fd=esp_transport_get_socket(stream.tls);int enabled=1;
    if(fd<0){fault(DesktopTransportFault::Network,EBADF);return false;}
    if(setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&enabled,sizeof enabled)!=0) {
        fault(DesktopTransportFault::Network,errno?errno:EIO);return false;
    }
    int observedValue=0;socklen_t size=sizeof observedValue;
    if(getsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&observedValue,&size)!=0) {
        fault(DesktopTransportFault::Network,errno?errno:EIO);return false;
    }
    if(size!=sizeof observedValue || observedValue!=1){fault(DesktopTransportFault::Network,EIO);return false;}
    return true;
}
bool validChunk(const esp_websocket_event_data_t& data) {
    if(data.data_len<0 || data.payload_len<0 || data.payload_offset<0
        || data.payload_len>static_cast<int>(receiveCapacity) || data.data_len>1024
        || data.payload_offset>data.payload_len || data.data_len>data.payload_len-data.payload_offset
        || (data.data_len && !data.data_ptr) || (!data.data_len && data.payload_len)) return false;
    if(!stream.frameActive) {
        if(data.payload_offset) return false;
        if(data.op_code==WS_TRANSPORT_OPCODES_BINARY) {
            if(stream.fragmented) return false;
            stream.messageLength=0;
        } else if(data.op_code!=WS_TRANSPORT_OPCODES_CONT || !stream.fragmented) return false;
        if(stream.messageLength+static_cast<std::size_t>(data.payload_len)>receiveCapacity) return false;
        stream.messageLength+=static_cast<std::size_t>(data.payload_len);
        stream.frameActive=true; stream.frameLength=data.payload_len;
        stream.frameOffset=0; stream.frameFin=data.fin; stream.frameOpcode=data.op_code;
    }
    return data.payload_offset==stream.frameOffset && data.payload_len==stream.frameLength
        && data.fin==stream.frameFin && data.op_code==stream.frameOpcode;
}
void callback(void* context,esp_event_base_t,std::int32_t id,void* event) {
    const auto* data=static_cast<const esp_websocket_event_data_t*>(event);
    if(context!=&stream || !data || data->user_context!=&stream || data->client!=stream.client
        || stream.cancelled.load()) return;
    if(id==WEBSOCKET_EVENT_CONNECTED) {
        if(observed().state!=DesktopTransportState::Connecting) return;
        if(!configureSocket())return;
        portENTER_CRITICAL(&stream.mutex);
        if(!stream.cancelled.load()) stream.status.state=DesktopTransportState::Connected;
        portEXIT_CRITICAL(&stream.mutex);
    } else if(id==WEBSOCKET_EVENT_ERROR) {
        const auto& error=data->error_handle; const auto http=error.esp_ws_handshake_status_code;
        const auto cause=http==401?DesktopTransportFault::Unauthorized:http==403?DesktopTransportFault::Forbidden:
            (error.esp_tls_last_esp_err || error.esp_tls_stack_err || error.esp_tls_cert_verify_flags)?
            DesktopTransportFault::Tls:DesktopTransportFault::Network;
        fault(cause,error.esp_tls_last_esp_err,http);
    } else if(id==WEBSOCKET_EVENT_CLOSED || id==WEBSOCKET_EVENT_DISCONNECTED || id==WEBSOCKET_EVENT_FINISH) {
        if(id==WEBSOCKET_EVENT_CLOSED) {
            portENTER_CRITICAL(&stream.mutex);
            stream.status.state=DesktopTransportState::Closed;
            stream.cancelled.store(true);
            portEXIT_CRITICAL(&stream.mutex);
        } else fault(DesktopTransportFault::Network);
    } else if(id==WEBSOCKET_EVENT_DATA) {
        if(observed().state!=DesktopTransportState::Connected) return;
        if(data->op_code==WS_TRANSPORT_OPCODES_PING || data->op_code==WS_TRANSPORT_OPCODES_PONG
            || data->op_code==WS_TRANSPORT_OPCODES_CLOSE) return; // SDK owns control-frame handling.
        if(!validChunk(*data)) { fault(DesktopTransportFault::Protocol); return; }
        const auto started=milliseconds(); std::size_t copied=0;
        while(copied<static_cast<std::size_t>(data->data_len)) {
            if(stream.cancelled.load()) return;
            if(milliseconds()-started>=ioTimeoutMs) { fault(DesktopTransportFault::Backpressure); return; }
            copied+=xStreamBufferSend(stream.receive,data->data_ptr+copied,data->data_len-copied,pdMS_TO_TICKS(10));
        }
        if(copied)mediaWsDataCallback();
        stream.frameOffset+=data->data_len;
        if(stream.frameOffset==stream.frameLength) {
            stream.frameActive=false; stream.fragmented=!data->fin;
            if(data->fin) stream.messageLength=0;
        }
    }
}
}
DesktopTransport& nativeDesktopTransport() { static DesktopTransport instance; return instance; }
bool DesktopTransport::begin(const char* host,const char* user,const char* password,DesktopTransportProgress current,const void* context,const char* githubToken) {
    const auto task=xTaskGetCurrentTaskHandle();
    portENTER_CRITICAL(&stream.mutex);
    if(!task || stream.owner || stream.status.state==DesktopTransportState::Quarantined) {
        portEXIT_CRITICAL(&stream.mutex); return false;
    }
    stream.owner=task;
    const auto generation=stream.status.generation+1;
    stream.status={DesktopTransportState::Connecting,DesktopTransportFault::None,generation?generation:1,0,0};
    stream.cancelled.store(false);
    portEXIT_CRITICAL(&stream.mutex);
    if(!copyField(stream.host,host,true) || !copyField(stream.user,user,false,true)
        || !copyField(stream.password,password)) return startFailure(DesktopTransportFault::InvalidConfig);
    std::size_t platformLength=0;
    if(githubToken && githubToken[0]) {
        if(!githubPortHost(stream.host))return startFailure(DesktopTransportFault::InvalidConfig);
        for(;platformLength<256 && githubToken[platformLength];++platformLength) {
            const auto c=static_cast<unsigned char>(githubToken[platformLength]);
            if(c<=32 || c>126)return startFailure(DesktopTransportFault::InvalidConfig);
        }
        if(platformLength==256)return startFailure(DesktopTransportFault::InvalidConfig);
    }
    OpeningProgress progress{current,context};
    std::int32_t error=0;
    if(!synchronizeTlsClock(20000,error,clockCancelled,&progress))
        return startFailure(stream.cancelled.load()?DesktopTransportFault::Cancelled:DesktopTransportFault::Clock,error);
    if(clockCancelled(&progress)) return startFailure(DesktopTransportFault::Cancelled);
    stream.receive=xStreamBufferCreate(receiveCapacity,1);
    if(!stream.receive) return startFailure(DesktopTransportFault::Allocation,ESP_ERR_NO_MEM);
    // This SDK tag prints the Basic-auth upgrade request even on ERROR paths.
    esp_log_level_set("transport_ws",ESP_LOG_NONE);
    esp_websocket_client_config_t config{};
    config.host=stream.host; config.port=443; config.path="/"; config.subprotocol="binary";
    config.username=stream.user; config.password=stream.password;
    config.transport=WEBSOCKET_TRANSPORT_OVER_SSL; config.crt_bundle_attach=esp_crt_bundle_attach;
    config.disable_auto_reconnect=true; config.enable_close_reconnect=false;
    config.buffer_size=1024; config.network_timeout_ms=ioTimeoutMs;
    config.user_context=&stream; config.task_name="csos_wss";
    constexpr char platformPrefix[]="X-GitHub-Token: ";
    char platformHeaders[sizeof platformPrefix-1+255+3]{};
    if(platformLength) {
        std::memcpy(platformHeaders,platformPrefix,sizeof platformPrefix-1);
        std::memcpy(platformHeaders+sizeof platformPrefix-1,githubToken,platformLength);
        std::memcpy(platformHeaders+sizeof platformPrefix-1+platformLength,"\r\n",3);
        config.headers=platformHeaders;
    }
    error=configureTransport(config.headers);
    if(error==ESP_OK) {
        config.ext_transport=stream.wss;
        // Both pinned SDK configurations duplicate custom headers synchronously.
        stream.client=esp_websocket_client_init(&config);
    }
    mbedtls_platform_zeroize(platformHeaders,sizeof platformHeaders);
    if(error!=ESP_OK)return startFailure(DesktopTransportFault::Initialize,error);
    if(!stream.client) return startFailure(DesktopTransportFault::Initialize,ESP_ERR_NO_MEM);
    error=esp_websocket_register_events(stream.client,WEBSOCKET_EVENT_ANY,callback,&stream);
    if(error!=ESP_OK) return startFailure(DesktopTransportFault::Register,error);
    if(clockCancelled(&progress)) return startFailure(DesktopTransportFault::Cancelled);
    const auto started=milliseconds();
    portENTER_CRITICAL(&stream.mutex);
    stream.connectStarted=started; stream.connectArmed=true;
    portEXIT_CRITICAL(&stream.mutex);
    error=esp_websocket_client_start(stream.client);
    if(error!=ESP_OK) return startFailure(DesktopTransportFault::Start,error);
    if(clockCancelled(&progress)) { release(); return false; }
    return true;
}
DesktopTransportSnapshot DesktopTransport::snapshot() const { return observed(); }
std::size_t DesktopTransport::read(std::uint8_t* bytes,std::size_t capacity) {
    if(!owns() || !bytes || !capacity || observed().state!=DesktopTransportState::Connected) return 0;
    return xStreamBufferReceive(stream.receive,bytes,capacity,0);
}
bool DesktopTransport::write(const std::uint8_t* bytes,std::size_t size,std::uint32_t timeoutMs) {
    if(!owns() || !bytes || !size || size>1400 || timeoutMs>ioTimeoutMs
        || observed().state!=DesktopTransportState::Connected) return false;
    const auto sent=esp_websocket_client_send_bin(stream.client,reinterpret_cast<const char*>(bytes),
        static_cast<int>(size),pdMS_TO_TICKS(timeoutMs));
    if(sent!=static_cast<int>(size)) { fault(DesktopTransportFault::Write); return false; }
    return observed().state==DesktopTransportState::Connected;
}
void DesktopTransport::cancel() {
    portENTER_CRITICAL(&stream.mutex);
    if(stream.owner && stream.status.state!=DesktopTransportState::Quarantined
        && stream.status.state!=DesktopTransportState::Failed && stream.status.state!=DesktopTransportState::Closed) {
        stream.status.state=DesktopTransportState::Failed; stream.status.fault=DesktopTransportFault::Cancelled;
        stream.cancelled.store(true);
    }
    portEXIT_CRITICAL(&stream.mutex);
}
bool DesktopTransport::close() {
    if(observed().state==DesktopTransportState::Quarantined) return false;
    if(!owns()) {
        portENTER_CRITICAL(&stream.mutex); const bool idle=!stream.owner; portEXIT_CRITICAL(&stream.mutex);
        return idle;
    }
    return release();
}
} // namespace csos
