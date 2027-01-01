#include "touch.h"

#include "board.h"

#if PIN_TOUCH_SDA >= 0

#include <atomic>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "press.h"

static constexpr char TAG[] = "TOUCH";
static constexpr uint8_t kAddress = 0x3B;
static constexpr int kTimeoutMs = 20;
// "Read touch points" command and reply layout from LilyGO's touch
// example: reply[1] is the number of fingers, the top two bits of
// reply[2] are the first finger's event (1 = lifted).
static constexpr uint8_t kReadPoints[] = {0xB5, 0xAB, 0xA5, 0x5A, 0x00, 0x00, 0x00, 0x08};
static constexpr int kMaxFingers = 2;
static constexpr int kEventLifted = 1;

static std::atomic<bool> s_tapped = false;

static void vTask_Touch(void *pvParameter)
{
    const auto dev = static_cast<i2c_master_dev_handle_t>(pvParameter);
    PressDetector press;
    bool failing = false;
    while (true)
    {
        uint8_t reply[8] = {};
        esp_err_t err = i2c_master_transmit(dev, kReadPoints, sizeof(kReadPoints), kTimeoutMs);
        if (err == ESP_OK)
            err = i2c_master_receive(dev, reply, sizeof(reply), kTimeoutMs);
        if ((err != ESP_OK) != failing)
        {
            failing = err != ESP_OK;
            ESP_LOGW(TAG, "%s", failing ? esp_err_to_name(err) : "answering");
        }
        const bool pressed = err == ESP_OK && reply[1] >= 1 && reply[1] <= kMaxFingers &&
                             reply[2] >> 6 != kEventLifted;
        if (press.update(pressed, pdTICKS_TO_MS(xTaskGetTickCount())) == PressDetector::Event::TAP)
        {
            ESP_LOGI(TAG, "tap");
            s_tapped = true;
        }
        vTaskDelay(pdMS_TO_TICKS(failing ? 1000 : 20));
    }
}

void touch_start()
{
    i2c_master_bus_config_t bus_config = {};
    bus_config.i2c_port = -1; // any free one
    bus_config.sda_io_num = (gpio_num_t)PIN_TOUCH_SDA;
    bus_config.scl_io_num = (gpio_num_t)PIN_TOUCH_SCL;
    bus_config.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_config.glitch_ignore_cnt = 7;
    i2c_device_config_t dev_config = {};
    dev_config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dev_config.device_address = kAddress;
    dev_config.scl_speed_hz = 400000;

    i2c_master_bus_handle_t bus;
    i2c_master_dev_handle_t dev;
    esp_err_t err = i2c_new_master_bus(&bus_config, &bus);
    if (err == ESP_OK)
        err = i2c_master_bus_add_device(bus, &dev_config, &dev);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "no touch: %s", esp_err_to_name(err));
        return;
    }
    xTaskCreatePinnedToCore(vTask_Touch, "touchTask", 1024 * 4, dev, 1, NULL, 0);
}

bool touch_take_tap()
{
    return s_tapped.exchange(false);
}

#else

void touch_start() {}
bool touch_take_tap() { return false; }

#endif
