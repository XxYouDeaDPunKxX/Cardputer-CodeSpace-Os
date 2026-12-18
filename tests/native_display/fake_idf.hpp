#pragma once
#include <cstddef>
#include <cstdint>
using esp_err_t=int; constexpr int ESP_OK=0,ESP_FAIL=-1;
constexpr int GPIO_NUM_13=13,GPIO_NUM_NC=-1,GPIO_MODE_OUTPUT=1,SPI2_HOST=2,SPI_DMA_CH_AUTO=3;
constexpr int GPIO_NUM_4=4,GPIO_MODE_INPUT=2,GPIO_INTR_DISABLE=0,GPIO_PULLUP_DISABLE=0,GPIO_PULLDOWN_DISABLE=0;
struct gpio_config_t { std::uint64_t pin_bit_mask=0; int mode=0,pull_up_en=0,pull_down_en=0,intr_type=0; };
esp_err_t gpio_config(const gpio_config_t*);
int gpio_get_level(int);
esp_err_t gpio_reset_pin(int);
constexpr int LCD_RGB_ELEMENT_ORDER_BGR=1,ESP_LCD_TOUCH_SPI_CLOCK_HZ=1000000;
using BaseType_t=int; using TickType_t=std::uint32_t;
constexpr TickType_t pdMS_TO_TICKS(unsigned ms) { return ms; }
constexpr int pdTRUE=1,pdFALSE=0;
#define IRAM_ATTR
inline void fakeLog(const char*,const char*,...) {}
#define ESP_LOGE(...) fakeLog(__VA_ARGS__)
const char* esp_err_to_name(esp_err_t);
esp_err_t gpio_set_level(int,int);
esp_err_t gpio_set_direction(int,int);
enum ledc_mode_t { LEDC_LOW_SPEED_MODE };
enum ledc_timer_t { LEDC_TIMER_2=2 };
enum ledc_channel_t { LEDC_CHANNEL_5=5 };
enum ledc_timer_bit_t { LEDC_TIMER_9_BIT=9 };
enum ledc_clk_cfg_t { LEDC_AUTO_CLK };
enum ledc_intr_type_t { LEDC_INTR_DISABLE };
struct ledc_timer_config_t {
    ledc_mode_t speed_mode{};ledc_timer_t timer_num{};ledc_timer_bit_t duty_resolution{};
    unsigned freq_hz=0;ledc_clk_cfg_t clk_cfg{};bool deconfigure=false;
};
struct ledc_channel_config_t {
    int gpio_num=0;ledc_mode_t speed_mode{};ledc_channel_t channel{};
    ledc_intr_type_t intr_type{};ledc_timer_t timer_sel{};unsigned duty=0,hpoint=0;
};
esp_err_t ledc_timer_config(const ledc_timer_config_t*);
esp_err_t ledc_channel_config(const ledc_channel_config_t*);
esp_err_t ledc_set_duty(ledc_mode_t,ledc_channel_t,unsigned);
esp_err_t ledc_update_duty(ledc_mode_t,ledc_channel_t);
esp_err_t ledc_stop(ledc_mode_t,ledc_channel_t,unsigned);
esp_err_t ledc_timer_pause(ledc_mode_t,ledc_timer_t);
struct spi_bus_config_t { int mosi_io_num=-1,miso_io_num=-1,sclk_io_num=-1,quadwp_io_num=-1,quadhd_io_num=-1,max_transfer_sz=0; };
esp_err_t spi_bus_initialize(int,const spi_bus_config_t*,int);
esp_err_t spi_bus_free(int);
struct Semaphore; using SemaphoreHandle_t=Semaphore*;
SemaphoreHandle_t xSemaphoreCreateBinary();
BaseType_t xSemaphoreTake(SemaphoreHandle_t,TickType_t);
BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t,BaseType_t*);
void vSemaphoreDelete(SemaphoreHandle_t);
struct PanelIo; using esp_lcd_panel_io_handle_t=PanelIo*;
struct Panel; using esp_lcd_panel_handle_t=Panel*;
struct Touch; using esp_lcd_touch_handle_t=Touch*;
struct esp_lcd_panel_io_event_data_t {};
using color_done_t=bool (*)(esp_lcd_panel_io_handle_t,esp_lcd_panel_io_event_data_t*,void*);
struct esp_lcd_panel_io_spi_config_t {
    int cs_gpio_num=-1,dc_gpio_num=-1,pclk_hz=0,trans_queue_depth=0,lcd_cmd_bits=0,lcd_param_bits=0;
    color_done_t on_color_trans_done=nullptr; void* user_ctx=nullptr;
};
struct esp_lcd_panel_dev_config_t { int reset_gpio_num=-1,rgb_ele_order=0,bits_per_pixel=0; };
struct esp_lcd_touch_config_t { unsigned x_max=0,y_max=0; int rst_gpio_num=-1,int_gpio_num=-1; };
esp_err_t esp_lcd_new_panel_io_spi(int,const esp_lcd_panel_io_spi_config_t*,esp_lcd_panel_io_handle_t*);
esp_err_t esp_lcd_new_panel_ili9341(esp_lcd_panel_io_handle_t,const esp_lcd_panel_dev_config_t*,esp_lcd_panel_handle_t*);
esp_err_t esp_lcd_panel_reset(esp_lcd_panel_handle_t);
esp_err_t esp_lcd_panel_init(esp_lcd_panel_handle_t);
esp_err_t esp_lcd_panel_swap_xy(esp_lcd_panel_handle_t,bool);
esp_err_t esp_lcd_panel_mirror(esp_lcd_panel_handle_t,bool,bool);
esp_err_t esp_lcd_panel_disp_on_off(esp_lcd_panel_handle_t,bool);
esp_err_t esp_lcd_new_panel_io_spi(int,const esp_lcd_panel_io_spi_config_t*,esp_lcd_panel_io_handle_t*);
esp_err_t esp_lcd_touch_new_spi_xpt2046(esp_lcd_panel_io_handle_t,const esp_lcd_touch_config_t*,esp_lcd_touch_handle_t*);
esp_err_t esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t,int,const void*,std::size_t);
esp_err_t esp_lcd_panel_io_tx_color(esp_lcd_panel_io_handle_t,int,const void*,std::size_t);
bool esp_ptr_internal(const void*);
bool esp_ptr_dma_capable(const void*);
esp_err_t esp_lcd_touch_read_data(esp_lcd_touch_handle_t);
bool esp_lcd_touch_get_coordinates(esp_lcd_touch_handle_t,std::uint16_t*,std::uint16_t*,std::uint16_t*,std::uint8_t*,std::uint8_t);
esp_err_t esp_lcd_touch_del(esp_lcd_touch_handle_t);
esp_err_t esp_lcd_panel_io_del(esp_lcd_panel_io_handle_t);
esp_err_t esp_lcd_panel_del(esp_lcd_panel_handle_t);
