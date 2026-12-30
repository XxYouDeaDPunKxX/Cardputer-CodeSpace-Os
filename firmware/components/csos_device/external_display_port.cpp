#include "csos/external_devices.hpp"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_lcd_ili9341.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_touch_xpt2046.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

#if !CONFIG_XPT2046_INTERRUPT_MODE || CONFIG_XPT2046_Z_THRESHOLD != 301 || CONFIG_XPT2046_CONVERT_ADC_TO_COORDS
#error "Native touch requires PENIRQ power bits, canonical pressure threshold and raw ADC coordinates"
#endif

namespace csos {
namespace {

bool checked(esp_err_t result, const char* operation) {
    if (result == ESP_OK) return true;
    ESP_LOGE("display", "%s failed: %s", operation, esp_err_to_name(result));
    return false;
}

class NativeDisplayPort final : public DisplayPort {
public:
    bool initialize() override {
        if (busOwned_ || done_ || panel_ || lcdIo_ || touch_ || touchIo_ || irqOwned_) return false;
        if (!checked(gpio_set_level(GPIO_NUM_13, 0), "backlight off") ||
            !checked(gpio_set_direction(GPIO_NUM_13, GPIO_MODE_OUTPUT), "backlight output"))
            return false;
        done_ = xSemaphoreCreateBinary();
        if (!done_) return false;
        spi_bus_config_t bus{};
        bus.mosi_io_num = 14;
        bus.miso_io_num = 39;
        bus.sclk_io_num = 40;
        bus.quadwp_io_num = -1;
        bus.quadhd_io_num = -1;
        bus.max_transfer_sz = ExternalDisplay::MaxRegionBytes;
        if (!checked(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO), "SPI2 initialization"))
            return rollback();
        busOwned_ = true;
        esp_lcd_panel_io_spi_config_t lcd{};
        lcd.cs_gpio_num = 5;
        lcd.dc_gpio_num = 6;
        lcd.pclk_hz = 40000000;
        lcd.trans_queue_depth = 1;
        lcd.lcd_cmd_bits = 8;
        lcd.lcd_param_bits = 8;
        lcd.on_color_trans_done = colorDone;
        lcd.user_ctx = this;
        if (!checked(esp_lcd_new_panel_io_spi(SPI2_HOST, &lcd, &lcdIo_), "LCD I/O creation"))
            return rollback();
        esp_lcd_panel_dev_config_t config{};
        config.reset_gpio_num = 3;
        config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR;
        config.bits_per_pixel = 16;
        if (!checked(esp_lcd_new_panel_ili9341(lcdIo_, &config, &panel_), "ILI9341 creation") ||
            !checked(esp_lcd_panel_reset(panel_), "ILI9341 reset") ||
            !checked(esp_lcd_panel_init(panel_), "ILI9341 initialization") ||
            !checked(esp_lcd_panel_swap_xy(panel_, true), "landscape axes") ||
            !checked(esp_lcd_panel_mirror(panel_, true, true), "landscape orientation") ||
            !checked(esp_lcd_panel_disp_on_off(panel_, true), "LCD display on"))
            return rollback();
        esp_lcd_panel_io_spi_config_t touchIo{};
        touchIo.cs_gpio_num = 15;
        touchIo.dc_gpio_num = GPIO_NUM_NC;
        touchIo.pclk_hz = ESP_LCD_TOUCH_SPI_CLOCK_HZ;
        touchIo.trans_queue_depth = 1;
        touchIo.lcd_cmd_bits = 8;
        touchIo.lcd_param_bits = 8;
        if (!checked(esp_lcd_new_panel_io_spi(SPI2_HOST, &touchIo, &touchIo_), "touch I/O creation"))
            return rollback();
        esp_lcd_touch_config_t touchConfig{};
        touchConfig.x_max = 4096;
        touchConfig.y_max = 4096;
        touchConfig.rst_gpio_num = GPIO_NUM_NC;
        touchConfig.int_gpio_num = GPIO_NUM_NC;
        if (!checked(esp_lcd_touch_new_spi_xpt2046(touchIo_, &touchConfig, &touch_), "XPT2046 creation"))
            return rollback();
        gpio_config_t irq{};
        irq.pin_bit_mask=std::uint64_t{1}<<GPIO_NUM_4;
        irq.mode=GPIO_MODE_INPUT;
        irq.pull_up_en=GPIO_PULLUP_DISABLE; irq.pull_down_en=GPIO_PULLDOWN_DISABLE;
        irq.intr_type=GPIO_INTR_DISABLE;
        // Own even a partial GPIO setup until checked rollback. No ISR service.
        irqOwned_=true;
        if(!checked(gpio_config(&irq),"touch IRQ input")) return rollback();
        touchArmed_=false;
        ledc_timer_config_t timer{};
        timer.speed_mode=LEDC_LOW_SPEED_MODE;timer.timer_num=LEDC_TIMER_2;
        timer.duty_resolution=LEDC_TIMER_9_BIT;timer.freq_hz=12000;timer.clk_cfg=LEDC_AUTO_CLK;
        if(!checked(ledc_timer_config(&timer),"backlight timer"))return rollback();
        timerOwned_=true;
        ledc_channel_config_t light{};
        light.gpio_num=13;light.speed_mode=LEDC_LOW_SPEED_MODE;light.channel=LEDC_CHANNEL_5;
        light.intr_type=LEDC_INTR_DISABLE;light.timer_sel=LEDC_TIMER_2;
        // A failed setup may have touched the channel; retain its cleanup.
        channelOwned_=true;
        if(!checked(ledc_channel_config(&light),"backlight channel") || !setBrightness(255))return rollback();
        return true;
    }

