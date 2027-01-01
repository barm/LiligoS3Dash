// Display driver for both boards: AXS15231B (T-Display-S3 Long) and
// RM67162 (T-Display-S3 AMOLED). Both speak the same QSPI framing:
//   command: opcode 0x02, register in the address phase, 1-bit data
//   pixels:  opcode 0x32, RAMWR/RAMWRC in the address phase, 4-bit data
// so this talks to them directly through the SPI master driver. What
// differs is pins and geometry (board.h, display.h) and the tables below.

#include "display.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/spi_struct.h"

#if PIN_LCD_BL >= 0
#include "driver/ledc.h"
#endif

static const char *TAG = "DISPLAY";

namespace {

constexpr uint8_t kCmdColumnAddr = 0x2A;
constexpr uint8_t kCmdRowAddr = 0x2B;
constexpr uint8_t kCmdMemWrite = 0x2C;
constexpr uint8_t kCmdMemWriteContinue = 0x3C;
#if PIN_LCD_BL >= 0
constexpr ledc_timer_bit_t kBacklightResolution = LEDC_TIMER_13_BIT;
constexpr uint32_t kBacklightHz = 5000;
#else
constexpr uint8_t kCmdBrightness = 0x51;
#endif

struct InitCmd {
    uint8_t cmd;
    uint8_t param;
    uint8_t paramLen; // 0 or 1
    uint16_t delayMs;
};

#if CONFIG_S3DASH_BOARD_AMOLED_191

// LilyGo-AMOLED-Series, rm67162_cmd. MADCTL 0x60 makes the panel itself
// present a landscape 536x240 image.
constexpr InitCmd kInitCmds[] = {
    {0xFE, 0x00, 1, 0},   // page 0
    {0x11, 0x00, 0, 120}, // sleep out
    {0xFE, 0x05, 1, 0},   // page 5
    {0x05, 0x05, 1, 0},   // ELVSS -3.95 V
    {0xFE, 0x01, 1, 0},   // page 1
    {0x73, 0x25, 1, 0},   // OVSS -4.0 V
    {0xFE, 0x00, 1, 0},   // page 0
    {0x36, 0x60, 1, 0},   // MADCTL: landscape
    {0x3A, 0x55, 1, 0},   // RGB565
    {0x51, 0x00, 1, 0},   // brightness 0 until setBrightness()
    {0x29, 0x00, 0, 120}, // display on
};
constexpr bool kDataLineIdlesHigh = false;
constexpr int kInitPasses = 2; // LilyGO repeats it "to prevent initialization failure"
constexpr bool kRotateInSoftware = false;
constexpr bool kWindowPerStrip = true;
constexpr int kStripRows = 30;

#else

// LilyGO's init for the Long (AXS15231B.cpp, axs15231b_qspi_init), with
// longer waits. Found on hardware: with its 20 ms waits (kept to the
// millisecond by our 1 kHz tick) the screen stays black, and nothing
// reports an error.
constexpr InitCmd kInitCmds[] = {
    {0x28, 0x00, 0, 150}, // display off
    {0x10, 0x00, 0, 150}, // sleep in
    {0x11, 0x00, 0, 350}, // sleep out
    {0x29, 0x00, 0, 150}, // display on
};
// The Long also stays black if its data line rests low between transfers.
constexpr bool kDataLineIdlesHigh = true;
constexpr int kInitPasses = 1;
constexpr bool kRotateInSoftware = true; // the panel is scanned portrait
// One window per frame, then RAMWRC strips from top to bottom.
constexpr bool kWindowPerStrip = false;
constexpr int kStripRows = 40;

#endif

// Flip this if the landscape picture comes up upside down.
constexpr bool kRotate180 = false;

// The image as the panel receives it.
constexpr int kPanelW = kRotateInSoftware ? LCD_V_RES : LCD_H_RES;
constexpr int kPanelH = kRotateInSoftware ? LCD_H_RES : LCD_V_RES;
constexpr size_t kStripPixels = kPanelW * kStripRows;
constexpr size_t kStripBytes = kStripPixels * sizeof(uint16_t);
static_assert(kPanelH % kStripRows == 0);
static_assert(kStripBytes <= 32768); // most the SPI hardware sends in one transaction

void sleepMs(int ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}

// Chip select is driven by hand, framing each transaction.
esp_err_t transmit(spi_device_handle_t spi, spi_transaction_t *t)
{
    gpio_set_level((gpio_num_t)PIN_LCD_CS, 0);
    const esp_err_t err = spi_device_polling_transmit(spi, t);
    gpio_set_level((gpio_num_t)PIN_LCD_CS, 1);
    return err;
}

} // namespace

