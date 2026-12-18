#include "csos/audio_device.hpp"
#include <M5Unified.hpp>
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_attr.h"
#include "esp_log.h"
#include <atomic>
namespace csos {
namespace {
constexpr gpio_num_t pins[]{GPIO_NUM_41,GPIO_NUM_43,GPIO_NUM_42,GPIO_NUM_46};
class NativeAudioDevice final : public AudioDevice {
public:
    bool initialize() override {
        if(ready_)return true;
        if(tx_ || rx_ || codecOwned_ || pinsOwned_)return false;
        for(unsigned i=0;i<4;++i) {
            pinsOwned_|=1u<<i;
            if(!check(gpio_reset_pin(pins[i]),"audio pin reset"))return rollback();
        }
        i2s_chan_config_t channel=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1,I2S_ROLE_MASTER);
        channel.dma_desc_num=4;channel.dma_frame_num=AudioProfile::DeviceSamples;
        channel.auto_clear_after_cb=true;
        // Pinned SDK can return a TX handle even when RX allocation fails.
        if(!check(i2s_new_channel(&channel,&tx_,&rx_),"duplex channel allocation"))return rollback();
        i2s_std_config_t config{};
        config.clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(AudioProfile::Rate);
        config.slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_STEREO);
        config.gpio_cfg.mclk=I2S_GPIO_UNUSED;config.gpio_cfg.bclk=GPIO_NUM_41;
        config.gpio_cfg.ws=GPIO_NUM_43;config.gpio_cfg.dout=GPIO_NUM_42;config.gpio_cfg.din=GPIO_NUM_46;
        if(!check(i2s_channel_init_std_mode(tx_,&config),"TX standard mode") ||
           !check(i2s_channel_init_std_mode(rx_,&config),"RX standard mode"))return rollback();
        i2s_event_callbacks_t callbacks{};callbacks.on_recv_q_ovf=overflow;
        if(!check(i2s_channel_register_event_callback(rx_,&callbacks,this),"RX overflow callback"))return rollback();
        overflows_.store(0,std::memory_order_relaxed);
        AudioBlock silence{};std::size_t loaded=0;
        const auto preloaded=i2s_channel_preload_data(tx_,silence.data(),sizeof silence,&loaded);
        if(!complete(preloaded,loaded,sizeof silence,"TX silence preload"))return rollback();
        if(!check(i2s_channel_enable(tx_),"TX enable"))return rollback();
        txOn_=true;codecOwned_=true;
        // Combined source path; independent M5 speaker/microphone callbacks
        // must not reset this shared codec while the opposite path is active.
        // ES8311 SDP word length must match the16-bit Philips I2S bus.
        constexpr std::uint8_t init[][2]={{9,0x0c},{10,0x0c},{11,0},{12,0x20},{16,0x13},{17,0x7c},
            {0,0x80},{1,0xb5},{2,0x18},{13,1},{18,0},{19,0x10},{50,0xbf},{55,8}};
        if(!configure(init))return rollback();
        ready_=true;return true;
    }
    bool capture(bool enabled) override {
        if(!ready_)return false;
        if(enabled==rxOn_)return true;
        if(!enabled) {
            if(!check(i2s_channel_disable(rx_),"RX disable"))return false;
            rxOn_=false;return reg(1,0xb5);
        }
        overflows_.store(0,std::memory_order_relaxed);
        // Boost the analog microphone before ADC/encoding; the existing live
        // MicGain remains additional software gain. ADC volume stays at0dB.
        constexpr std::uint8_t start[][2]={{1,0xbf},{14,2},{20,0x1a},{23,0xbf},{28,0x6a}};
        if(!configure(start) || !check(i2s_channel_enable(rx_),"RX enable"))return false;
        rxOn_=true;return true;
    }
    bool write(const AudioBlock& block) override {
        if(!ready_ || !txOn_)return false;
        std::size_t written=0;
        const auto result=i2s_channel_write(tx_,block.data(),sizeof block,&written,30);
        return complete(result,written,sizeof block,"TX block");
    }
    bool read(AudioBlock& block) override {
        block.fill(0);
        if(!ready_ || !rxOn_)return false;
        std::size_t received=0;
        const auto result=i2s_channel_read(rx_,block.data(),sizeof block,&received,30);
        if(complete(result,received,sizeof block,"RX block"))return true;
        block.fill(0);return false;
    }
    bool close() override {
        ready_=false;
        if(rxOn_) {
            if(!check(i2s_channel_disable(rx_),"RX close"))return false;
            rxOn_=false;
        }
        if(txOn_) {
            if(!check(i2s_channel_disable(tx_),"TX close"))return false;
            txOn_=false;
        }
        if(rx_) {
            if(!check(i2s_del_channel(rx_),"RX deletion"))return false;
            rx_=nullptr;
        }
        if(tx_) {
            if(!check(i2s_del_channel(tx_),"TX deletion"))return false;
            tx_=nullptr;
        }
        if(codecOwned_) {
            constexpr std::uint8_t stop[][2]={{50,0},{14,0xff},{18,2},{13,0xfa}};
            if(!configure(stop))return false;
            codecOwned_=false;
        }
        for(unsigned i=0;i<4;++i)if(pinsOwned_&(1u<<i)) {
            if(!check(gpio_reset_pin(pins[i]),"audio pin release"))return false;
            pinsOwned_&=~(1u<<i);
        }
        return true;
    }
    std::uint32_t overflows() const override {return overflows_.load(std::memory_order_relaxed);}
private:
    static bool IRAM_ATTR overflow(i2s_chan_handle_t,i2s_event_data_t*,void* context) {
        static_cast<NativeAudioDevice*>(context)->overflows_.fetch_add(1,std::memory_order_relaxed);return false;
    }
    bool check(esp_err_t result,const char* operation) {
        if(result==ESP_OK)return true;
        ready_=false;ESP_LOGE("audio_device","%s failed: %s",operation,esp_err_to_name(result));return false;
    }
    bool complete(esp_err_t result,std::size_t actual,std::size_t expected,const char* operation) {
        if(!check(result,operation))return false;
        if(actual==expected)return true;
        ready_=false;ESP_LOGE("audio_device","%s incomplete: %u/%u bytes",operation,unsigned(actual),unsigned(expected));return false;
    }
    bool reg(std::uint8_t address,std::uint8_t value) {
        if(m5::In_I2C.writeRegister8(0x18,address,value,100000))return true;
        ready_=false;ESP_LOGE("audio_device","codec register %u failed",unsigned(address));return false;
    }
    template<std::size_t N>bool configure(const std::uint8_t (&values)[N][2]) {
        for(const auto& value:values)if(!reg(value[0],value[1]))return false;
        return true;
    }
    bool rollback() {close();return false;}
    i2s_chan_handle_t tx_=nullptr,rx_=nullptr;
    bool txOn_=false,rxOn_=false,codecOwned_=false,ready_=false;
    unsigned pinsOwned_=0;
    std::atomic<std::uint32_t> overflows_{0};
};
NativeAudioDevice device;
}
AudioDevice& audioDevice() {return device;}
} // namespace csos
