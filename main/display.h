#ifndef S3DASH_DISPLAY_H
#define S3DASH_DISPLAY_H

// Display geometry and the Display driver class. Board pins and
// board-level constants live in board.h, not here.

#include <cstdint>

#include "board.h"

// Logical (landscape) resolution the views render at, and the sizes
// of the dash view that depend on it: the first two column widths (the
// third takes the rest), the gaps the dividers sit in, and label height.
#if CONFIG_S3DASH_BOARD_AMOLED_191
#define LCD_H_RES 536
#define LCD_V_RES 240
static constexpr int kDashHeroWidth = 226;
static constexpr int kDashMiddleWidth = 132;
static constexpr int kDashColumnGap = 14;
static constexpr int kDashRowGap = 14;
static constexpr int kDashLabelSize = 30;
#else
#define LCD_H_RES 640
#define LCD_V_RES 180
static constexpr int kDashHeroWidth = 240;
static constexpr int kDashMiddleWidth = 172;
static constexpr int kDashColumnGap = 16;
static constexpr int kDashRowGap = 10;
static constexpr int kDashLabelSize = 24;
#endif

#define UI_SAFE_ZONE_MARGIN 2

#ifndef S3DASH_HOST_TEST

#include "driver/spi_master.h"
#include "esp_err.h"

// QSPI panel driver for both boards (see display.cpp).
class Display
{
public:
    // Initialize the QSPI bus, panel and brightness. Returns ESP_OK on success.
    esp_err_t init();
    // 0-255: backlight PWM on the Long, panel command on the AMOLED.
    void setBrightness(uint8_t brightness);
    // Push a full LCD_H_RES x LCD_V_RES RGB565 frame to the panel.
    void drawFrame(const uint16_t *frame);

private:
    esp_err_t command(uint8_t cmd, const uint8_t *data, size_t len);
    esp_err_t setWindow(int x0, int y0, int x1, int y1);

    spi_device_handle_t _spi = nullptr;
    uint16_t *_strips[2] = {};
};

#endif // S3DASH_HOST_TEST

#endif
