#include <cstdlib>
#include <atomic>
#include <cinttypes>
#include <cstdio>
#include <cstring>

#include "driver/gpio.h"
#include "driver/twai.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_chip_info.h"
#include "esp_err.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "ble_client.h"
#include "can_encode.h"
#include "dash_data.h"
#include "display.h"
#include "drive_sim.h"
#include "input.h"
#include "sprite.h"
#include "touch.h"
#include "dimmer.h"
#include "views/connecting_view.h"
#include "views/dash_view.h"

static Display display;
static Sprite sprite;

// Data comes in on core 0, the LCD task draws on core 1.
static constexpr BaseType_t kDataCore = 0;
static constexpr BaseType_t kLcdCore = 1;

// dash_data_share and is_connected live in dash_data.cpp (declared in
// dash_data.h), next to decode_can_frame which produces them. The
// display-mode state (atomic_display_mode, invert_color) and the
// button/tick handling live in input.cpp (declared in input.h).

static void vTask_LCD(void *pvParameters);
static void vTask_DataMock(void *pvParameter);
static void vTask_DataTwai(void *pvParameter);
static void notify_cb(uint8_t *data, size_t len);
static void ble_disconnected_cb();

// Data source is a Kconfig choice (see Kconfig.projbuild):
// BLE from the CANMIM board (default), wired TWAI via the breakout
// board, or the built-in driving-simulation mock.
enum class DataSource { BLE, MOCK, TWAI };
#if CONFIG_S3DASH_DATA_SOURCE_MOCK
static constexpr DataSource kDataSource = DataSource::MOCK;
#elif CONFIG_S3DASH_DATA_SOURCE_TWAI
static constexpr DataSource kDataSource = DataSource::TWAI;
#if !CONFIG_TWAI_ERRATA_FIX_LISTEN_ONLY_DOM
#error "Without this workaround, listen-only mode can disturb the car's CAN bus"
#endif
#else
static constexpr DataSource kDataSource = DataSource::BLE;
#endif

static void print_mcu_info()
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

extern "C" void app_main(void)
{
    print_mcu_info();
    // Version comes from git describe via PROJECT_VER (top-level
    // CMakeLists), so a unit in the paddock can be matched to a build.
    ESP_LOGI("S3Dash", "Firmware version: %s", esp_app_get_description()->version);
    // NOTE: the T-Display-S3 build drove GPIO15 high as a display power
    // enable. On the T-Display-S3 Long GPIO15 is the touch/PMU I2C SDA
    // line -- do not touch it.

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    restore_display_mode();

    configure_button_inputs();

    ESP_ERROR_CHECK(display.init());
    touch_start();

    // Framebuffer lives in PSRAM (about 250 KB, too big to be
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

    switch (kDataSource)
    {
    case DataSource::BLE:
        ble_init();
        set_ble_notify_callback(notify_cb);
        set_ble_disconnect_callback(ble_disconnected_cb);
        break;
    case DataSource::TWAI: {
        // Listen only: the dash must never affect the car's bus, so it
        // sends no frames, acknowledgments or error flags. (The ESP32-S3
        // can still send error flags in this mode; ESP-IDF works around
        // that with CONFIG_TWAI_ERRATA_FIX_LISTEN_ONLY_DOM, checked below.)
        twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(
            (gpio_num_t)PIN_TWAI_TX, (gpio_num_t)PIN_TWAI_RX, TWAI_MODE_LISTEN_ONLY);
        g_config.tx_queue_len = 0;
        // The default of 5 loses frames that arrive back to back, and the
        // car's bus carries far more than the six IDs we decode.
        g_config.rx_queue_len = 64;
        twai_timing_config_t t_config = *twai_timing_for_kbps(CONFIG_S3DASH_TWAI_BITRATE_KBPS);
        twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();
        ESP_ERROR_CHECK(twai_driver_install(&g_config, &t_config, &f_config));
        ESP_ERROR_CHECK(twai_start());
        ESP_LOGI("S3Dash", "TWAI started, listen only: TX=%d RX=%d @ %d kbit/s",
                 PIN_TWAI_TX, PIN_TWAI_RX, CONFIG_S3DASH_TWAI_BITRATE_KBPS);
        xTaskCreatePinnedToCore(vTask_DataTwai, "twaiTask", 1024*4, NULL, tskIDLE_PRIORITY, NULL, kDataCore);
        break;
    }
    case DataSource::MOCK:
        xTaskCreatePinnedToCore(vTask_DataMock, "dataTask", 1024*4, NULL, tskIDLE_PRIORITY, NULL, kDataCore);
        break;
    }
    start_tick_timer();
    xTaskCreatePinnedToCore(vTask_LCD, "lcdTask", 1024 * 16, NULL, 1, NULL, kLcdCore);
}

