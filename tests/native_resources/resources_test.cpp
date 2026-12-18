#include "csos/device_resources.hpp"
#include "fake_idf.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
static std::int64_t clockUs=0;
static std::uint64_t idle[2]{};
static unsigned queries=0,heaps=0,details=0,installs=0,enables=0,reads=0,disables=0;
static bool absentIdle=false,installed=false,enabled=false;
static std::string failure;
static float temperature=37.5f;
static int handles[3]{};
std::int64_t esp_timer_get_time(){return clockUs;}
TaskHandle_t xTaskGetIdleTaskHandleForCore(BaseType_t core){CHECK(core==0||core==1);return absentIdle?nullptr:&handles[core];}
TaskHandle_t xTaskGetCurrentTaskHandle(){return &handles[2];}
void vTaskGetInfo(TaskHandle_t task,TaskStatus_t* out,BaseType_t stack,eTaskState state){
    CHECK((task==&handles[0]||task==&handles[1]) && stack==pdFALSE && state==eInvalid);
    ++queries;out->ulRunTimeCounter=idle[task==&handles[1]?1:0];
}
std::size_t heap_caps_get_free_size(unsigned caps){CHECK(caps==3);++heaps;return 50123;}
std::size_t heap_caps_get_minimum_free_size(unsigned caps){CHECK(caps==3);++details;return 40012;}
std::size_t heap_caps_get_largest_free_block(unsigned caps){CHECK(caps==3);++details;return 12345;}
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t task){CHECK(task==&handles[2]);++details;return 1701;}
esp_reset_reason_t esp_reset_reason(){++details;return ESP_RST_SW;}
esp_err_t temperature_sensor_install(const temperature_sensor_config_t* c,temperature_sensor_handle_t* out){
    CHECK(!installed && c->range_min==-10 && c->range_max==80 && c->clk_src==TEMPERATURE_SENSOR_CLK_SRC_DEFAULT && !c->flags.allow_pd);++installs;
    if(failure=="install")return ESP_FAIL;
    installed=true;*out=&handles[2];return ESP_OK;
}
esp_err_t temperature_sensor_enable(temperature_sensor_handle_t handle){
    CHECK(installed && handle==&handles[2] && !enabled);++enables;
    if(failure=="enable")return ESP_FAIL;
    enabled=true;return ESP_OK;
}
esp_err_t temperature_sensor_get_celsius(temperature_sensor_handle_t handle,float* out){
    CHECK(handle==&handles[2] && enabled);++reads;*out=temperature;return failure=="read"?ESP_FAIL:ESP_OK;
}
esp_err_t temperature_sensor_disable(temperature_sensor_handle_t handle){
    CHECK(handle==&handles[2] && enabled);++disables;
    if(failure=="disable")return ESP_FAIL;
    enabled=false;return ESP_OK;
}
int main(){
    auto out=deviceResources();CHECK(out.available && out.sampledUs==0 && out.cpuPercent==-1 && out.freeInternalBytes==50123);
    CHECK(queries==2 && heaps==1 && !details && !installs);
    clockUs=999999;out=deviceResources();CHECK(queries==2 && heaps==1 && !out.detailedAvailable);
    clockUs=1000000;idle[0]=idle[1]=500000;out=deviceResources();CHECK(out.cpuPercent==50 && queries==4 && heaps==2);
    failure="install";out=deviceResources(true);
    CHECK(out.detailedAvailable && out.detailedUs==1000000 && out.minimumInternalBytes==40012 && out.largestInternalBytes==12345);
    CHECK(out.mainStackFreeBytes==1701 && out.resetReason==ESP_RST_SW && !out.chipTemperatureValid && out.temperatureError==ESP_FAIL);
    CHECK(installs==1 && !enables && !reads && details==4);
    clockUs=2000000;deviceResources();CHECK(installs==1 && details==4);
    clockUs=5999999;deviceResources(true);CHECK(installs==1);
    clockUs=6000000;failure="enable";out=deviceResources(true);CHECK(!out.chipTemperatureValid && installs==2 && enables==1 && !reads && !enabled);
    clockUs=11000000;failure="read";out=deviceResources(true);CHECK(!out.chipTemperatureValid && out.temperatureError==ESP_FAIL && reads==1 && disables==1 && !enabled);
    clockUs=16000000;failure.clear();temperature=std::numeric_limits<float>::quiet_NaN();out=deviceResources(true);CHECK(!out.chipTemperatureValid && !enabled);
    clockUs=21000000;temperature=81;out=deviceResources(true);CHECK(!out.chipTemperatureValid && !enabled);
    clockUs=26000000;temperature=37.5f;out=deviceResources(true);CHECK(out.chipTemperatureValid && out.chipCelsius==37.5f && out.temperatureUs==26000000 && out.temperatureError==0 && !enabled);
    clockUs=31000000;failure="disable";out=deviceResources(true);CHECK(!out.chipTemperatureValid && out.temperatureError==ESP_FAIL && enabled);
    const auto atFailure=enables,readAtFailure=reads;clockUs=32000000;deviceResources();CHECK(enables==atFailure && reads==readAtFailure && enabled);
    // Retry cleanup on a later detailed request, before re-enabling or reading.
    failure.clear();deviceResources(true);CHECK(!enabled && enables==atFailure && reads==readAtFailure);
    clockUs=36000000;out=deviceResources(true);CHECK(out.chipTemperatureValid && enables==atFailure+1 && installs==2 && !enabled);
    clockUs=37000000;absentIdle=true;out=deviceResources();CHECK(out.cpuPercent==-1);
    clockUs=38000000;absentIdle=false;idle[0]=idle[1]=100;out=deviceResources();CHECK(out.cpuPercent==-1);
    clockUs=39000000;idle[0]=idle[1]=1000100;out=deviceResources();CHECK(out.cpuPercent==0);
    clockUs=0x100000300LL;idle[0]=idle[1]=0x100000100ULL;deviceResources();
    clockUs+=1000000;idle[0]+=500000;idle[1]+=500000;out=deviceResources();CHECK(out.cpuPercent==50 && out.sampledUs==0x1000f4540ULL);
    clockUs=-1;out=deviceResources();CHECK(!out.available && out.cpuPercent==-1 && !out.chipTemperatureValid);
    clockUs=100;out=deviceResources();CHECK(out.available && out.cpuPercent==-1);
    std::puts("PASS production native resource sampler: U64 idle CPU, bounded cadence, detailed-only cost, sensor ownership/faults and unknown recovery (simulated SDK I/O)");
}
