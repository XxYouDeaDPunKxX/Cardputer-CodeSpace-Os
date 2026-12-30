#pragma once
#include <cstddef>
#include <cstdint>
using esp_err_t=int;
constexpr int ESP_OK=0,ESP_FAIL=-1,ESP_ERR_INVALID_RESPONSE=0x108;
using BaseType_t=int;
using TaskHandle_t=void*;
constexpr int pdFALSE=0;
enum eTaskState {eInvalid};
struct TaskStatus_t {std::uint64_t ulRunTimeCounter=0;};
TaskHandle_t xTaskGetIdleTaskHandleForCore(BaseType_t);
TaskHandle_t xTaskGetCurrentTaskHandle();
void vTaskGetInfo(TaskHandle_t,TaskStatus_t*,BaseType_t,eTaskState);
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t);
std::int64_t esp_timer_get_time();
constexpr unsigned MALLOC_CAP_INTERNAL=1,MALLOC_CAP_8BIT=2;
std::size_t heap_caps_get_free_size(unsigned);
std::size_t heap_caps_get_minimum_free_size(unsigned);
std::size_t heap_caps_get_largest_free_block(unsigned);
enum esp_reset_reason_t {ESP_RST_UNKNOWN,ESP_RST_SW};
esp_reset_reason_t esp_reset_reason();
using temperature_sensor_handle_t=void*;
constexpr int TEMPERATURE_SENSOR_CLK_SRC_DEFAULT=1;
struct temperature_sensor_config_t {int range_min,range_max,clk_src;struct {unsigned allow_pd;} flags;};
esp_err_t temperature_sensor_install(const temperature_sensor_config_t*,temperature_sensor_handle_t*);
esp_err_t temperature_sensor_enable(temperature_sensor_handle_t);
esp_err_t temperature_sensor_get_celsius(temperature_sensor_handle_t,float*);
esp_err_t temperature_sensor_disable(temperature_sensor_handle_t);