// Data-freshness watchdog timeout: no decoded frame for this long and
// the dash drops back to the Connecting screen (Kconfig-tunable).
static constexpr uint32_t kDataStaleTimeoutMs = CONFIG_S3DASH_DATA_STALE_TIMEOUT_MS;

// Logs the frame rate every 10 s, in bench (mock) builds only.
class FrameTimer
{
public:
    void drawing() { _drawStart = now(); }
    void sending() { _sendStart = now(); }
    void done()
    {
        const int64_t end = now();
        _drawUs += _sendStart - _drawStart;
        _sendUs += end - _sendStart;
        _frames++;
        if (end - _since < 10000000)
            return;
        ESP_LOGI("FPS", "%.1f fps, draw %.1f ms, send %.1f ms", _frames * 1e6 / (end - _since),
                 _drawUs / 1000.0 / _frames, _sendUs / 1000.0 / _frames);
        _since = end;
        _drawUs = _sendUs = 0;
        _frames = 0;
    }

private:
    static int64_t now() { return kDataSource == DataSource::MOCK ? esp_timer_get_time() : 0; }

    int64_t _since = now(), _drawStart = 0, _sendStart = 0, _drawUs = 0, _sendUs = 0;
    int _frames = 0;
};

static void vTask_LCD(void *pvParameters)
{
    dash_data_t dash_data;
    FrameTimer timer;
    ConnectingView connectingView(&sprite);
    // Kept across frames: the gauges' smoothing filters live in the view.
    static DashView view(&sprite);
    Dimmer dimmer(kDayBrightness, kNightBrightness);
    uint8_t brightness = kDayBrightness;
    TickType_t lastWake = xTaskGetTickCount();
    while (true)
    {
        // At most ~60 fps; when a frame runs over, still yield one tick.
        if (xTaskDelayUntil(&lastWake, pdMS_TO_TICKS(16)) == pdFALSE)
        {
            vTaskDelay(1);
            lastWake = xTaskGetTickCount();
        }
        timer.drawing();
        // Freshness watchdog: covers the silent-stop cases the BLE
        // disconnect callback cannot (silent TWAI bus, dead transceiver,
        // a producer task wedged). decode_can_frame stamps every
        // frame; if the stamp ages out, stop rendering stale data.
        if (is_connected && !DashData::data_fresh(kDataStaleTimeoutMs))
            is_connected = false;
        const uint32_t nowMs = pdTICKS_TO_MS(xTaskGetTickCount());
        const bool wasNight = dimmer.night();
        const bool byHand = poll_inputs(nowMs);
        if (byHand)
            dimmer.toggle();
        const uint8_t wanted = dimmer.update(DashData::headlights_on(kDataStaleTimeoutMs), nowMs);
        if (dimmer.night() != wasNight)
            ESP_LOGI("DIMMER", "%s brightness, by %s", dimmer.night() ? "night" : "day",
                     byHand ? "hand" : "headlights");
        if (wanted != brightness)
            display.setBrightness(brightness = wanted);
        DashData::dash_data_copy(dash_data_share, dash_data);
        DashData::clamp(&dash_data);
        dash_data.brightness = (brightness * 100 + 127) / 255;
        const uint32_t rawMode = atomic_display_mode;
        const OilPressureMode oilp = oil_pressure_mode_of(rawMode);
        if (!is_connected)
        {
            connectingView.render();
            view.invalidate();
        }
        else
        {
            // The dash view is the only run view (display_mode_of()
            // can only yield DASH_MOUNT; the mode half of the packed
            // word remains for NVS format compatibility).
            view.setOilP(oilp);
            view.setInvertColor(invert_color);
            view.render(&dash_data);
        }
        persist_display_mode_if_changed();
        // Full-frame flush; blocks until the panel has it.
        timer.sending();
        sprite.flush(&display);
        timer.done();
    }
}

