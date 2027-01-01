#include <stdio.h>
#include <string.h>
#include <atomic>
#include <inttypes.h>
#include "ble.h"
#include "esp_err.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "driver/gpio.h"
#include "driver/twai.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "driver/gpio_filter.h"

#include "color.h"
#include "dash_data.h"
#include "drive_sim.h"
#include "lcd.h"
#include "sprite.h"
#include "views/ConnectingView.h"
#include "views/DashMountedView.h"
#include "views/DisplayModeView.h"
#include "views/SteeringWheelMountedView.h"

Display display;
Sprite sprite;

#define CPU_CORE_0 0
#define CPU_CORE_1 1

dash_data_atomic_t dash_data_share;

std::atomic<bool> is_connected = false;
std::atomic<bool> invert_color;

void vTask_LCD(void *pvParameters);
void vTask_DataInput(void *pvParameters);
void vTask_DataMock(void *pvParameter);
void vTask_DataTwai(void *pvParameter);
void notify_cb(uint8_t *data, size_t len);
void decode_can_frame(uint32_t can_id, const uint8_t *payload);
void gpio_interrupt_handler(void *args);
static void tick_timer_cb(void *arg);

// Data source is a Kconfig choice (see Kconfig.projbuild):
// BLE from the CANMIM board (default), wired TWAI via the breakout
// board, or the built-in driving-simulation mock.
enum DataSource { BLE, MOCK, TWAI_SRC };
#if CONFIG_S3DASH_DATA_SOURCE_MOCK
DataSource dataSource(MOCK);
#elif CONFIG_S3DASH_DATA_SOURCE_TWAI
DataSource dataSource(TWAI_SRC);
#else
DataSource dataSource(BLE);
#endif

typedef struct {
    uint16_t displayMode;
    uint16_t oilpressureMode;
} NvsDisplayMode;

std::atomic<uint32_t> atomic_display_mode = 0;
std::atomic<bool> nvs_mode_changed = false;

nvs_handle_t display_mode_nvs_handle;
void set_nvs_display_mode(NvsDisplayMode mode)
{
    esp_err_t err = nvs_open("storage", NVS_READWRITE, &display_mode_nvs_handle);
    if (err)
    {
        ESP_LOGE("DISPLAY MODE", "error opening nvs handle for display mode, %s", esp_err_to_name(err));
    }
    err = nvs_set_u32(display_mode_nvs_handle, "display_mode", *reinterpret_cast<uint32_t*>(&mode));
    if (err)
    {
        ESP_LOGE("DISPLAY MODE", "nvs set operation failed %s", esp_err_to_name(err));
    }
    err = nvs_commit(display_mode_nvs_handle);
    if (err)
    {
        ESP_LOGE("DISPLAY MODE", "nvs commit failed %s", esp_err_to_name(err));
    }
    nvs_close(display_mode_nvs_handle);
    ESP_LOGI("NVS", "DisplayMode commited to NVS memory");
}

void print_mcu_info()
{
    /* Print chip information */
    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);
    printf("This is %s chip with %d CPU core(s), WiFi%s%s, ",
           CONFIG_IDF_TARGET,
           chip_info.cores,
           (chip_info.features & CHIP_FEATURE_BT) ? "/BT" : "",
           (chip_info.features & CHIP_FEATURE_BLE) ? "/BLE" : "");

    printf("silicon revision %" PRIi16 ", ", chip_info.revision);

    uint32_t size_flash_chip;
    esp_flash_get_size(NULL, &size_flash_chip);
    printf("%ldMB %s flash\n", size_flash_chip / (1024 * 1024),
           (chip_info.features & CHIP_FEATURE_EMB_FLASH) ? "embedded" : "external");

    printf("Minimum free heap size: %ld bytes\n", esp_get_minimum_free_heap_size());
}

