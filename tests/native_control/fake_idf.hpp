#pragma once
#include <cstddef>
#include <cstdint>
using esp_err_t=int;
constexpr int ESP_OK=0,ESP_FAIL=-1,ESP_ERR_NO_MEM=0x101,ESP_ERR_INVALID_ARG=0x102,ESP_ERR_INVALID_STATE=0x103,ESP_ERR_TIMEOUT=0x107;
enum esp_log_level_t { ESP_LOG_WARN=2 };
void esp_log_level_set(const char*,esp_log_level_t);
using BaseType_t=int; using UBaseType_t=unsigned; using TickType_t=std::uint32_t;
constexpr int pdTRUE=1,pdPASS=1; constexpr TickType_t portMAX_DELAY=0xffffffffu;
#define pdMS_TO_TICKS(value) (value)
using TaskFunction_t=void (*)(void*); using TaskHandle_t=void*;
struct Queue; using QueueHandle_t=Queue*;
QueueHandle_t xQueueCreate(UBaseType_t,UBaseType_t);
void vQueueDelete(QueueHandle_t);
BaseType_t xQueueSend(QueueHandle_t,const void*,TickType_t);
BaseType_t xQueueReceive(QueueHandle_t,void*,TickType_t);
BaseType_t xQueueOverwrite(QueueHandle_t,const void*);
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t,const char*,std::uint32_t,void*,UBaseType_t,TaskHandle_t*,BaseType_t);
struct portMUX_TYPE { int unused=0; };
#define portMUX_INITIALIZER_UNLOCKED {}
void fakeEnter(); void fakeExit();
#define portENTER_CRITICAL(mux) fakeEnter()
#define portEXIT_CRITICAL(mux) fakeExit()
std::int64_t esp_timer_get_time();
// The replay supplies the device clock ABI. Suppress the incidental host
// pthread header's different timeval definition (no host clock call is used).
#define _TIMEVAL_DEFINED
#define __timeval_defined 1
struct timeval { std::int64_t tv_sec=0,tv_usec=0; };
int gettimeofday(timeval*,void*);
struct esp_sntp_config_t { bool start=true,wait_for_sync=true; std::size_t num_of_servers=1; const char* servers[2]; };
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(server) {true,true,1,{server}}
#define ESP_SNTP_SERVER_LIST(...) {__VA_ARGS__}
#define ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(count,servers) {true,true,count,servers}
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t*);
esp_err_t esp_netif_sntp_sync_wait(TickType_t);
void mbedtls_platform_zeroize(void*,std::size_t);
esp_err_t esp_crt_bundle_attach(void*);
struct HttpClient; using esp_http_client_handle_t=HttpClient*;
enum esp_http_client_event_id_t { HTTP_EVENT_ERROR,HTTP_EVENT_ON_CONNECTED,HTTP_EVENT_HEADERS_SENT,HTTP_EVENT_ON_HEADER,HTTP_EVENT_ON_DATA,HTTP_EVENT_ON_FINISH,HTTP_EVENT_DISCONNECTED,HTTP_EVENT_REDIRECT };
struct esp_http_client_event_t {
    esp_http_client_event_id_t event_id; esp_http_client_handle_t client; void* data; int data_len;
    void* user_data; char* header_key; char* header_value;
};
using http_event_handle_cb=esp_err_t (*)(esp_http_client_event_t*);
enum esp_http_client_method_t { HTTP_METHOD_GET,HTTP_METHOD_POST };
enum esp_http_client_transport_t { HTTP_TRANSPORT_UNKNOWN,HTTP_TRANSPORT_OVER_TCP,HTTP_TRANSPORT_OVER_SSL };
struct esp_http_client_config_t {
    const char* url=nullptr; esp_http_client_method_t method=HTTP_METHOD_GET;
    int timeout_ms=0; bool disable_auto_redirect=false;
    http_event_handle_cb event_handler=nullptr; void* user_data=nullptr;
    esp_err_t (*crt_bundle_attach)(void*)=nullptr;
    esp_http_client_transport_t transport_type=HTTP_TRANSPORT_UNKNOWN;
};
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t*);
esp_err_t esp_http_client_set_header(esp_http_client_handle_t,const char*,const char*);
esp_err_t esp_http_client_open(esp_http_client_handle_t,int);
std::int64_t esp_http_client_fetch_headers(esp_http_client_handle_t);
int esp_http_client_get_status_code(esp_http_client_handle_t);
int esp_http_client_read(esp_http_client_handle_t,char*,int);
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t);
esp_err_t esp_http_client_close(esp_http_client_handle_t);
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t);