esp_err_t Display::command(uint8_t cmd, const uint8_t *data, size_t len)
{
    spi_transaction_t t = {};
    t.cmd = 0x02;
    t.addr = (uint32_t)cmd << 8;
    t.length = len * 8;
    t.flags = SPI_TRANS_MULTILINE_CMD | SPI_TRANS_MULTILINE_ADDR;
    if (len > 0 && len <= sizeof(t.tx_data)) {
        t.flags |= SPI_TRANS_USE_TXDATA;
        for (size_t i = 0; i < len; i++)
            t.tx_data[i] = data[i];
    }
    return transmit(_spi, &t);
}

esp_err_t Display::setWindow(int x0, int y0, int x1, int y1)
{
    const uint8_t cols[4] = { (uint8_t)(x0 >> 8), (uint8_t)x0, (uint8_t)(x1 >> 8), (uint8_t)x1 };
    const uint8_t rows[4] = { (uint8_t)(y0 >> 8), (uint8_t)y0, (uint8_t)(y1 >> 8), (uint8_t)y1 };
    ESP_RETURN_ON_ERROR(command(kCmdColumnAddr, cols, 4), TAG, "column address failed");
    return command(kCmdRowAddr, rows, 4);
}

esp_err_t Display::init()
{
    // The Long's SY6970 PMU is left alone: the panel lights without it.
    // Do NOT enable its OTG boost: in the car the breakout feeds 5V into
    // that same net.

    gpio_config_t outputs = {};
    outputs.mode = GPIO_MODE_OUTPUT;
    outputs.pin_bit_mask = (1ULL << PIN_LCD_CS) | (1ULL << PIN_LCD_RST);
#if PIN_LCD_POWER >= 0
    outputs.pin_bit_mask |= 1ULL << PIN_LCD_POWER;
#endif
    ESP_RETURN_ON_ERROR(gpio_config(&outputs), TAG, "GPIO config failed");
    gpio_set_level((gpio_num_t)PIN_LCD_CS, 1);
#if PIN_LCD_POWER >= 0
    gpio_set_level((gpio_num_t)PIN_LCD_POWER, 1);
#endif
    gpio_set_level((gpio_num_t)PIN_LCD_RST, 1);

    spi_bus_config_t bus = {};
    bus.sclk_io_num = PIN_LCD_SCK;
    bus.data0_io_num = PIN_LCD_D0;
    bus.data1_io_num = PIN_LCD_D1;
    bus.data2_io_num = PIN_LCD_D2;
    bus.data3_io_num = PIN_LCD_D3;
    bus.max_transfer_sz = kStripBytes;
    ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_SPI_HOST, &bus, SPI_DMA_CH_AUTO), TAG, "SPI bus init failed");

    spi_device_interface_config_t dev = {};
    dev.command_bits = 8;
    dev.address_bits = 24;
    dev.mode = 0;
    dev.clock_speed_hz = LCD_PIXEL_CLOCK_HZ;
    dev.spics_io_num = -1; // see transmit()
    dev.flags = SPI_DEVICE_HALFDUPLEX;
    dev.queue_size = 1;
    ESP_RETURN_ON_ERROR(spi_bus_add_device(LCD_SPI_HOST, &dev, &_spi), TAG, "SPI device init failed");

    if (kDataLineIdlesHigh)
        GPSPI2.ctrl.d_pol = 1; // ESP-IDF 5.3 sets this low and has no option for it

    // Reset with the bus lines already at their idle levels.
    gpio_set_level((gpio_num_t)PIN_LCD_RST, 1);
    sleepMs(200);
    gpio_set_level((gpio_num_t)PIN_LCD_RST, 0);
    sleepMs(300);
    gpio_set_level((gpio_num_t)PIN_LCD_RST, 1);
    sleepMs(300);

    for (uint16_t *&strip : _strips) {
        strip = (uint16_t *)heap_caps_malloc(kStripBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        ESP_RETURN_ON_FALSE(strip, ESP_ERR_NO_MEM, TAG, "no internal memory for display strips");
    }

    for (int pass = 0; pass < kInitPasses; pass++) {
        for (const InitCmd &c : kInitCmds) {
            ESP_RETURN_ON_ERROR(command(c.cmd, &c.param, c.paramLen), TAG, "panel init failed");
            if (c.delayMs)
                sleepMs(c.delayMs);
        }
    }

#if PIN_LCD_BL >= 0
    const ledc_timer_config_t ledc_timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = kBacklightResolution,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = kBacklightHz,
        .clk_cfg = LEDC_AUTO_CLK,
        .deconfigure = false,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&ledc_timer), TAG, "LEDC timer config failed");
    const ledc_channel_config_t ledc_channel = {
        .gpio_num = PIN_LCD_BL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0,
        .flags = { .output_invert = 0 },
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&ledc_channel), TAG, "LEDC channel config failed");
#endif
    setBrightness(kDefaultBrightness);

    ESP_LOGI(TAG, "Display ready: %s, %dx%d", BOARD_NAME, LCD_H_RES, LCD_V_RES);
    return ESP_OK;
}