void configureInputOnPin(gpio_num_t pin)
{
    gpio_config_t io_conf;
    memset(&io_conf, 0, sizeof(gpio_config_t));
    io_conf.intr_type = GPIO_INTR_POSEDGE;
    io_conf.pin_bit_mask |= 1ULL << pin;
    io_conf.mode = GPIO_MODE_INPUT;
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io_conf.pull_up_en = GPIO_PULLUP_DISABLE;
    ESP_ERROR_CHECK(gpio_config(&io_conf));
    gpio_pin_glitch_filter_config_t glitch_filter = {
        .clk_src = GLITCH_FILTER_CLK_SRC_DEFAULT,
        .gpio_num = pin,
    };
    gpio_glitch_filter_handle_t glitch_handle;
    ESP_ERROR_CHECK(gpio_new_pin_glitch_filter(&glitch_filter, &glitch_handle));
    ESP_ERROR_CHECK(gpio_glitch_filter_enable(glitch_handle));
    ESP_ERROR_CHECK(gpio_isr_handler_add(pin, gpio_interrupt_handler, (void*) pin));
}

void restoreDisplayMode()
{
    NvsDisplayMode displayMode;
    esp_err_t err = nvs_open("storage", NVS_READWRITE, &display_mode_nvs_handle);
    if (err)
    {
        ESP_LOGE("DISPLAY MODE", "Failed to open nvs handle for display mode, %s", esp_err_to_name(err));
    }

    uint32_t nvs_display_mode;
    err = nvs_get_u32(display_mode_nvs_handle, "display_mode", &nvs_display_mode);
    nvs_close(display_mode_nvs_handle);
    if (err == ESP_OK) {
        displayMode = *reinterpret_cast<NvsDisplayMode*>(&nvs_display_mode);
        if (displayMode.displayMode > STEERING_WHEEL_MOUNT || displayMode.oilpressureMode > OILP_1) {
            ESP_LOGW("DISPLAY MODE", "Unknown display mode. Revert to default");
            displayMode.displayMode = DASH_MOUNT;
            displayMode.oilpressureMode = OILP_0;
            set_nvs_display_mode(displayMode);
        } else {
            ESP_LOGI("DISPLAY MODE", "Display mode restored");
        }
    } else {
        ESP_LOGI("DISPLAY MODE", "No persisted display mode. Persisting default mode.");
        displayMode.displayMode = DASH_MOUNT;
        displayMode.oilpressureMode = OILP_0;
        set_nvs_display_mode(displayMode);
    }
    atomic_display_mode = *reinterpret_cast<uint32_t *>(&displayMode);
}