    bool setBrightness(std::uint8_t value) override {
        if(!channelOwned_)return false;
        // Pinned M5GFX Light_PWM,9-bit, offset0, non-inverted. Single app owner;
        // no fade service or SDK callback uses this independent channel.
        const unsigned duty=(unsigned(value)*257+64)>>7;
        return checked(ledc_set_duty(LEDC_LOW_SPEED_MODE,LEDC_CHANNEL_5,duty),"backlight duty") &&
               checked(ledc_update_duty(LEDC_LOW_SPEED_MODE,LEDC_CHANNEL_5),"backlight update");
    }

    bool beginImage(PixelRegion r) override {
        if(active_ || imageOpen_ || !panel_ || !lcdIo_ || !done_)return false;
        if(!window(r) || !checked(esp_lcd_panel_io_tx_param(lcdIo_,0x2C,nullptr,0),"image memory write"))return false;
        imageOpen_=true;
        return true;
    }

    void endImage() override { imageOpen_=false; }

    bool submit(PixelRegion r, const std::uint8_t* bytes, std::size_t size) override {
        if (active_ || !panel_ || !done_ || size > ExternalDisplay::MaxRegionBytes ||
            !esp_ptr_internal(bytes) || !esp_ptr_dma_capable(bytes) ||
            (reinterpret_cast<std::uintptr_t>(bytes) & 3) != 0) return false;
        if (xSemaphoreTake(done_, 0) == pdTRUE) return false;
        // The selected vendor bitmap helper discards tx_color errors. Keep
        // checked addressing/transfer here; no panel gaps are configured.
        if(!imageOpen_ && !window(r))return false;
        // The bus maximum equals the largest supplied whole-width band. Keep
        // one SDK color queue operation: if it fails, no earlier color chunk
        // from this call retained the caller's buffer. SPI DMA descriptor
        // chaining belongs to the SDK; adjacent LCD windows are not introduced.
        active_ = true;
        // Pinned SDK fixed-window streaming: byte-complete ILI9341 data can
        // pause at CS boundaries without restarting RAMWR for each band.
        if (!checked(esp_lcd_panel_io_tx_color(lcdIo_, imageOpen_?-1:0x2C, bytes, size), "RGB565 submission")) {
            active_ = false;
            return false;
        }
        return true;
    }

    bool completed() override {
        return takeCompletion(0);
    }
    bool waitCompletion() override { return takeCompletion(pdMS_TO_TICKS(1)); }

    bool readTouch(RawTouch& out) override {
        out = {};
        if (active_ || !touch_ || !lcdIo_ || !irqOwned_) return false;
        const bool before=gpio_get_level(GPIO_NUM_4)==0;
        if(touchArmed_ && !before) return true;
        // Reclaim the LCD transaction descriptor after its completion callback
        // before transferring shared SPI2 ownership to touch.
        if (!checked(esp_lcd_panel_io_tx_param(lcdIo_, -1, nullptr, 0), "LCD completion fence") ||
            !checked(esp_lcd_touch_read_data(touch_), "raw touch read")) return false;
        // First read also re-arms PENIRQ if previous software left PD0=1.
        touchArmed_=true;
        const bool contact=before && gpio_get_level(GPIO_NUM_4)==0;
        out.contact=contact;
        std::uint16_t x = 0, y = 0, pressure = 0;
        std::uint8_t count = 0;
        const bool pressed = esp_lcd_touch_get_coordinates(touch_, &x, &y, &pressure, &count, 1);
        // Pinned native driver computes z1+4096-z2; source uses4095.
        if (contact && pressed && count == 1 && pressure) out = {true, x, y,static_cast<std::uint16_t>(pressure-1),true};
        return true;
    }

