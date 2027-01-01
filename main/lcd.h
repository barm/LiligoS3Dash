#ifndef S3DASH_LCD_H
#define S3DASH_LCD_H

// Board configuration for the LilyGO T-Display-S3 Long + display driver.
//
// The Long is a 180x640 AMOLED (AXS15231B, QSPI) used here rotated into a
// 640x180 landscape bar. All board-specific pins live in this header so the
// rest of the firmware never hard-codes a GPIO.

#include <cstdint>

// Logical (landscape) resolution the views render at.
#define LCD_H_RES 640
#define LCD_V_RES 180
// Native panel resolution (portrait), before swap_xy.
#define LCD_NATIVE_H_RES 180
#define LCD_NATIVE_V_RES 640

#define UI_SAFE_ZONE_MARGIN 2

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
// the oil-pressure alarm (see tick_timer_cb in S3Dash.cpp and
// DashMountedView's inverted-color alarm). -1 = not connected.
#define PIN_BUZZER (-1)

#ifndef S3DASH_HOST_TEST

#include "esp_err.h"
#include "esp_lcd_types.h"

// Display driver: AXS15231B over QSPI via the espressif/esp_lcd_axs15231b
// component, backlight on LEDC PWM. Replaces the LovyanGFX LGFX class.
class Display
{
public:
    // Initialize the QSPI bus, panel and backlight. Returns ESP_OK on success.
    esp_err_t init();
    // 0-255, mapped to LEDC duty on PIN_LCD_BL.
    void setBrightness(uint8_t brightness);
    // Push a full LCD_H_RES x LCD_V_RES RGB565 frame to the panel.
    void drawFrame(const uint16_t *frame, int width, int height);
    esp_lcd_panel_handle_t panel() { return _panel; }

private:
    esp_lcd_panel_handle_t _panel = nullptr;
};

#endif // S3DASH_HOST_TEST

#endif
