/*
 * Status LED backends (CONFIG_RMS_LED_*):
 *   RGB   addressable WS2812 via RMT (SparkFun Thing Plus ESP32-C6: GPIO23,
 *         ESP32-C6-DevKitC-1 / DevKitM-1: GPIO8)
 *   GPIO  plain LED on a GPIO
 *   NONE  no LED (QEMU: RMT isn't emulated)
 * Only called from task context (Task80ms): the RGB refresh waits for the
 * RMT transfer (~30 us for one LED).
 */
#include "status_led.h"

#include "esp_err.h"

#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "led";

#if CONFIG_RMS_LED_RGB
#include "led_strip.h"

static led_strip_handle_t s_strip;

void status_led_init(void)
{
    led_strip_config_t strip_config = {
        .strip_gpio_num = CONFIG_RMS_LED_GPIO_NUM,
        .max_leds = 1,
    };
    led_strip_rmt_config_t rmt_config = {
        .resolution_hz = 10 * 1000 * 1000,
        .flags.with_dma = false,
    };
    ESP_ERROR_CHECK(led_strip_new_rmt_device(&strip_config, &rmt_config, &s_strip));
    ESP_ERROR_CHECK(led_strip_clear(s_strip));
    ESP_LOGI(TAG, "RGB LED on GPIO%d", CONFIG_RMS_LED_GPIO_NUM);
}

void status_led_set(bool on)
{
    esp_err_t err;
    if (on) {
        const uint32_t b = CONFIG_RMS_LED_BRIGHTNESS;
        err = led_strip_set_pixel(s_strip, 0, 0, 0, b); /* blue */
        if (err == ESP_OK) {
            err = led_strip_refresh(s_strip);
        }
    } else {
        err = led_strip_clear(s_strip);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LED update failed: %s", esp_err_to_name(err));
    }
}

#elif CONFIG_RMS_LED_GPIO
#include "driver/gpio.h"

void status_led_init(void)
{
    gpio_reset_pin(CONFIG_RMS_LED_GPIO_NUM);
    gpio_set_direction(CONFIG_RMS_LED_GPIO_NUM, GPIO_MODE_OUTPUT);
    gpio_set_level(CONFIG_RMS_LED_GPIO_NUM, 0);
    ESP_LOGI(TAG, "GPIO LED on GPIO%d", CONFIG_RMS_LED_GPIO_NUM);
}

void status_led_set(bool on)
{
    gpio_set_level(CONFIG_RMS_LED_GPIO_NUM, on ? 1 : 0);
}

#else /* CONFIG_RMS_LED_NONE */

void status_led_init(void)
{
    ESP_LOGI(TAG, "no status LED");
}

void status_led_set(bool on)
{
    (void)on;
}
#endif

void status_led_toggle(void)
{
    static bool s_on;
    s_on = !s_on;
    status_led_set(s_on);
}
