// Button input, display-mode persistence and the alarm tick timer.
// See input.h for the design notes. Moved out of main.cpp (then S3Dash.cpp) unchanged
// in behavior (the NVS packing, ISR flow and alarm predicate are the
// ones the monolith had).

#include "input.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/gpio_filter.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "dash_data.h"
#include "display.h" // PIN_BUTTON_* come from board.h via display.h

std::atomic<uint32_t> atomic_display_mode = 0;
std::atomic<bool> invert_color = false;

static std::atomic<bool> nvs_mode_changed = false;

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
// Button GPIO and the oil-pressure-cycling ISR. (The display mode is
// fixed at DASH_MOUNT -- the dash view is the only view -- so the
// former display-mode button on PIN_BUTTON_MODE is not configured.)

static void IRAM_ATTR gpio_interrupt_handler(void *args)
{
    const uint32_t pinNumber = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(args));
    if (pinNumber != PIN_BUTTON_OILP)
        return;
    const uint32_t rawMode = atomic_display_mode;
    DisplayMode mode = display_mode_of(rawMode);
    OilPressureMode oilp = next_oil_pressure_mode(oil_pressure_mode_of(rawMode));
    atomic_display_mode = pack_display_mode(mode, oilp);
    nvs_mode_changed = true;
}

static void configureInputOnPin(gpio_num_t pin)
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
    ESP_ERROR_CHECK(gpio_isr_handler_add(pin, gpio_interrupt_handler, (void *)(uintptr_t)pin));
}

void configure_button_inputs()
{
    configureInputOnPin((gpio_num_t)PIN_BUTTON_OILP);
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
