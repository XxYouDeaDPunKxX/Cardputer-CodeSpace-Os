#include "csos/audio_device.hpp"
#include "fake_idf.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#define CHECK(x) do { if(!(x)) {std::fprintf(stderr,"FAIL %d: %s; native: %s\n",__LINE__,#x,fakeLastLog);std::exit(1);} } while(false)
char fakeLastLog[256]{};
using namespace csos;
struct Channel { bool tx=false,ready=false,on=false; };
Channel *tx=nullptr,*rx=nullptr;
std::string failure;
unsigned allocated=0,deletedTx=0,resets=0;
std::map<unsigned,unsigned> registers;
i2s_callback overflow=nullptr;void* callbackContext=nullptr;
bool fails(const std::string& stage) {return failure==stage;}
const char* esp_err_to_name(int) {return "simulated-error";}
int gpio_reset_pin(int pin) {
    CHECK(pin==41 || pin==43 || pin==42 || pin==46);CHECK(!tx && !rx);++resets;
    return fails("gpio-"+std::to_string(pin))?ESP_FAIL:ESP_OK;
}
namespace m5 { I2c In_I2C;
bool I2c::writeRegister8(std::uint8_t address,std::uint8_t reg,std::uint8_t value,std::uint32_t hz) {
    CHECK(address==0x18 && hz==100000);
    if(fails("codec-"+std::to_string(reg)))return false;
    registers[reg]=value;return true;
}}
int i2s_new_channel(const i2s_chan_config_t* c,Channel** outTx,Channel** outRx) {
    CHECK(!tx && !rx && c->id==I2S_NUM_1 && c->role==I2S_ROLE_MASTER && c->dma_desc_num==4 && c->dma_frame_num==128 && c->auto_clear_after_cb);
    if(fails("new"))return ESP_FAIL;
    tx=new Channel{true};*outTx=tx;++allocated;
    if(fails("new-rx"))return ESP_FAIL; // Real SDK may retain TX on failed RX allocation.
    rx=new Channel;*outRx=rx;++allocated;return ESP_OK;
}
int i2s_channel_init_std_mode(Channel* ch,const i2s_std_config_t* c) {
    CHECK(ch && !ch->ready && c->clk_cfg.sample_rate_hz==12000 && c->slot_cfg.data_bit_width==16 && c->slot_cfg.slot_mode==2 &&
        c->gpio_cfg.mclk==-1 && c->gpio_cfg.bclk==41 && c->gpio_cfg.ws==43 && c->gpio_cfg.dout==42 && c->gpio_cfg.din==46);
    if(fails(ch->tx?"init-tx":"init-rx"))return ESP_FAIL;
    ch->ready=true;return ESP_OK;
}
int i2s_channel_register_event_callback(Channel* ch,const i2s_event_callbacks_t* c,void* context) {
    CHECK(ch==rx && ch->ready && c->on_recv_q_ovf && context);
    if(fails("callbacks"))return ESP_FAIL;
    overflow=c->on_recv_q_ovf;callbackContext=context;return ESP_OK;
}
int i2s_channel_preload_data(Channel* ch,const void* bytes,std::size_t n,std::size_t* actual) {
    CHECK(ch==tx && ch->ready && !ch->on && n==512);
    for(unsigned i=0;i<n;++i)CHECK(!static_cast<const std::uint8_t*>(bytes)[i]);
    *actual=fails("short-preload")?n-2:n;return fails("preload")?ESP_FAIL:ESP_OK;
}
int i2s_channel_enable(Channel* ch) {
    CHECK(ch && ch->ready && !ch->on);
    if(!ch->tx) {
        // ES8311 SDP word length must agree with the actual16-bit I2S bus.
        CHECK(((registers[9]>>2)&7)==3 && ((registers[10]>>2)&7)==3);
        // Differential analog mic,30dB PGA; leave DMIC and serial mute off.
        CHECK((registers[20]&0x5f)==0x1a && !(registers[10]&0x40));
    }
    if(fails(ch->tx?"enable-tx":"enable-rx"))return ESP_FAIL;
    ch->on=true;return ESP_OK;
}
int i2s_channel_disable(Channel* ch) {
    CHECK(ch && ch->on);
    if(fails(ch->tx?"disable-tx":"disable-rx"))return ESP_FAIL;
    ch->on=false;return ESP_OK;
}
int i2s_del_channel(Channel* ch) {
    CHECK(ch && !ch->on);
    if(fails(ch->tx?"delete-tx":"delete-rx"))return ESP_FAIL;
    --allocated;if(ch==tx){++deletedTx;tx=nullptr;}else{rx=nullptr;overflow=nullptr;callbackContext=nullptr;}
    delete ch;return ESP_OK;
}
int i2s_channel_write(Channel* ch,const void*,std::size_t n,std::size_t* actual,std::uint32_t ms) {
    CHECK(ch==tx && ch->on && n==512 && ms==30);*actual=fails("short-write")?n-2:n;return fails("write")?ESP_FAIL:ESP_OK;
}
int i2s_channel_read(Channel* ch,void* bytes,std::size_t n,std::size_t* actual,std::uint32_t ms) {
    CHECK(ch==rx && ch->on && n==512 && ms==30);std::memset(bytes,0x12,n);*actual=fails("short-read")?n-2:n;return fails("read")?ESP_FAIL:ESP_OK;
}
void closed() {CHECK(audioDevice().close() && !allocated && !tx && !rx);}
int main() {
    auto& device=audioDevice();AudioBlock block{};
    closed();CHECK(!device.write(block) && !device.read(block) && !device.capture(true));
    CHECK(device.initialize() && allocated==2 && tx->on && !rx->on);
    CHECK(device.initialize() && allocated==2); // Same owner, no duplicate allocation.
    CHECK(registers[11]==0 && registers[12]==0x20 && registers[16]==0x13 && registers[17]==0x7c &&
        registers[0]==0x80 && registers[1]==0xb5 && registers[2]==0x18 && registers[13]==1 && registers[18]==0 && registers[19]==0x10 && registers[50]==0xbf && registers[55]==8);
    CHECK(device.write(block) && device.capture(true) && rx->on && registers[1]==0xbf && registers[14]==2 && registers[23]==0xbf && registers[28]==0x6a);
    CHECK(device.read(block) && block[0]==0x1212);
    i2s_event_data_t event;CHECK(!overflow(rx,&event,callbackContext) && device.overflows()==1);
    CHECK(device.capture(true) && device.overflows()==1);
    CHECK(device.capture(false) && !rx->on && tx->on && registers[1]==0xb5 && device.write(block));
    CHECK(!device.read(block));for(auto sample:block)CHECK(!sample);
    CHECK(device.capture(true) && device.overflows()==0 && rx->on && device.capture(false));
    closed();CHECK(registers[50]==0 && registers[14]==0xff && registers[18]==2 && registers[13]==0xfa);
    std::puts("PASS16-bit duplex/analog mic PGA/pins/bytes/overflow and independent local RX stop");
    for(const char* stage:{"gpio-41","gpio-43","gpio-42","gpio-46","new","new-rx","init-tx","init-rx","callbacks","preload","short-preload","enable-tx","codec-9","codec-10","codec-1","codec-50","codec-55"}) {
        auto before=deletedTx;failure=stage;CHECK(!device.initialize());failure.clear();closed();
        if(std::string(stage)=="new-rx")CHECK(deletedTx==before+1);
    }
    std::puts("PASS all initialization failures including retained partial TX allocation and short preload");
    for(const char* stage:{"enable-rx","codec-14","codec-20","codec-23"}) {
        CHECK(device.initialize());failure=stage;CHECK(!device.capture(true));failure.clear();closed();
    }
    for(const char* stage:{"disable-rx","codec-1"}) {
        CHECK(device.initialize() && device.capture(true));failure=stage;CHECK(!device.capture(false) && tx->on);
        CHECK(rx->on==(std::string(stage)=="disable-rx"));failure.clear();closed();
    }
    for(const char* stage:{"write","short-write","read","short-read"}) {
        CHECK(device.initialize() && device.capture(true));failure=stage;
        if(std::string(stage).find("write")!=std::string::npos)CHECK(!device.write(block));
        else {CHECK(!device.read(block));for(auto sample:block)CHECK(!sample);}
        failure.clear();closed();
    }
    std::puts("PASS partial capture startup and complete block I/O failures never produce a successful block");
    for(const char* stage:{"disable-rx","disable-tx","delete-rx","delete-tx","codec-50","gpio-41"}) {
        CHECK(device.initialize() && device.capture(true));failure=stage;CHECK(!device.close());
        auto count=allocated;CHECK(!device.initialize() && allocated==count);
        failure.clear();closed();
    }
    std::puts("PASS failed shutdown retains remaining owners and blocks replacement until explicit cleanup retry");
}
