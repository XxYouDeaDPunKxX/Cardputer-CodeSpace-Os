#pragma once

#include "csos/keypad.hpp"
#include <cstddef>
#include <array>

namespace csos {

enum class BoardFault : std::uint8_t { None, WrongBoard, Hud, I2c, Keyboard, Gpio };

// Board/UI calls below belong to the application task. Device adapters keep
// library access private; the separate audio owner shares the native M5 I2C bus.
// initializeBoard() is boot-only, before external devices start. Whole-device
// recovery must coordinate the owners rather than repeat boot during a transfer.
bool initializeBoard();
KeypadSample pollBoard();
BoardFault boardFault();
KeypadFault keyboardFault();
void showBoardStatus(const char* title, const char* detail);
// HUD menu content only; y113..134 remains owned by status. Numeric RGB565.
// Synchronously consume pixels before return. true means valid submission,
// not measured physical panel health (the pinned M5GFX writes return void).
bool presentBoardHudStrip(unsigned top,unsigned rows,const std::uint16_t* pixels,std::size_t count);
bool presentBoardHudStatusStrip(unsigned top,unsigned rows,const std::uint16_t* pixels,std::size_t count);
// Application-task read through pinned M5 Power; negative remains unavailable.
int boardBatteryLevel();
// App-task copied current library pin configuration; no register or GPIO I/O.
// Both negative when board initialization has not completed or has failed.
std::array<int,2> boardKeyboardPins();
// Raw M5GFX brightness byte; source preference conversion belongs to the app.
bool setBoardBrightness(std::uint8_t value);

} // namespace csos
