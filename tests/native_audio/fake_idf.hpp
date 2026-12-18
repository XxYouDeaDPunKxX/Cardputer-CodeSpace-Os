#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
using esp_err_t=int;
constexpr int ESP_OK=0,ESP_FAIL=-1;
#define IRAM_ATTR
extern char fakeLastLog[256];
inline void fakeLog(const char*,const char* format,...) {
    std::va_list args;va_start(args,format);std::vsnprintf(fakeLastLog,256,format,args);va_end(args);
}
#define ESP_LOGE(...) fakeLog(__VA_ARGS__)
const char* esp_err_to_name(int);
using gpio_num_t=int;
constexpr int GPIO_NUM_41=41,GPIO_NUM_43=43,GPIO_NUM_42=42,GPIO_NUM_46=46,I2S_GPIO_UNUSED=-1;
int gpio_reset_pin(int);
namespace m5 { struct I2c { bool writeRegister8(std::uint8_t,std::uint8_t,std::uint8_t,std::uint32_t); }; extern I2c In_I2C; }
constexpr int I2S_NUM_1=1,I2S_ROLE_MASTER=1,I2S_DATA_BIT_WIDTH_16BIT=16,I2S_SLOT_MODE_STEREO=2;
struct i2s_chan_config_t { int id=0,role=0;unsigned dma_desc_num=0,dma_frame_num=0;bool auto_clear_after_cb=false; };
#define I2S_CHANNEL_DEFAULT_CONFIG(id,role) {id,role,6,240,false}
struct i2s_std_clk_config_t { unsigned sample_rate_hz=0; };
#define I2S_STD_CLK_DEFAULT_CONFIG(rate) {rate}
struct i2s_std_slot_config_t { int data_bit_width=0,slot_mode=0; };
#define I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(bits,mode) {bits,mode}
struct i2s_std_gpio_config_t { int mclk=0,bclk=0,ws=0,dout=0,din=0; };
struct i2s_std_config_t { i2s_std_clk_config_t clk_cfg; i2s_std_slot_config_t slot_cfg; i2s_std_gpio_config_t gpio_cfg; };
struct Channel;using i2s_chan_handle_t=Channel*;
struct i2s_event_data_t {};
using i2s_callback=bool(*)(i2s_chan_handle_t,i2s_event_data_t*,void*);
struct i2s_event_callbacks_t { i2s_callback on_recv_q_ovf=nullptr; };
int i2s_new_channel(const i2s_chan_config_t*,Channel**,Channel**);
int i2s_channel_init_std_mode(Channel*,const i2s_std_config_t*);
int i2s_channel_register_event_callback(Channel*,const i2s_event_callbacks_t*,void*);
int i2s_channel_preload_data(Channel*,const void*,std::size_t,std::size_t*);
int i2s_channel_enable(Channel*);
int i2s_channel_disable(Channel*);
int i2s_del_channel(Channel*);
int i2s_channel_write(Channel*,const void*,std::size_t,std::size_t*,std::uint32_t);
int i2s_channel_read(Channel*,void*,std::size_t,std::size_t*,std::uint32_t);
