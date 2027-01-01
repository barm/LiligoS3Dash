// Button input, display-mode persistence and the alarm tick timer.
// See input.h for the design notes.

#include "input.h"

#include <string.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "board.h"
#include "dash_data.h"
#include "press.h"
#include "touch.h"

std::atomic<uint32_t> atomic_display_mode = 0;
std::atomic<bool> invert_color = false;

static bool nvs_mode_changed = false;

// ---------------------------------------------------------------------
// NVS persistence (runtime path for persist_*, init for restore_*).

static void set_nvs_display_mode(DisplayMode mode, OilPressureMode oilp)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open("storage", NVS_READWRITE, &handle);
    if (err)
    {
        ESP_LOGE("DISPLAY MODE", "error opening nvs handle for display mode, %s", esp_err_to_name(err));
        return;
    }
    err = nvs_set_u32(handle, "display_mode", pack_display_mode(mode, oilp));
    if (err)
    {
        ESP_LOGE("DISPLAY MODE", "nvs set operation failed %s", esp_err_to_name(err));
    }
    err = nvs_commit(handle);
    if (err)
    {
        ESP_LOGE("DISPLAY MODE", "nvs commit failed %s", esp_err_to_name(err));
    }
    nvs_close(handle);
    ESP_LOGI("NVS", "DisplayMode commited to NVS memory");
}

void restore_display_mode()
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open("storage", NVS_READWRITE, &handle);
    uint32_t nvs_display_mode = 0;
    if (err)
    {
        ESP_LOGE("DISPLAY MODE", "Failed to open nvs handle for display mode, %s", esp_err_to_name(err));
    }
    else
    {
        err = nvs_get_u32(handle, "display_mode", &nvs_display_mode);
        nvs_close(handle);
    }

    DisplayMode mode = DisplayMode::DASH_MOUNT;
    OilPressureMode oilp = OilPressureMode::OILP_0;
    if (err == ESP_OK) {
        mode = display_mode_of(nvs_display_mode);
        oilp = oil_pressure_mode_of(nvs_display_mode);
        if (mode != DisplayMode::DASH_MOUNT || oilp > OilPressureMode::OILP_1) {
            ESP_LOGW("DISPLAY MODE", "Unknown display mode. Revert to default");
            mode = DisplayMode::DASH_MOUNT;
            oilp = OilPressureMode::OILP_0;
            set_nvs_display_mode(mode, oilp);
        } else {
            ESP_LOGI("DISPLAY MODE", "Display mode restored");
        }
    } else {
        ESP_LOGI("DISPLAY MODE", "No persisted display mode. Persisting default mode.");
        set_nvs_display_mode(mode, oilp);
    }
    atomic_display_mode = pack_display_mode(mode, oilp);
}

void persist_display_mode_if_changed()
{
    if (!nvs_mode_changed)
        return;
    nvs_mode_changed = false;
    const uint32_t rawMode = atomic_display_mode;
    set_nvs_display_mode(display_mode_of(rawMode), oil_pressure_mode_of(rawMode));
}

// ---------------------------------------------------------------------
// Button and touchscreen.

void configure_button_inputs()
{
    gpio_config_t io_conf = {};
    io_conf.pin_bit_mask = 1ULL << PIN_BUTTON; // pulled up on the board
    io_conf.mode = GPIO_MODE_INPUT;
    ESP_ERROR_CHECK(gpio_config(&io_conf));
}

static void switch_oil_pressure_sensor()
{
    const uint32_t rawMode = atomic_display_mode;
    atomic_display_mode = pack_display_mode(display_mode_of(rawMode),
                                            next_oil_pressure_mode(oil_pressure_mode_of(rawMode)));
    nvs_mode_changed = true;
}

bool poll_inputs(uint32_t now_ms)
{
    static constexpr bool kHasTouch = PIN_TOUCH_SDA >= 0;
    static PressDetector button;
    const PressDetector::Event event = button.update(gpio_get_level((gpio_num_t)PIN_BUTTON) == 0, now_ms);
    const bool tap = event == PressDetector::Event::TAP;
    if (event == PressDetector::Event::HOLD || (kHasTouch && tap))
        switch_oil_pressure_sensor();
    return kHasTouch ? touch_take_tap() : tap;
}

// ---------------------------------------------------------------------
// Tick timer: low-oil-pressure alarm flash.

// At or above kOilAlarmMinRpm, if the selected sensor reads below
// kOilAlarmMinPressurePsi the dash flashes (tick_timer_cb toggles
// invert_color; DashView renders the alarm highlight while it
// is set).
static constexpr int kOilAlarmMinRpm = 3500;
static constexpr int kOilAlarmMinPressurePsi = 35;

static bool oil_pressure_alarm_active(OilPressureMode mode)
{
    if (dash_data_share.rpm < kOilAlarmMinRpm)
        return false;
    return mode == OilPressureMode::OILP_0
               ? dash_data_share.oil_pressure0 < kOilAlarmMinPressurePsi
               : dash_data_share.oil_pressure1 < kOilAlarmMinPressurePsi;
}

static void tick_timer_cb(void *arg)
{
    (void)arg;
    if (oil_pressure_alarm_active(oil_pressure_mode_of(atomic_display_mode))) {
        invert_color = !invert_color;
        // TODO(buzzer): this flashing low-oil-pressure alarm is the
        // hook point for the breakout board's buzzer. Once PIN_BUZZER
        // (board.h) is assigned, sound the buzzer while the alarm is
        // active. Nothing drives the buzzer yet.
        return;
    }
    invert_color = false;
}

void start_tick_timer()
{
    static constexpr int64_t kTickPeriodUs = 100000; // 100 ms
    const esp_timer_create_args_t tick_timer_args = {
        .callback = &tick_timer_cb,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "tick_timer",
        .skip_unhandled_events = false,
    };

    esp_timer_handle_t tick_timer = NULL;
    ESP_ERROR_CHECK(esp_timer_create(&tick_timer_args, &tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, kTickPeriodUs));
}
