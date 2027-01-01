#ifndef S3DASH_DISPLAY_H
#define S3DASH_DISPLAY_H

// Display geometry and the Display driver class for the LilyGO
// T-Display-S3 Long.
//
// The Long is a 180x640 AMOLED (AXS15231B, QSPI) used here rotated into a
// 640x180 landscape bar. Board pins and board-level constants live in
// board.h, not here.

#include <cstdint>

#include "board.h"

// Logical (landscape) resolution the views render at.
#define LCD_H_RES 640
#define LCD_V_RES 180
// Native panel resolution (portrait), before swap_xy.
#define LCD_NATIVE_H_RES 180
#define LCD_NATIVE_V_RES 640

#define UI_SAFE_ZONE_MARGIN 2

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