extern "C" void app_main(void)
{
    print_mcu_info();
    esp_err_t err = gpio_install_isr_service(0);
    if (err)
    {
        ESP_LOGE("MAIN", "Failed enable gpio isr service");
    }
    // NOTE: the T-Display-S3 build drove GPIO15 high as a display power
    // enable. On the T-Display-S3 Long GPIO15 is the touch/PMU I2C SDA
    // line -- do not touch it. Panel power on the Long comes from its
    // SY6970 PMU; see the TODO in Display::init() (display.cpp).

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    restoreDisplayMode();

    configureInputOnPin((gpio_num_t)PIN_BUTTON_OILP);
    configureInputOnPin((gpio_num_t)PIN_BUTTON_MODE);

    ESP_ERROR_CHECK(display.init());
    display.setBrightness(255);

    // Framebuffer lives in PSRAM (640x180x2 = 225 KB, too big to be
    // casual about internal SRAM).
    uint16_t *framebuffer = (uint16_t *)heap_caps_malloc(
        LCD_H_RES * LCD_V_RES * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!framebuffer)
    {
        ESP_LOGE("MAIN", "Failed to allocate framebuffer in PSRAM");
        return;
    }
    memset(framebuffer, 0, LCD_H_RES * LCD_V_RES * sizeof(uint16_t));
    sprite.setBuffer(framebuffer, LCD_H_RES, LCD_V_RES);
    ESP_LOGI("S3Dash", "Display init complete");

    switch (dataSource)
    {
    case BLE:
        ble_init();
        set_ble_notify_callback(notify_cb);
        break;
    case TWAI_SRC: {
        twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(
            (gpio_num_t)PIN_TWAI_TX, (gpio_num_t)PIN_TWAI_RX, TWAI_MODE_NORMAL);
        static const twai_timing_config_t kTiming125  = TWAI_TIMING_CONFIG_125KBITS();
        static const twai_timing_config_t kTiming250  = TWAI_TIMING_CONFIG_250KBITS();
        static const twai_timing_config_t kTiming500  = TWAI_TIMING_CONFIG_500KBITS();
        static const twai_timing_config_t kTiming800  = TWAI_TIMING_CONFIG_800KBITS();
        static const twai_timing_config_t kTiming1000 = TWAI_TIMING_CONFIG_1MBITS();
        const twai_timing_config_t *t_sel = &kTiming500;
        switch (CONFIG_S3DASH_TWAI_BITRATE_KBPS) {
        case 125:  t_sel = &kTiming125;  break;
        case 250:  t_sel = &kTiming250;  break;
        case 800:  t_sel = &kTiming800;  break;
        case 1000: t_sel = &kTiming1000; break;
        default:                         break;
        }
        twai_timing_config_t t_config = *t_sel;
        twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();
        ESP_ERROR_CHECK(twai_driver_install(&g_config, &t_config, &f_config));
        ESP_ERROR_CHECK(twai_start());
        ESP_LOGI("S3Dash", "TWAI started: TX=%d RX=%d @ %d kbit/s",
                 PIN_TWAI_TX, PIN_TWAI_RX, CONFIG_S3DASH_TWAI_BITRATE_KBPS);
        xTaskCreatePinnedToCore(vTask_DataTwai, "twaiTask", 1024*4, NULL, tskIDLE_PRIORITY, NULL, CPU_CORE_0);
        break;
    }
    case MOCK:
        xTaskCreatePinnedToCore(vTask_DataMock, "dataTask", 1024*4, NULL, tskIDLE_PRIORITY, NULL, CPU_CORE_0);
        break;
    }
    invert_color = false;
    const esp_timer_create_args_t tick_timer_args = {
        .callback = &tick_timer_cb,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "tick_timer",
        .skip_unhandled_events = false,
    };

    esp_timer_handle_t tick_timer = NULL;
    ESP_ERROR_CHECK(esp_timer_create(&tick_timer_args, &tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, 100000));
    xTaskCreatePinnedToCore(vTask_LCD, "lcdTask", 1024 * 16, NULL, 1, NULL, CPU_CORE_1);
}

dash_data_t dash_data;
void vTask_LCD(void *pvParameters)
{

    while (3)
    {
        vTaskDelay(10/portTICK_PERIOD_MS);
        DashData::dash_data_copy(dash_data_share, dash_data);
        DashData::clamp(&dash_data);
        uint32_t displayModeRaw = atomic_display_mode;
        NvsDisplayMode displayMode = *reinterpret_cast<NvsDisplayMode*>(&displayModeRaw);
        if (!is_connected)
        {
            ConnectingView(&sprite).render();
        }
        else
        {
            switch (displayMode.displayMode) {
                case DASH_MOUNT:
                {
                    DashMountedView view(&sprite);
                    view.setOilP(static_cast<OilPressureMode>(displayMode.oilpressureMode));
                    view.setInvertColor(invert_color);
                    view.render(&dash_data);
                }
                break;
                case STEERING_WHEEL_MOUNT:
                SteeringWheelMountedView(&sprite).render(&dash_data);
                break;
            }
        }
        if (nvs_mode_changed) {
            nvs_mode_changed = false;
            set_nvs_display_mode(displayMode);
        }
        // Full-frame flush; blocks until the panel IO queue has taken it.
        sprite.flush(&display);
    }
}

