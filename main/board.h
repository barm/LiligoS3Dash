#ifndef S3DASH_BOARD_H
#define S3DASH_BOARD_H

// Board configuration for the LilyGO T-Display-S3 Long and the CAN
// breakout board wired to it. Every GPIO assignment and board-level
// constant lives here so the rest of the firmware never hard-codes a
// pin. (Display geometry -- LCD_H_RES/LCD_V_RES -- stays in lcd.h.)

#include <cstdint>

// ---- AXS15231B QSPI wiring (LilyGO T-Display-S3 Long, pins_config.h) ----
#define PIN_LCD_BL   1    // backlight / panel enable, LEDC PWM
#define PIN_LCD_SCK  17
#define PIN_LCD_RST  16
#define PIN_LCD_CS   12
#define PIN_LCD_D0   13
#define PIN_LCD_D1   18
#define PIN_LCD_D2   21
#define PIN_LCD_D3   14
#define LCD_SPI_HOST SPI2_HOST
#define LCD_PIXEL_CLOCK_HZ (40 * 1000 * 1000)

// ---- Backlight LEDC (display.cpp) ----
#define LEDC_TIMER      LEDC_TIMER_0
#define LEDC_MODE       LEDC_LOW_SPEED_MODE
#define LEDC_CHANNEL    LEDC_CHANNEL_0
#define LEDC_DUTY_RES   LEDC_TIMER_13_BIT
#define LEDC_FREQUENCY  5000

// Panel brightness at boot, 0-255.
static constexpr uint8_t kDefaultBrightness = 255;

// ---- Buttons ----
// BOOT button on the Long. Toggles the oil-pressure sensor selection,
// exactly as GPIO0 did on the original T-Display-S3 build.
#define PIN_BUTTON_OILP 0
// Display-mode toggle button. On the T-Display-S3 this was wired to
// GPIO14, which is QSPI D3 on the Long and must NOT be used. Wire the
// external mode button to this expansion-header IO instead.
#define PIN_BUTTON_MODE 48

// ---- CAN breakout board (wired mode) ----
// The breakout's CAN transceiver TX/RX pads land on the Long's TX/RX
// JST-SH connector: GPIO43 = TXD0, GPIO44 = RXD0. The ESP32-S3 TWAI
// controller routes to any GPIO via the GPIO matrix, so the wired CAN
// data source uses these pins. Consequence: UART0 is unavailable, the
// console runs on USB CDC (see sdkconfig.defaults).
#define PIN_TWAI_TX 43
#define PIN_TWAI_RX 44

// ---- Buzzer (breakout board) ----
// TODO(buzzer): the breakout carries a magnetic buzzer that needs one
// drive GPIO. No pin has been assigned or rung out yet, and nothing in
// this firmware drives it. Once Brian confirms which header IO the
// buzzer line lands on, set PIN_BUZZER to it and hook the drive into
// the oil-pressure alarm (see tick_timer_cb in input.cpp and
// DashMountedView's inverted-color alarm). -1 = not connected.
#define PIN_BUZZER (-1)

#ifndef S3DASH_HOST_TEST

#include "driver/twai.h"

// TWAI timing config for a bitrate in kbit/s. Rates outside the five
// standard ones fall back to 500 kbit/s (the Kconfig choice for the
// wired source only offers these anyway).
inline const twai_timing_config_t *twai_timing_for_kbps(int kbps)
{
    static const twai_timing_config_t kTiming125  = TWAI_TIMING_CONFIG_125KBITS();
    static const twai_timing_config_t kTiming250  = TWAI_TIMING_CONFIG_250KBITS();
    static const twai_timing_config_t kTiming500  = TWAI_TIMING_CONFIG_500KBITS();
    static const twai_timing_config_t kTiming800  = TWAI_TIMING_CONFIG_800KBITS();
    static const twai_timing_config_t kTiming1000 = TWAI_TIMING_CONFIG_1MBITS();
    switch (kbps) {
    case 125:  return &kTiming125;
    case 250:  return &kTiming250;
    case 800:  return &kTiming800;
    case 1000: return &kTiming1000;
    default:   return &kTiming500;
    }
}

#endif // S3DASH_HOST_TEST

#endif
