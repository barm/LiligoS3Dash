// Display driver for the LilyGO T-Display-S3 Long (AXS15231B, QSPI).
//
// Uses Espressif's esp_lcd_axs15231b component with its built-in default
// init sequence. See PORT.md: if the picture is wrong on the real panel
// (gamma/colors), the LilyGO vendor init sequence can be dropped in via
// axs15231b_vendor_config_t.init_cmds without touching this file's logic.

#include "display.h"

#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_lcd_axs15231b.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"

static const char *TAG = "DISPLAY";

// Backlight LEDC configuration lives in board.h (the original
// T-Display-S3 build drove GPIO38; the Long's backlight is GPIO1).

esp_err_t Display::init()
{
    // TODO(pmu): the T-Display-S3 Long's SY6970 PMU may need its display
    // rail / OTG settings configured before the panel lights (LilyGO's
    // examples do this with XPowersLib over I2C SDA=GPIO15/SCL=GPIO10,
    // shared with the touch controller). Do NOT enable OTG boost: in the
    // car the breakout feeds 5V into that same net. If the panel stays
    // dark, this is the first thing to check. No register sequence is
    // written here on purpose -- it has not been verified on hardware.

    ESP_LOGI(TAG, "Initialize QSPI bus");
    // Same fields as the component's AXS15231B_PANEL_BUS_QSPI_CONFIG, which
    // lists them out of declaration order: fine in C, an error in C++.
    spi_bus_config_t buscfg = {};
    buscfg.sclk_io_num = PIN_LCD_SCK;
    buscfg.data0_io_num = PIN_LCD_D0;
    buscfg.data1_io_num = PIN_LCD_D1;
    buscfg.data2_io_num = PIN_LCD_D2;
    buscfg.data3_io_num = PIN_LCD_D3;
    buscfg.max_transfer_sz = LCD_H_RES * 80 * sizeof(uint16_t);
    ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO), TAG, "SPI bus init failed");

    ESP_LOGI(TAG, "Install panel IO");
    esp_lcd_panel_io_handle_t io_handle = NULL;
    const esp_lcd_panel_io_spi_config_t io_config =
        AXS15231B_PANEL_IO_QSPI_CONFIG(PIN_LCD_CS, nullptr, nullptr);
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_SPI_HOST, &io_config, &io_handle),
                        TAG, "panel IO init failed");

    ESP_LOGI(TAG, "Install AXS15231B panel driver");
    const axs15231b_vendor_config_t vendor_config = {
        .init_cmds = nullptr, // component default init sequence
        .init_cmds_size = 0,
        .init_in_command_mode = false,
        .flags = {
            .use_qspi_interface = 1,
            .use_mipi_interface = 0,
        },
    };
    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = PIN_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .flags = { .reset_active_high = 0 },
        .vendor_config = (void *)&vendor_config,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_axs15231b(io_handle, &panel_config, &_panel),
                        TAG, "panel driver init failed");

    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(_panel), TAG, "panel reset failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(_panel), TAG, "panel init failed");

    // Rotate the portrait panel into the 640x180 landscape bar.
    // If the image comes up rotated 180 or mirrored on real hardware,
    // flip these two flags -- they are the only orientation knobs.
    ESP_RETURN_ON_ERROR(esp_lcd_panel_swap_xy(_panel, true), TAG, "swap_xy failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_mirror(_panel, true, false), TAG, "mirror failed");

    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(_panel, true), TAG, "panel on failed");

    // Backlight PWM on GPIO1.
    const ledc_timer_config_t ledc_timer = {
        .speed_mode = LEDC_MODE,
        .duty_resolution = LEDC_DUTY_RES,
        .timer_num = LEDC_TIMER,
        .freq_hz = LEDC_FREQUENCY,
        .clk_cfg = LEDC_AUTO_CLK,
        .deconfigure = false,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&ledc_timer), TAG, "LEDC timer config failed");
    const ledc_channel_config_t ledc_channel = {
        .gpio_num = PIN_LCD_BL,
        .speed_mode = LEDC_MODE,
        .channel = LEDC_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER,
        .duty = 0,
        .hpoint = 0,
        .flags = { .output_invert = 0 },
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&ledc_channel), TAG, "LEDC channel config failed");
    setBrightness(kDefaultBrightness);

    ESP_LOGI(TAG, "Display ready: %dx%d landscape (native %dx%d)",
             LCD_H_RES, LCD_V_RES, LCD_NATIVE_H_RES, LCD_NATIVE_V_RES);
    return ESP_OK;
}

void Display::setBrightness(uint8_t brightness)
{
    const uint32_t max_duty = (1 << 13) - 1; // LEDC_TIMER_13_BIT
    uint32_t duty = (uint32_t)brightness * max_duty / 255;
    esp_err_t err = ledc_set_duty(LEDC_MODE, LEDC_CHANNEL, duty);
    if (err == ESP_OK)
        err = ledc_update_duty(LEDC_MODE, LEDC_CHANNEL);
    if (err != ESP_OK)
        ESP_LOGW(TAG, "set backlight duty failed: %s", esp_err_to_name(err));
}

void Display::drawFrame(const uint16_t *frame, int width, int height)
{
    if (_panel && frame)
        esp_lcd_panel_draw_bitmap(_panel, 0, 0, width, height, frame);
}
