#ifndef S3DASH_BOARD_H
#define S3DASH_BOARD_H

// Board configuration for the supported LilyGO boards and the CAN
// breakout board wired to them. Every GPIO assignment and board-level
// constant lives here so the rest of the firmware never hard-codes a
// pin. (Display geometry -- LCD_H_RES/LCD_V_RES -- is in display.h.)
// The board is a Kconfig choice (see Kconfig.projbuild).

#include <cstdint>

#ifndef S3DASH_HOST_TEST
#include "sdkconfig.h"
#endif

#define LCD_SPI_HOST SPI2_HOST

#if CONFIG_S3DASH_BOARD_AMOLED_191

// ---- T-Display-S3 AMOLED 1.91": RM67162 over QSPI ----
#define BOARD_NAME   "T-Display-S3 AMOLED"
#define PIN_LCD_BL   (-1) // no backlight: brightness is a panel command
#define PIN_LCD_POWER 38  // panel supply enable, active high
#define PIN_TOUCH_SDA (-1) // no touchscreen
#define PIN_LCD_SCK  47
#define PIN_LCD_RST  17
#define PIN_LCD_CS   6
#define PIN_LCD_D0   18
#define PIN_LCD_D1   7
#define PIN_LCD_D2   48
#define PIN_LCD_D3   5
static constexpr int kOilSmoothFrames = 12; // 200 ms at about 60 fps
#define LCD_PIXEL_CLOCK_HZ (80 * 1000 * 1000) // what LilyGO's 75 MHz setting rounds to

#else

// ---- T-Display-S3 Long: AXS15231B over QSPI (LilyGO pins_config.h) ----
#define BOARD_NAME   "T-Display-S3 Long"
#define PIN_LCD_BL   1    // LED backlight, LEDC PWM
#define PIN_LCD_POWER (-1)
#define PIN_TOUCH_SDA 15   // shared with the PMU and the 10/15 connector
#define PIN_TOUCH_SCL 10
#define PIN_LCD_SCK  17
#define PIN_LCD_RST  16
#define PIN_LCD_CS   12
#define PIN_LCD_D0   13
#define PIN_LCD_D1   18
#define PIN_LCD_D2   21
#define PIN_LCD_D3   14
static constexpr int kOilSmoothFrames = 8; // 200 ms at about 42 fps
#define LCD_PIXEL_CLOCK_HZ (32 * 1000 * 1000) // LilyGO saw corruption at 40 MHz

#endif

// ---- Brightness, 0-255 ----
#ifdef CONFIG_S3DASH_DAY_BRIGHTNESS_PCT // host builds have no screen to dim
static constexpr uint8_t kDayBrightness = 255 * CONFIG_S3DASH_DAY_BRIGHTNESS_PCT / 100;
static constexpr uint8_t kNightBrightness = 255 * CONFIG_S3DASH_NIGHT_BRIGHTNESS_PCT / 100;
static_assert(kNightBrightness <= kDayBrightness, "night must not be brighter than day");
#endif

// ---- Buttons ----
// BOOT button on both boards. With a touchscreen, a press switches the
// oil-pressure sensor, as GPIO0 did on the original T-Display-S3 build,
// and a tap on the screen switches day/night brightness. Without one, a
// tap of the button switches the brightness and a hold the sensor.
#define PIN_BUTTON 0

// ---- CAN breakout board (wired mode) ----
// The breakout's CAN transceiver TX/RX pads land on the Long's TX/RX
// JST-SH connector: GPIO43 = TXD0, GPIO44 = RXD0. The ESP32-S3 TWAI
// controller routes to any GPIO via the GPIO matrix, so the wired CAN
// data source uses these pins. Consequence: UART0 is unavailable, the
// console runs on USB Serial/JTAG (see sdkconfig.defaults).
// The AMOLED build uses the same two GPIOs (its UART0 pins). It has only
// been tried as the bench CAN sender, not as a wired dash.
#define PIN_TWAI_TX 43
#define PIN_TWAI_RX 44

// ---- Buzzer (breakout board) ----
// TODO(buzzer): the breakout carries a magnetic buzzer that needs one
// drive GPIO. No pin has been assigned or rung out yet, and nothing in
// this firmware drives it. Once Brian confirms which header IO the
// buzzer line lands on, set PIN_BUZZER to it and hook the drive into
// the oil-pressure alarm (see tick_timer_cb in input.cpp and
// DashView's inverted-color alarm). -1 = not connected.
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