#if CONFIG_S3DASH_BENCH_CAN_SENDER
// Bench stand-in for the car (see Kconfig.projbuild): sends the
// simulated values as CAN frames. Nothing acknowledges them, hence the
// no-ack mode and self-reception flag. It sends on PIN_TWAI_RX, the pin
// the dash receives on, so RX joins RX and PIN_TWAI_TX stays undriven. A
// CAN controller must read back its own bits, so its RX is the same pin.
static constexpr gpio_num_t kSenderPin = (gpio_num_t)PIN_TWAI_RX;

static void bench_sender_start()
{
    twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(
        kSenderPin, kSenderPin, TWAI_MODE_NO_ACK);
    g_config.tx_queue_len = 10;
    const twai_timing_config_t t_config = *twai_timing_for_kbps(CONFIG_S3DASH_TWAI_BITRATE_KBPS);
    const twai_filter_config_t f_config = {.acceptance_code = 0, .acceptance_mask = 0, .single_filter = true};
    ESP_ERROR_CHECK(twai_driver_install(&g_config, &t_config, &f_config));
    ESP_ERROR_CHECK(twai_start());
    ESP_LOGW("SENDER", "bench CAN sender on GPIO%d @ %d kbit/s: never connect to a car",
             (int)kSenderPin, CONFIG_S3DASH_TWAI_BITRATE_KBPS);
}

static void bench_sender_send(const dash_data_t &data, bool headlights)
{
    static uint32_t queued = 0, dropped = 0, calls = 0;
    for (const CanFrame &frame : encode_can_frames(data, headlights))
    {
        twai_message_t msg = {};
        msg.ss = 1;   // never retry: the next update is 17 ms away
        msg.self = 1; // no acknowledgment needed
        msg.identifier = frame.id;
        msg.data_length_code = sizeof(frame.data);
        memcpy(msg.data, frame.data, sizeof(frame.data));
        twai_transmit(&msg, 0) == ESP_OK ? queued++ : dropped++;
    }
    if (++calls % 300 != 0) // every 5 s
        return;
    twai_status_info_t st = {};
    twai_get_status_info(&st);
    ESP_LOGI("SENDER", "queued %" PRIu32 ", dropped %" PRIu32 ", failed %" PRIu32 ", bus errors %" PRIu32 ", state %d",
             queued, dropped, st.tx_failed_count, st.bus_error_count, (int)st.state);
}
#endif

