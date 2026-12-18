#include "csos/board.hpp"

#include <M5Unified.hpp>
#include <algorithm>
#include "driver/gpio.h"
#include "esp_timer.h"

namespace csos {
namespace {

class BoardKeypadBus final : public KeypadBus {
public:
    bool read(std::uint8_t reg, std::uint8_t& value) override {
        return m5::In_I2C.readRegister(0x34, reg, &value, 1, 400000);
    }
    bool write(std::uint8_t reg, std::uint8_t value) override {
        return m5::In_I2C.writeRegister8(0x34, reg, value, 400000);
    }
};

BoardKeypadBus bus;
Keypad keypad(bus);
BoardFault fault = BoardFault::None;
bool initialized = false, hudReady = false;
std::uint32_t keyboardCheckedAt=0;

bool fail(BoardFault reason) {
    fault = reason;
    initialized = false;
    return false;
}

bool deselectExternalDevices() {
    // SD shares TFT/touch signals. No SPI2 product owner is started here.
    for (auto cs : {GPIO_NUM_12, GPIO_NUM_5, GPIO_NUM_15}) {
        if (gpio_set_level(cs, 1) != ESP_OK ||
            gpio_set_direction(cs, GPIO_MODE_OUTPUT) != ESP_OK) return false;
    }
    return true;
}
}

bool initializeBoard() {
    if (initialized) return true;
    hudReady = false;
    fault = BoardFault::None;
    if (!deselectExternalDevices()) return fail(BoardFault::Gpio);
    auto config = M5.config();
    config.internal_spk = false;
    config.internal_mic = false;
    config.internal_imu = false;
    config.internal_rtc = false;
    config.external_imu = false;
    config.external_rtc = false;
    config.external_speaker_value = 0;
    config.external_display_value = 0;
    config.fallback_board = m5::board_t::board_unknown;
    M5.begin(config);
    // M5GFX probes hardware before settling the HUD on SPI3; restore external
    // chip selects before handing any future SPI2 owner a clean bus.
    if (!deselectExternalDevices()) return fail(BoardFault::Gpio);
    if (M5.getBoard() != m5::board_t::board_M5CardputerADV)
        return fail(BoardFault::WrongBoard);
    if (M5.getDisplayCount() == 0 || M5.Display.width() != 240 || M5.Display.height() != 135)
        return fail(BoardFault::Hud);
    hudReady = true;
    if (!m5::In_I2C.isEnabled() || m5::In_I2C.getSDA() != 8 || m5::In_I2C.getSCL() != 9)
        return fail(BoardFault::I2c);
    gpio_config_t irq{};irq.pin_bit_mask=1ull<<11;irq.mode=GPIO_MODE_INPUT;
    irq.pull_up_en=GPIO_PULLUP_ENABLE;irq.intr_type=GPIO_INTR_DISABLE;
    if(gpio_config(&irq)!=ESP_OK)return fail(BoardFault::Gpio);
    if (!keypad.initialize()) return fail(BoardFault::Keyboard);
    initialized = true;
    return true;
}

KeypadSample pollBoard() {
    if (!initialized) return {KeypadKind::NotReady};
    M5.update();
    const auto now=static_cast<std::uint32_t>(esp_timer_get_time()/1000);
    // Level hint avoids ISR/bus work. A sparse health read also catches a lost
    // edge, bus failure or overflow while preserving the ten-event drain bound.
    const bool check=gpio_get_level(GPIO_NUM_11)==0 || now-keyboardCheckedAt>=100;
    if(check)keyboardCheckedAt=now;
    const auto sample = keypad.poll(check);
    if (sample.kind == KeypadKind::Reset) fail(BoardFault::Keyboard);
    return sample;
}

BoardFault boardFault() { return fault; }
KeypadFault keyboardFault() { return keypad.fault(); }

void showBoardStatus(const char* title, const char* detail) {
    if (!hudReady) return;
    M5.Display.fillScreen(0);
    M5.Display.setTextColor(0xFFFF, 0);
    M5.Display.setFont(&fonts::Font4);
    M5.Display.setTextSize(.65f);
    M5.Display.setTextWrap(true,false);
    M5.Display.setCursor(4, 4);
    M5.Display.println(title);
    M5.Display.println();
    M5.Display.println(detail);
}
static bool hudStrip(unsigned top,unsigned rows,const std::uint16_t* pixels,std::size_t count) {
    if(!initialized || !hudReady || !pixels || rows==0 || rows>6 || count!=240*rows)return false;
    // Explicit swap=true selects native numeric RGB565 in the pinned M5GFX
    // create_pc_fast overload. Do not change global byte-swap state.
    M5.Display.startWrite();
    M5.Display.setAddrWindow(0,top,240,rows);
    M5.Display.writePixels(pixels,static_cast<std::int32_t>(count),true);
    M5.Display.waitDMA();
    M5.Display.endWrite();
    return true;
}
bool presentBoardHudStrip(unsigned top,unsigned rows,const std::uint16_t* pixels,std::size_t count) {
    return top<113 && rows<=113-top && hudStrip(top,rows,pixels,count);
}
bool presentBoardHudStatusStrip(unsigned top,unsigned rows,const std::uint16_t* pixels,std::size_t count) {
    return top>=113 && top<135 && rows<=135-top && hudStrip(top,rows,pixels,count);
}
int boardBatteryLevel() {
    if(!initialized)return -1;
    const auto value=M5.Power.getBatteryLevel();return value<0?-1:std::min<int>(100,value);
}
bool setBoardBrightness(std::uint8_t value) {
    if(!initialized || !hudReady)return false;
    M5.Display.setBrightness(value);
    return true; // Library command accepted; physical luminance is unqualified.
}
std::array<int,2> boardKeyboardPins(){
    if(!initialized)return {-1,-1};
    return {m5::In_I2C.getSDA(),m5::In_I2C.getSCL()};
}

} // namespace csos
