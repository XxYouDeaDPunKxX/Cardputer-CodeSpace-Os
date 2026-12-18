#pragma once
#include <cstddef>
#include <cstdint>
using esp_err_t=int;
constexpr int ESP_OK=0,ESP_FAIL=-1,ESP_ERR_NO_MEM=0x101,ESP_ERR_INVALID_ARG=0x102,
    ESP_ERR_INVALID_STATE=0x103,ESP_ERR_TIMEOUT=0x107;
using BaseType_t=int; using UBaseType_t=unsigned; using TickType_t=std::uint32_t;
using TaskHandle_t=void*;
constexpr int pdTRUE=1; constexpr TickType_t portMAX_DELAY=0xffffffffu;
constexpr int pdPASS=1;
using TaskFunction_t=void (*)(void*);
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t,const char*,std::uint32_t,void*,UBaseType_t,TaskHandle_t*,int);
#define pdMS_TO_TICKS(value) (value)
TaskHandle_t xTaskGetCurrentTaskHandle();
void vTaskDelay(TickType_t);
struct portMUX_TYPE { int unused=0; };
#define portMUX_INITIALIZER_UNLOCKED {}
void fakeEnter(); void fakeExit();
#define portENTER_CRITICAL(mux) (static_cast<void>(mux),fakeEnter())
#define portEXIT_CRITICAL(mux) (static_cast<void>(mux),fakeExit())
struct StreamBuffer; using StreamBufferHandle_t=StreamBuffer*;
StreamBufferHandle_t xStreamBufferCreate(std::size_t,std::size_t);
void vStreamBufferDelete(StreamBufferHandle_t);
std::size_t xStreamBufferSend(StreamBufferHandle_t,const void*,std::size_t,TickType_t);
std::size_t xStreamBufferReceive(StreamBufferHandle_t,void*,std::size_t,TickType_t);
std::int64_t esp_timer_get_time();
enum esp_log_level_t { ESP_LOG_NONE,ESP_LOG_ERROR,ESP_LOG_WARN,ESP_LOG_INFO,ESP_LOG_DEBUG,ESP_LOG_VERBOSE };
void esp_log_level_set(const char*,esp_log_level_t);
esp_err_t esp_crt_bundle_attach(void*);
#define _TIMEVAL_DEFINED
#define __timeval_defined 1
struct timeval { std::int64_t tv_sec=0,tv_usec=0; };
int gettimeofday(timeval*,void*);
struct esp_sntp_config_t { bool start=true,wait_for_sync=true; std::size_t num_of_servers=1; const char* servers[2]; };
#define ESP_SNTP_SERVER_LIST(...) {__VA_ARGS__}
#define ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(count,servers) {true,true,count,servers}
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t*);
esp_err_t esp_netif_sntp_sync_wait(TickType_t);
struct Queue; using QueueHandle_t=Queue*;
QueueHandle_t xQueueCreate(UBaseType_t,UBaseType_t);
void vQueueDelete(QueueHandle_t);
BaseType_t xQueueSend(QueueHandle_t,const void*,TickType_t);
BaseType_t xQueueReceive(QueueHandle_t,void*,TickType_t);
constexpr unsigned MALLOC_CAP_INTERNAL=1,MALLOC_CAP_8BIT=2;
constexpr unsigned MALLOC_CAP_DMA=4;
void* heap_caps_malloc(std::size_t,unsigned);
void heap_caps_free(void*);
std::size_t heap_caps_get_free_size(unsigned);
std::size_t heap_caps_get_minimum_free_size(unsigned);
std::size_t heap_caps_get_largest_free_block(unsigned);
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t);