    bool close() override {
        if (active_) return false;
        imageOpen_=false;
        if (!checked(gpio_set_level(GPIO_NUM_13, 0), "backlight off")) return false;
        if(channelOwned_) {
            if(!checked(ledc_stop(LEDC_LOW_SPEED_MODE,LEDC_CHANNEL_5,0),"backlight stop"))return false;
            channelOwned_=false;
        }
        if(timerOwned_) {
            if(!checked(ledc_timer_pause(LEDC_LOW_SPEED_MODE,LEDC_TIMER_2),"backlight timer pause"))return false;
            ledc_timer_config_t timer{};
            timer.speed_mode=LEDC_LOW_SPEED_MODE;timer.timer_num=LEDC_TIMER_2;timer.deconfigure=true;
            if(!checked(ledc_timer_config(&timer),"backlight timer release"))return false;
            timerOwned_=false;
        }
        // Stop on a failed deletion, retaining the remaining handle ownership
        // so a later explicit close can retry without freeing a live resource.
        if (touch_) {
            if (!checked(esp_lcd_touch_del(touch_), "touch deletion")) return false;
            touch_ = nullptr;
        }
        if(irqOwned_) {
            if(!checked(gpio_reset_pin(GPIO_NUM_4),"touch IRQ release")) return false;
            irqOwned_=false;touchArmed_=false;
        }
        if (touchIo_) {
            if (!checked(esp_lcd_panel_io_del(touchIo_), "touch I/O deletion")) return false;
            touchIo_ = nullptr;
        }
        if (panel_) {
            if (!checked(esp_lcd_panel_del(panel_), "panel deletion")) return false;
            panel_ = nullptr;
        }
        if (lcdIo_) {
            if (!checked(esp_lcd_panel_io_del(lcdIo_), "LCD I/O deletion")) return false;
            lcdIo_ = nullptr;
        }
        if (busOwned_) {
            if (!checked(spi_bus_free(SPI2_HOST), "SPI2 release")) return false;
            busOwned_ = false;
        }
        if (done_) { vSemaphoreDelete(done_); done_ = nullptr; }
        return true;
    }

private:
    bool takeCompletion(TickType_t wait) {
        if(!active_ || xSemaphoreTake(done_,wait)!=pdTRUE)return false;
        active_=false;
        return true;
    }
    bool window(PixelRegion r) {
        const unsigned xEnd=r.x+r.width-1,yEnd=r.y+r.height-1;
        const std::uint8_t columns[]{static_cast<std::uint8_t>(r.x>>8),static_cast<std::uint8_t>(r.x),
            static_cast<std::uint8_t>(xEnd>>8),static_cast<std::uint8_t>(xEnd)};
        const std::uint8_t rows[]{static_cast<std::uint8_t>(r.y>>8),static_cast<std::uint8_t>(r.y),
            static_cast<std::uint8_t>(yEnd>>8),static_cast<std::uint8_t>(yEnd)};
        return checked(esp_lcd_panel_io_tx_param(lcdIo_,0x2A,columns,sizeof columns),"column window") &&
            checked(esp_lcd_panel_io_tx_param(lcdIo_,0x2B,rows,sizeof rows),"row window");
    }
    static bool IRAM_ATTR colorDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void* context) {
        auto* port = static_cast<NativeDisplayPort*>(context);
        BaseType_t wake = pdFALSE;
        xSemaphoreGiveFromISR(port->done_, &wake);
        return wake == pdTRUE;
    }
    bool rollback() { close(); return false; }
    bool busOwned_ = false, active_ = false, imageOpen_ = false;
    bool timerOwned_=false,channelOwned_=false;
    bool irqOwned_=false,touchArmed_=false;
    SemaphoreHandle_t done_ = nullptr;
    esp_lcd_panel_handle_t panel_ = nullptr;
    esp_lcd_panel_io_handle_t lcdIo_ = nullptr, touchIo_ = nullptr;
    esp_lcd_touch_handle_t touch_ = nullptr;
};

NativeDisplayPort port;
ExternalDisplay display(port);
}

ExternalDisplay& externalDisplay() { return display; }

} // namespace csos