// Driving-simulation mock: feeds dash_data_share from the DriveSim
// state machine (drive_sim.h) -- a cold start, warm-up, acceleration
// runs, corners and cruise, looping. Nothing here is static.
void vTask_DataMock(void *pvParameter)
{
    vTaskDelay(300);
    DriveSim sim(100);
    drive_sim_output_t out;
    is_connected = true;
    while (1)
    {
        sim.tick(100, &out);
        dash_data_share.rpm = out.rpm;
        dash_data_share.oil_pressure0 = out.oil_pressure0;
        dash_data_share.oil_pressure1 = out.oil_pressure1;
        dash_data_share.oil_temp = out.oil_temp;
        dash_data_share.engine_coolant_temp = out.engine_coolant_temp;
        dash_data_share.throttle_per = out.throttle_per;
        dash_data_share.brake_per = out.brake_per;
        dash_data_share.steering = out.steering;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// Wired CAN via the breakout board: TWAI receive loop. Every standard
// data frame goes through the same decode as the BLE path.
void vTask_DataTwai(void *pvParameter)
{
    twai_message_t msg;
    while (1)
    {
        if (twai_receive(&msg, portMAX_DELAY) != ESP_OK)
            continue;
        if (msg.extd || msg.rtr)
            continue;
        if (msg.data_length_code < 6)
            continue; // decoders read up to payload byte 5
        decode_can_frame(msg.identifier, msg.data);
    }
}

// Shared CAN frame decode, used by both the BLE notification callback
// and the TWAI receive task. payload points at 8 frame data bytes.
void IRAM_ATTR decode_can_frame(uint32_t can_id, const uint8_t *payload)
{
    is_connected = true;
    switch (can_id)
    {
    case 0x40:
        dash_data_share.rpm = static_cast<uint16_t>(bitsToUIntLe((uint8_t *)payload, 16, 14));
        dash_data_share.throttle_per = ((int)*(payload + 4)) * 100 / 255;
        break;
    case 0x138:
        dash_data_share.steering = *(int16_t *)(payload + 2) / 10;
        break;
    case 0x139:
        dash_data_share.brake_per = ((int)*(payload + 5)) * 128 / 100;
        break;
    case 0x345:
        dash_data_share.oil_temp = ((int)*(payload + 3)) - 40;
        dash_data_share.oil_temp = dash_data_share.oil_temp * 9 / 5 + 32;
        dash_data_share.engine_coolant_temp = ((int)*(payload + 4)) - 40;
        dash_data_share.engine_coolant_temp = dash_data_share.engine_coolant_temp * 9 / 5 + 32;
        break;
    case 0x662:
        dash_data_share.oil_pressure0 = static_cast<uint16_t>(bitsToUIntLe((uint8_t *)payload, 0, 16)) / 10;
        dash_data_share.oil_pressure1 = static_cast<uint16_t>(bitsToUIntLe((uint8_t *)payload, 16, 16)) / 10;
        break;
    }
}

void IRAM_ATTR notify_cb(uint8_t *data, size_t len)
{
    if (len < 12)
        return;
    uint32_t can_id = *(uint32_t *)data;
    uint8_t *payload = data + 4;

    decode_can_frame(can_id, payload);
}

void IRAM_ATTR gpio_interrupt_handler(void *args)
{
    uint32_t displayModeRaw = atomic_display_mode;
    NvsDisplayMode displayMode = *reinterpret_cast<NvsDisplayMode*>(&displayModeRaw);
    uint16_t pinNumber = (int)args;
    {
        if (pinNumber == PIN_BUTTON_MODE)
        {
            displayMode.displayMode++;
            if (displayMode.displayMode > STEERING_WHEEL_MOUNT)
                displayMode.displayMode = DASH_MOUNT;
        }

        if (pinNumber == PIN_BUTTON_OILP)
        {
            displayMode.oilpressureMode++;
            if (displayMode.oilpressureMode > OILP_1)
                displayMode.oilpressureMode = OILP_0;
        }
    }
    atomic_display_mode = *reinterpret_cast<uint32_t *>(&displayMode);
    nvs_mode_changed = true;
}

static void tick_timer_cb(void *arg)
{
    uint32_t displayModeRaw = atomic_display_mode;
    NvsDisplayMode displayMode = *reinterpret_cast<NvsDisplayMode*>(&displayModeRaw);
    if (dash_data_share.rpm >=3500) {
        if (displayMode.oilpressureMode == OILP_0 && dash_data_share.oil_pressure0 <35) {
            invert_color = !invert_color;
            // TODO(buzzer): this flashing low-oil-pressure alarm is the
            // hook point for the breakout board's buzzer. Once PIN_BUZZER
            // (lcd.h) is assigned, sound the buzzer while the alarm is
            // active. Nothing drives the buzzer yet.
            return;
        }
        if (displayMode.oilpressureMode == OILP_1 && dash_data_share.oil_pressure1 <35) {
            invert_color = !invert_color;
            return;
        }
    }
    invert_color = false;
}
