#include "csos/external_devices.hpp"
#include "fake_idf.hpp"
#include <array>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct Semaphore { bool given=false; };
struct PanelIo { esp_lcd_panel_io_spi_config_t config; };
struct Panel {};
struct Touch {};
static unsigned ioAlive=0,panelAlive=0,touchAlive=0,semaphoreAlive=0,busAlive=0;
static int busMaximum=0,failedParam=0;
static bool colorFailure=false,internal=true,dma=true,deleteTouchFailure=false;
static unsigned colorCalls=0,touchCalls=0,fences=0;
static const void* retained=nullptr;
static std::size_t retainedSize=0;
static PanelIo* lcd=nullptr;
static std::vector<std::uint8_t> columns,rows;
static unsigned columnCommands=0,rowCommands=0,writeCommands=0,continuations=0;
static unsigned cursorX=0,cursorY=0;
static bool memoryWrite=false;
static std::vector<std::uint8_t> panelPixels(320*240*2);
static unsigned coordinate(const std::vector<std::uint8_t>& v,unsigned at) { return unsigned(v[at])*256+v[at+1]; }
static void startMemoryWrite() {CHECK(columns.size()==4 && rows.size()==4);cursorX=coordinate(columns,0);cursorY=coordinate(rows,0);memoryWrite=true;++writeCommands;}
static bool timerOwned=false,channelOwned=false,timerPaused=false;
static unsigned duty=0,stagedDuty=0;
static int pwmFailure=0;
static bool irqOwned=false,irqConfigureFailure=false,irqResetFailure=false,irqDropsDuringRead=false,touchReadFailure=false;
static int irqLevel=0;
static std::uint16_t nativePressure=600;
static bool nativePoint=true;
static bool completeDuringWait=false;
static unsigned boundedWaits=0;
static void complete();
int gpio_config(const gpio_config_t* c) {
    CHECK(!irqOwned && c->pin_bit_mask==(1ull<<4) && c->mode==GPIO_MODE_INPUT &&
        c->pull_up_en==GPIO_PULLUP_DISABLE && c->pull_down_en==GPIO_PULLDOWN_DISABLE && c->intr_type==GPIO_INTR_DISABLE);
    irqOwned=true;return irqConfigureFailure?ESP_FAIL:ESP_OK;
}
int gpio_get_level(int pin) { CHECK(pin==4 && irqOwned);return irqLevel; }
int gpio_reset_pin(int pin) { CHECK(pin==4 && irqOwned);if(irqResetFailure)return ESP_FAIL;irqOwned=false;return ESP_OK; }
int ledc_timer_config(const ledc_timer_config_t* c) {
    CHECK(c->speed_mode==LEDC_LOW_SPEED_MODE && c->timer_num==LEDC_TIMER_2);
    if(c->deconfigure) {
        if(pwmFailure==6)return ESP_FAIL;
        CHECK(timerOwned && timerPaused && !channelOwned);timerOwned=false;return ESP_OK;
    }
    CHECK(!timerOwned && c->freq_hz==12000 && c->duty_resolution==LEDC_TIMER_9_BIT && c->clk_cfg==LEDC_AUTO_CLK);
    if(pwmFailure==1)return ESP_FAIL;
    timerOwned=true;timerPaused=false;return ESP_OK;
}
int ledc_channel_config(const ledc_channel_config_t* c) {
    CHECK(timerOwned && !channelOwned && c->gpio_num==13 && c->channel==LEDC_CHANNEL_5 &&
        c->speed_mode==LEDC_LOW_SPEED_MODE && c->timer_sel==LEDC_TIMER_2 && !c->duty && !c->hpoint);
    if(pwmFailure==2)return ESP_FAIL;
    channelOwned=true;duty=0;return ESP_OK;
}
int ledc_set_duty(ledc_mode_t mode,ledc_channel_t ch,unsigned value) {
    CHECK(mode==LEDC_LOW_SPEED_MODE && ch==LEDC_CHANNEL_5 && channelOwned && value<=512);
    if(pwmFailure==3)return ESP_FAIL;
    stagedDuty=value;return ESP_OK;
}
int ledc_update_duty(ledc_mode_t mode,ledc_channel_t ch) {
    CHECK(mode==LEDC_LOW_SPEED_MODE && ch==LEDC_CHANNEL_5 && channelOwned);
    if(pwmFailure==4)return ESP_FAIL;
    duty=stagedDuty;return ESP_OK;
}
int ledc_stop(ledc_mode_t mode,ledc_channel_t ch,unsigned idle) {
    CHECK(mode==LEDC_LOW_SPEED_MODE && ch==LEDC_CHANNEL_5 && !idle && timerOwned);
    if(pwmFailure==5)return ESP_FAIL;
    channelOwned=false;duty=0;return ESP_OK;
}
int ledc_timer_pause(ledc_mode_t mode,ledc_timer_t timer) {
    CHECK(mode==LEDC_LOW_SPEED_MODE && timer==LEDC_TIMER_2 && timerOwned && !channelOwned);
    if(pwmFailure==7)return ESP_FAIL;
    timerPaused=true;return ESP_OK;
}
const char* esp_err_to_name(int) { return "simulated-error"; }
int gpio_set_level(int pin,int value) { CHECK(pin==13 && (value==0 || value==1)); return ESP_OK; }
int gpio_set_direction(int pin,int mode) { CHECK(pin==13 && mode==GPIO_MODE_OUTPUT); return ESP_OK; }
int spi_bus_initialize(int host,const spi_bus_config_t* config,int channel) {
    CHECK(host==SPI2_HOST && channel==SPI_DMA_CH_AUTO && !busAlive); ++busAlive;
    CHECK(config->mosi_io_num==14 && config->miso_io_num==39 && config->sclk_io_num==40);
    busMaximum=config->max_transfer_sz; return ESP_OK;
}
int spi_bus_free(int host) { CHECK(host==SPI2_HOST && busAlive && !retained); --busAlive; return ESP_OK; }
SemaphoreHandle_t xSemaphoreCreateBinary() { ++semaphoreAlive; return new Semaphore; }
int xSemaphoreTake(SemaphoreHandle_t semaphore,TickType_t wait) {
    CHECK(wait<=1);
    if(wait) {
        ++boundedWaits;
        if(completeDuringWait) {completeDuringWait=false;complete();}
    }
    if(!semaphore->given)return 0;
    semaphore->given=false;return pdTRUE;
}
int xSemaphoreGiveFromISR(SemaphoreHandle_t semaphore,int* wake) { CHECK(!semaphore->given); semaphore->given=true; *wake=pdFALSE; return pdTRUE; }
void vSemaphoreDelete(SemaphoreHandle_t semaphore) { CHECK(semaphoreAlive); --semaphoreAlive; delete semaphore; }
int esp_lcd_new_panel_io_spi(int host,const esp_lcd_panel_io_spi_config_t* config,PanelIo** out) {
    CHECK(host==SPI2_HOST && config->trans_queue_depth==1 && config->lcd_cmd_bits==8 && config->lcd_param_bits==8);
    *out=new PanelIo{*config}; ++ioAlive;
    if(config->cs_gpio_num==5) { CHECK(config->dc_gpio_num==6 && config->on_color_trans_done && config->pclk_hz==40000000); lcd=*out; }
    else CHECK(config->cs_gpio_num==15 && config->dc_gpio_num==GPIO_NUM_NC && config->pclk_hz==ESP_LCD_TOUCH_SPI_CLOCK_HZ);
    return ESP_OK;
}
int esp_lcd_new_panel_ili9341(PanelIo* io,const esp_lcd_panel_dev_config_t* config,Panel** out) {
    CHECK(io==lcd && config->reset_gpio_num==3 && config->rgb_ele_order==LCD_RGB_ELEMENT_ORDER_BGR && config->bits_per_pixel==16);
    *out=new Panel; ++panelAlive; return ESP_OK;
}
int esp_lcd_panel_reset(Panel*) { memoryWrite=false;return ESP_OK; }
int esp_lcd_panel_init(Panel*) { return ESP_OK; }
int esp_lcd_panel_swap_xy(Panel*,bool swap) { CHECK(swap); return ESP_OK; }
int esp_lcd_panel_mirror(Panel*,bool x,bool y) { CHECK(x && y); return ESP_OK; }
int esp_lcd_panel_disp_on_off(Panel*,bool on) { CHECK(on); return ESP_OK; }
int esp_lcd_touch_new_spi_xpt2046(PanelIo* io,const esp_lcd_touch_config_t* config,Touch** out) {
    CHECK(io!=lcd && config->x_max==4096 && config->y_max==4096 && config->int_gpio_num==GPIO_NUM_NC);
    *out=new Touch; ++touchAlive; return ESP_OK;
}
int esp_lcd_panel_io_tx_param(PanelIo* io,int command,const void* bytes,std::size_t size) {
    CHECK(io==lcd && !retained);
    if(command==failedParam) return ESP_FAIL;
    if(command==-1) { CHECK(!bytes && !size); ++fences; return ESP_OK; }
    if(command==0x2C) {CHECK(!bytes && !size);startMemoryWrite();return ESP_OK;}
    CHECK(size==4 && (command==0x2A || command==0x2B));
    if(command==0x2A)++columnCommands;else ++rowCommands;
    const auto* data=static_cast<const std::uint8_t*>(bytes);
    (command==0x2A?columns:rows).assign(data,data+size); return ESP_OK;
}
int esp_lcd_panel_io_tx_color(PanelIo* io,int command,const void* data,std::size_t size) {
    CHECK(io==lcd && (command==0x2C || command==-1) && !retained && size<=static_cast<unsigned>(busMaximum)); ++colorCalls;
    if(command==0x2C)startMemoryWrite();else {CHECK(memoryWrite);++continuations;}
    if(colorFailure) return ESP_FAIL;
    retained=data; retainedSize=size; return ESP_OK;
}
bool esp_ptr_internal(const void*) { return internal; }
bool esp_ptr_dma_capable(const void*) { return dma; }
int esp_lcd_touch_read_data(Touch*) {
    CHECK(!retained); ++touchCalls;
    if(irqDropsDuringRead)irqLevel=1;
    return touchReadFailure?ESP_FAIL:ESP_OK;
}
bool esp_lcd_touch_get_coordinates(Touch*,std::uint16_t* x,std::uint16_t* y,std::uint16_t* pressure,std::uint8_t* count,std::uint8_t maximum) {
    CHECK(maximum==1);
    if(!nativePoint) { *count=0;return false; }
    *x=123; *y=456; *pressure=nativePressure; *count=1; return true;
}
int esp_lcd_touch_del(Touch* touch) { if(deleteTouchFailure) return ESP_FAIL; CHECK(touchAlive); --touchAlive; delete touch; return ESP_OK; }
int esp_lcd_panel_io_del(PanelIo* io) { CHECK(!retained && ioAlive); --ioAlive; if(io==lcd) lcd=nullptr; delete io; return ESP_OK; }
int esp_lcd_panel_del(Panel* panel) { CHECK(panelAlive); --panelAlive; delete panel; return ESP_OK; }
static void complete() {
    CHECK(retained && lcd && memoryWrite);
    const auto* source=static_cast<const std::uint8_t*>(retained);
    for(std::size_t n=0;n<retainedSize;n+=2) {
        CHECK(cursorX<320 && cursorY<240 && cursorY<=coordinate(rows,2));
        const auto at=(cursorY*320+cursorX)*2;panelPixels[at]=source[n];panelPixels[at+1]=source[n+1];
        if(++cursorX>coordinate(columns,2)){cursorX=coordinate(columns,0);++cursorY;}
    }
    retained=nullptr;retainedSize=0;esp_lcd_panel_io_event_data_t event;
    lcd->config.on_color_trans_done(lcd,&event,lcd->config.user_ctx);
}
static void closed() { CHECK(externalDisplay().close()==DisplayResult::Ok); CHECK(!busAlive && !semaphoreAlive && !ioAlive && !touchAlive && !panelAlive && !timerOwned && !channelOwned && !irqOwned); }
static unsigned scenarios=0;
static void pass(const char* name) { ++scenarios; std::printf("PASS %s\n",name); }
int main() {
    auto& display=externalDisplay(); alignas(4) std::array<std::uint8_t,10240> band{};
    CHECK(display.waitCompletion()==DisplayResult::NotReady && !boundedWaits);
    CHECK(display.initialize()==DisplayResult::Ok);
    CHECK(display.waitCompletion()==DisplayResult::Ok && !boundedWaits);
    CHECK(display.present({0,0,320,16},band.data(),band.size())==DisplayResult::Ok);
    CHECK(display.waitCompletion()==DisplayResult::Busy && boundedWaits==1 && retained==band.data());
    CHECK(display.close()==DisplayResult::Busy && boundedWaits==1);
    RawTouch blockedTouch;
    CHECK(display.readTouch(blockedTouch)==DisplayResult::Busy && boundedWaits==1);
    completeDuringWait=true;
    CHECK(display.waitCompletion()==DisplayResult::Ok && boundedWaits==2 && !retained && !display.pending());
    CHECK(display.pollCompletion()==DisplayResult::Ok && display.waitCompletion()==DisplayResult::Ok && boundedWaits==2);
    CHECK(display.present({0,0,320,16},band.data(),band.size())==DisplayResult::Ok);
    CHECK(display.pollCompletion()==DisplayResult::Busy);
    complete();
    CHECK(display.waitCompletion()==DisplayResult::Ok && boundedWaits==3);
    closed();
    pass("bounded completion consumes callback once, retains on timeout, and leaves idle/touch/close nonblocking");
    CHECK(display.setBrightness(128)==DisplayResult::NotReady);
    CHECK(display.initialize()==DisplayResult::Ok && duty==512);
    for(unsigned value:{0u,26u,128u,255u}) {
        CHECK(display.setBrightness(value)==DisplayResult::Ok && duty==((value*257+64)>>7));
    }
    CHECK(display.present({0,0,320,16},band.data(),band.size())==DisplayResult::Ok);
    CHECK(display.setBrightness(0)==DisplayResult::Ok && !duty && retained==band.data() && display.pending());
    for(int failure:{3,4}) {
        pwmFailure=failure;CHECK(display.setBrightness(128)==DisplayResult::Fault && retained==band.data());
        CHECK(display.pollCompletion()==DisplayResult::Busy);
    }
    pwmFailure=0;complete();CHECK(display.pollCompletion()==DisplayResult::Ok);closed();
    pass("source backlight duty updates and failures preserve pending pixels and their completion");
    for(int failure:{1,2,3,4}) {
        pwmFailure=failure;CHECK(display.initialize()==DisplayResult::Fault);
        pwmFailure=0;closed();
    }
    pass("PWM initialization failure rolls back only its own channel and timer");
    for(int failure:{5,6,7}) {
        CHECK(display.initialize()==DisplayResult::Ok);pwmFailure=failure;
        CHECK(display.close()==DisplayResult::Fault && timerOwned && busAlive);
        pwmFailure=0;closed();
    }
    pass("PWM stop pause or deconfigure failure retains ownership for explicit cleanup retry");
    colorCalls=0;
    CHECK(display.initialize()==DisplayResult::Ok && busMaximum>=10240);
    CHECK(display.present({0,0,320,16},band.data(),band.size())==DisplayResult::Ok);
    CHECK(colorCalls==1 && retained==band.data() && retainedSize==10240);
    CHECK(columns==std::vector<std::uint8_t>({0,0,1,63}) && rows==std::vector<std::uint8_t>({0,0,0,15}));
    RawTouch touch; CHECK(display.readTouch(touch)==DisplayResult::Busy && !touchCalls);
    CHECK(display.close()==DisplayResult::Busy && busAlive && display.pollCompletion()==DisplayResult::Busy);
    complete(); CHECK(display.pollCompletion()==DisplayResult::Ok);
    CHECK(display.readTouch(touch)==DisplayResult::Ok && touch.pressed && touch.x==123 && fences==1); closed();
    pass("actual native whole band submission retains one buffer through final callback and touch fence");
    for(int failure:{0x2A,0x2B,0x2C}) {
        CHECK(display.initialize()==DisplayResult::Ok); failedParam=failure==0x2C?0:failure; colorFailure=failure==0x2C;
        CHECK(display.present({0,0,320,16},band.data(),band.size())==DisplayResult::Fault && !retained);
        const auto waitsBeforeFault=boundedWaits;
        CHECK(display.waitCompletion()==DisplayResult::Fault && boundedWaits==waitsBeforeFault);
        failedParam=0; colorFailure=false; closed();
    }
    pass("checked native address and single color queue failures retain no earlier chunk");
    CHECK(display.initialize()==DisplayResult::Ok); dma=false;
    CHECK(display.present({0,0,320,16},band.data(),band.size())==DisplayResult::Fault && !retained); dma=true; closed();
    CHECK(display.initialize()==DisplayResult::Ok); internal=false;
    CHECK(display.present({0,0,320,16},band.data(),band.size())==DisplayResult::Fault && !retained); internal=true; closed();
    pass("native output refuses non-DMA or non-internal band storage");
    CHECK(display.initialize()==DisplayResult::Ok); deleteTouchFailure=true;
    CHECK(display.close()==DisplayResult::Fault && touchAlive && busAlive);
    deleteTouchFailure=false; closed(); pass("native deletion failure keeps live resource handles for explicit retry");
    CHECK(display.initialize()==DisplayResult::Ok);irqLevel=1;touchCalls=0;fences=0;
    CHECK(display.readTouch(touch)==DisplayResult::Ok && !touch.pressed && touchCalls==1 && fences==1);
    CHECK(display.readTouch(touch)==DisplayResult::Ok && !touch.pressed && touchCalls==1 && fences==1);
    irqLevel=0;nativePressure=301;
    CHECK(display.readTouch(touch)==DisplayResult::Ok && touch.pressed && touch.pressure==300 && touchCalls==2);
    irqDropsDuringRead=true;
    CHECK(display.readTouch(touch)==DisplayResult::Ok && !touch.pressed && touchCalls==3);
    irqDropsDuringRead=false;irqLevel=0;touchReadFailure=true;
    CHECK(display.readTouch(touch)==DisplayResult::Fault && !touch.pressed);touchReadFailure=false;closed();
    pass("PENIRQ bootstrap re-arms ADC then idle skips SPI; contact checks both edges and canonical pressure");
    irqConfigureFailure=true;CHECK(display.initialize()==DisplayResult::Fault);
    irqConfigureFailure=false;closed();
    CHECK(display.initialize()==DisplayResult::Ok);irqResetFailure=true;
    CHECK(display.close()==DisplayResult::Fault && irqOwned && busAlive);
    CHECK(display.initialize()==DisplayResult::Fault);
    irqResetFailure=false;closed();
    pass("checked GPIO input setup and reset failures preserve explicit rollback and retry ownership");
    CHECK(display.initialize()==DisplayResult::Ok);irqLevel=0;nativePoint=false;
    CHECK(display.readTouch(touch)==DisplayResult::Ok && touch.contact && !touch.pressed && !touch.x && !touch.y && !touch.pressure);
    nativePoint=true;nativePressure=301;
    CHECK(display.readTouch(touch)==DisplayResult::Ok && touch.contact && touch.pressed && touch.pressure==300);
    CHECK(display.present({0,0,320,16},band.data(),band.size())==DisplayResult::Ok);
    CHECK(display.readTouch(touch)==DisplayResult::Busy && !touch.contact && !touch.pressed);
    complete();irqDropsDuringRead=true;
    CHECK(display.readTouch(touch)==DisplayResult::Ok && !touch.contact && !touch.pressed);
    irqDropsDuringRead=false;
    CHECK(display.readTouch(touch)==DisplayResult::Ok && !touch.contact && !touch.pressed);
    irqLevel=0;nativePoint=false;touchReadFailure=true;
    CHECK(display.readTouch(touch)==DisplayResult::Fault && !touch.contact && !touch.pressed);
    touchReadFailure=false;nativePoint=true;closed();
    pass("contact survives absent ADC points while release DMA and read failures cannot expose stale contact");
    CHECK(display.initialize()==DisplayResult::Ok);std::fill(panelPixels.begin(),panelPixels.end(),0);
    const auto colStart=columnCommands,rowStart=rowCommands,writeStart=writeCommands,continuationStart=continuations;
    CHECK(display.beginImage({8,10,16,32})==DisplayResult::Ok);
    CHECK(columns==std::vector<std::uint8_t>({0,8,0,23}) && rows==std::vector<std::uint8_t>({0,10,0,41}));
    std::fill_n(band.data(),512,0x31);
    CHECK(display.present({8,10,16,16},band.data(),512)==DisplayResult::Ok);
    CHECK(display.beginImage({0,0,1,1})==DisplayResult::Busy && display.abortImage()==DisplayResult::Busy);
    complete();CHECK(display.pollCompletion()==DisplayResult::Ok);
    irqLevel=1;CHECK(display.readTouch(touch)==DisplayResult::Ok);
    CHECK(display.setBrightness(128)==DisplayResult::Ok);
    std::fill_n(band.data(),512,0x64);
    CHECK(display.present({8,26,16,16},band.data(),512)==DisplayResult::Ok);
    complete();CHECK(display.pollCompletion()==DisplayResult::Ok && display.endImage()==DisplayResult::Ok);
    CHECK(columnCommands==colStart+1 && rowCommands==rowStart+1 && writeCommands==writeStart+1 && continuations==continuationStart+2);
    for(unsigned y=10;y<42;++y)for(unsigned x=8;x<24;++x) {
        const auto at=(y*320+x)*2;CHECK(panelPixels[at]==(y<26?0x31:0x64) && panelPixels[at+1]==panelPixels[at]);
    }
    CHECK(panelPixels[(10*320+7)*2]==0 && panelPixels[(42*320+8)*2]==0);
    CHECK(display.present({2,3,1,1},band.data(),2)==DisplayResult::Ok);complete();CHECK(display.pollCompletion()==DisplayResult::Ok);
    CHECK(columnCommands==colStart+2 && rowCommands==rowStart+2 && writeCommands==writeStart+2);closed();
    pass("one checked image window streams ordered wire pixels through DMA completion touch and PWM, then restores standalone writes");
    for(int failure:{0x2A,0x2B,0x2C}) {
        CHECK(display.initialize()==DisplayResult::Ok);failedParam=failure;const auto before=colorCalls;
        CHECK(display.beginImage({0,0,16,32})==DisplayResult::Fault && !display.pending() && !retained && colorCalls==before);
        failedParam=0;closed();
    }
    CHECK(display.initialize()==DisplayResult::Ok && display.beginImage({0,0,16,32})==DisplayResult::Ok);
    colorFailure=true;CHECK(display.present({0,0,16,16},band.data(),512)==DisplayResult::Fault && !retained);
    colorFailure=false;CHECK(display.abortImage()==DisplayResult::Ok);closed();
    pass("image setup and streaming queue failures preserve checked errors and retain no new pixels");
    CHECK(display.initialize()==DisplayResult::Ok && display.beginImage({0,0,16,32})==DisplayResult::Ok);
    CHECK(display.present({0,0,16,16},band.data(),512)==DisplayResult::Ok);
    CHECK(display.close()==DisplayResult::Busy);complete();CHECK(display.close()==DisplayResult::Ok);
    CHECK(display.initialize()==DisplayResult::Ok && display.present({0,0,1,1},band.data(),2)==DisplayResult::Ok);
    complete();CHECK(display.pollCompletion()==DisplayResult::Ok);closed();
    pass("incomplete image close drains borrowed storage and a new owner receives standalone LCD state");
    std::printf("Native display: %u actual adapter/whole-band replay scenarios passed (simulated SDK I/O).\n",scenarios);
}