void Display::setBrightness(uint8_t brightness)
{
#if PIN_LCD_BL >= 0
    const uint32_t max_duty = (1 << kBacklightResolution) - 1;
    uint32_t duty = (uint32_t)brightness * max_duty / 255;
    esp_err_t err = ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    if (err == ESP_OK)
        err = ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
#else
    const esp_err_t err = command(kCmdBrightness, &brightness, 1);
#endif
    if (err != ESP_OK)
        ESP_LOGW(TAG, "set brightness failed: %s", esp_err_to_name(err));
}

// Copy panel rows [row, row + kStripRows) of the landscape frame into a
// strip, big-endian as the panels want it.
static void IRAM_ATTR fillStrip(uint16_t *strip, const uint16_t *frame, int row)
{
    if (kRotateInSoftware) {
        // Panel column = landscape row, panel row = landscape column, one
        // of the two reversed.
        for (int col = 0; col < kPanelW; col++) {
            const int y = kRotate180 ? col : LCD_V_RES - 1 - col;
            const uint16_t *src = frame + y * LCD_H_RES;
            uint16_t *dst = strip + col;
            for (int r = row; r < row + kStripRows; r++, dst += kPanelW)
                *dst = __builtin_bswap16(src[kRotate180 ? LCD_H_RES - 1 - r : r]);
        }
    } else if (kRotate180) {
        const uint16_t *src = frame + kPanelW * (kPanelH - row) - 1;
        for (size_t i = 0; i < kStripPixels; i++)
            strip[i] = __builtin_bswap16(*src--);
    } else {
        // Two pixels at a time.
        const uint32_t *src = (const uint32_t *)(frame + row * kPanelW);
        uint32_t *dst = (uint32_t *)strip;
        for (size_t i = 0; i < kStripPixels / 2; i++) {
            const uint32_t v = *src++;
            *dst++ = ((v & 0x00FF00FF) << 8) | ((v >> 8) & 0x00FF00FF);
        }
    }
}

// The frame is in PSRAM, which the SPI driver can only send by copying it
// into internal memory, and there is too little of that for a whole frame.
// So send it in strips from two internal buffers: while one is on its way
// to the panel the next is being filled.
void Display::drawFrame(const uint16_t *frame)
{
    if (!_strips[1] || !frame)
        return;
    esp_err_t err = ESP_OK;
    if (!kWindowPerStrip)
        err = setWindow(0, 0, kPanelW - 1, kPanelH - 1);

    spi_transaction_t t = {};
    bool sending = false;
    auto finish = [&] {
        if (!sending)
            return;
        const esp_err_t e = spi_device_polling_end(_spi, portMAX_DELAY);
        gpio_set_level((gpio_num_t)PIN_LCD_CS, 1);
        sending = false;
        if (err == ESP_OK)
            err = e;
    };

    for (int row = 0, n = 0; row < kPanelH && err == ESP_OK; row += kStripRows, n ^= 1) {
        fillStrip(_strips[n], frame, row);
        finish();
        if (err == ESP_OK && kWindowPerStrip)
            err = setWindow(0, row, kPanelW - 1, row + kStripRows - 1);
        if (err != ESP_OK)
            break;
        t = {};
        t.flags = SPI_TRANS_MODE_QIO;
        t.cmd = 0x32;
        t.addr = (uint32_t)(row == 0 || kWindowPerStrip ? kCmdMemWrite : kCmdMemWriteContinue) << 8;
        t.length = kStripBytes * 8;
        t.tx_buffer = _strips[n];
        gpio_set_level((gpio_num_t)PIN_LCD_CS, 0);
        err = spi_device_polling_start(_spi, &t, portMAX_DELAY);
        if (err == ESP_OK)
            sending = true;
        else
            gpio_set_level((gpio_num_t)PIN_LCD_CS, 1);
    }
    finish();
    if (err != ESP_OK)
        ESP_LOGE(TAG, "draw failed: %s", esp_err_to_name(err));
}