// Driving-simulation mock: feeds dash_data_share from the DriveSim
// state machine (drive_sim.h) -- a cold start, warm-up, acceleration
// runs, corners and cruise, looping. Nothing here is static.
static void vTask_DataMock(void *pvParameter)
{
    vTaskDelay(300);
#if CONFIG_S3DASH_BENCH_CAN_SENDER
    bench_sender_start();
#endif
    DriveSim sim(100);
    drive_sim_output_t out;
    is_connected = true;
    // 60 updates a second: the tick is 1 ms, so step by the time that
    // has really passed instead of a fixed 16.67.
    TickType_t lastWake = xTaskGetTickCount();
    uint32_t step = 0;
    while (1)
    {
        const int dtMs = step++ % 3 == 2 ? 16 : 17; // 17 + 17 + 16 = 50 ms
        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(dtMs));
        sim.tick(dtMs, &out);
#if CONFIG_S3DASH_MOCK_THREE_DIGITS
        out.oil_pressure0 += 100;
        out.oil_pressure1 += 100;
        // Slowly up and down in the 200s, below the warning colors.
        const int swing = abs((int)(step / 30 % 80) - 40); // 0..40
        out.oil_temp = 205 + swing;
        out.engine_coolant_temp = 202 + swing / 2;
#endif
        DashData::note_frame_received(); // the sim never goes stale
        dash_data_share.rpm = out.rpm;
        dash_data_share.oil_pressure0 = out.oil_pressure0;
        dash_data_share.oil_pressure1 = out.oil_pressure1;
        dash_data_share.oil_temp = out.oil_temp;
        dash_data_share.engine_coolant_temp = out.engine_coolant_temp;
        dash_data_share.throttle_per = out.throttle_per;
        dash_data_share.brake_per = out.brake_per;
        dash_data_share.steering = out.steering;
        // Simulated headlights: 30 s off, 30 s on.
        const bool headlights = esp_timer_get_time() / 30000000 % 2;
        DashData::set_headlights(headlights);
#if CONFIG_S3DASH_BENCH_CAN_SENDER
        dash_data_t data;
        DashData::dash_data_copy(dash_data_share, data);
        bench_sender_send(data, headlights);
#endif
    }
}

// Logs the lights frame whenever its content changes (checksum and
// counter in bytes 0-1 aside), to check in the car which bit is which.
static void log_lights_change(const uint8_t *data)
{
    static uint8_t last[6] = {};
    static bool seen = false;
    if (seen && memcmp(last, data + 2, sizeof(last)) == 0)
        return;
    seen = true;
    memcpy(last, data + 2, sizeof(last));
    ESP_LOGI("LIGHTS", "0x%03X: %02X %02X %02X %02X %02X %02X %02X %02X, low beam %s", (unsigned)kCanIdLights,
             data[0], data[1], data[2], data[3], data[4], data[5], data[6], data[7],
             data[kLightsByte] & kLowBeamBit ? "on" : "off");
}

// Wired CAN via the breakout board: TWAI receive loop. Every standard
// data frame goes through the same decode as the BLE path.
static void vTask_DataTwai(void *pvParameter)
{
    twai_message_t msg;
    uint32_t frames = 0;
    TickType_t lastReport = xTaskGetTickCount();
    while (1)
    {
        const bool received = twai_receive(&msg, pdMS_TO_TICKS(1000)) == ESP_OK;
        frames += received;
        if (xTaskGetTickCount() - lastReport >= pdMS_TO_TICKS(10000))
        {
            lastReport = xTaskGetTickCount();
            twai_status_info_t st = {};
            twai_get_status_info(&st);
            ESP_LOGI("CAN", "received %" PRIu32 ", missed %" PRIu32 ", overrun %" PRIu32 ", bus errors %" PRIu32,
                     frames, st.rx_missed_count, st.rx_overrun_count, st.bus_error_count);
        }
        if (!received)
            continue;
        if (msg.extd || msg.rtr)
            continue;
        if (msg.data_length_code < 6)
            continue; // decoders read up to payload byte 5
        if (msg.identifier == kCanIdLights)
        {
            if (msg.data_length_code < 8)
                continue; // and this one up to byte 7
            log_lights_change(msg.data);
        }
        decode_can_frame(msg.identifier, msg.data);
    }
}

static void IRAM_ATTR notify_cb(uint8_t *data, size_t len)
{
    if (len < 12)
        return;
    uint32_t can_id;
    memcpy(&can_id, data, sizeof(can_id));
    const uint8_t *payload = data + 4;

    decode_can_frame(can_id, payload);
}

// BLE link dropped: stop rendering live data and fall back to the
// Connecting screen until frames arrive again (decode_can_frame sets
// is_connected back to true on the first frame of the new link).
static void ble_disconnected_cb()
{
    is_connected = false;
}
