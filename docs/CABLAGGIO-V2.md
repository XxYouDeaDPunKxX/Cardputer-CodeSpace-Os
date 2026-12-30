# Required wiring: V2 with adjustable backlight and touch IRQ

Power off the device and unplug USB before wiring.

The firmware uses the pin assignments below for both displays, touch and backlight control. Check every connection before applying power.

![Complete diagram with reference wire colors](images/cablaggio-v2.png)

[Vector SVG diagram](images/cablaggio-v2.svg).
The accompanying drawing shows the logical connections. Use the device's pinout to identify the physical connector positions.

## All V2 connections

| Cardputer ADV | Wire color | TFT/touch pin |
| --- | --- | --- |
| 5V OUT | Marked red wire | VCC only |
| GND | Black, labeled GND | GND |
| G5 | Orange | CS |
| G3 | Brown | RESET |
| G6 | Green | DC |
| G14 | Split blue wire | SDI/MOSI and T_DIN |
| G40 | Split purple wire | SCK and T_CLK |
| G39 | Split gray wire | SDO/MISO and T_DO |
| G15 | Yellow | T_CS |
| G13 | Red | LED |
| G4 | Black, labeled IRQ | T_IRQ |

The two black wires are separate: **do not connect IRQ to GND**. Three signals are shared: blue G14 MOSI, purple G40 SCK, and gray G39 MISO (TFT SDO/MISO plus touch T_DO).

**Do not leave the LED pin tied to 5 V when it is connected to GPIO13.**
**TFT SDO is connected to G39**; it is not an unused pin. All SD pins on the external module are disconnected.

G4 and G13 denote GPIO numbers, *not* positions in the EXT connector.

## Electrical basis and limitations

A photo of the 2.8-inch SPI 240 × 320 V1.2 module shows Q1, R5, and R6 in its backlight circuit, consistent with the MSP2807 circuit: the LED pin is a logic control input driving a transistor through R6, not a GPIO that directly powers the LEDs. The reference diagram specifies active-high PWM. This is a documentation/photo correspondence, **not an electrical measurement of the particular unit**.

VCC remains at 5 V through the module's regulator; the J1 bypass jumper must remain open. Do not change that jumper to obtain brightness control.

Sources: [MSP2807 schematic](https://www.lcdwiki.com/res/MSP2807/MSP2807-2.8-SPI.pdf), [official Cardputer ADV pinout](https://docs.m5stack.com/en/core/Cardputer-Adv).

Actual power savings and electrical/functional compatibility of the physical module have not yet been fully tested. This is not a change to the ADV charging circuit.

## Firmware and controls

The native external-display adapter in
[external_display_port.cpp](../firmware/components/csos_device/external_display_port.cpp)
owns the shared TFT/touch SPI bus. It uses Espressif's LEDC driver for G13:
12 kHz PWM, timer 2 and channel 5. M5Stack's display driver owns the built-in
screen and its independent brightness control.

Touch uses the managed `esp_lcd_touch_xpt2046` driver. The adapter checks the
PENIRQ level on G4 and requests raw coordinates. It does not install a touch
ISR or perform SPI transactions inside an interrupt handler.

Before Linux, open **Manage > Screens and controls**. During Linux, hold Opt,
then choose **Tools > Screens and controls**. Use **TFT brightness**,
**Cardputer brightness** or **TFT light on/off**. Brightness changes in 10% steps
and is saved with the device preferences in the `csos2_device/settings` NVS
record. Temporary blanking is not saved.

TFT blanking is available during Linux; the small screen remains available to
restore it. Changing TFT brightness also restores its light. Before a desktop
session, the local TFT controls remain visible. Blanking affects the backlight;
it does not stop the CPU, Wi-Fi or desktop stream.

## Physical checks after installation

1. External brightness 100 → 10 → 20%: the TFT changes; the HUD remains independent.
2. Internal brightness: the HUD changes; the TFT remains independent.
3. Stylus: tap, long press, and release near edges and inside menus.
4. During a session: use the HUD to turn the TFT off/on; touch is inactive while dark; disconnect with the TFT dark and confirm the pre-desktop becomes visible.
5. After restart: external brightness remains saved, while temporary blanking resets.

Host-side tests and firmware builds do not replace these physical checks or measure battery life.
