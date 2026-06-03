#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"
#include "sdkconfig.h"

#include "led_rgb.h"

static const char *LED_TAG = "led_rgb";

#define LED_RGB_GPIO ((int)CONFIG_LED_RGB_GPIO)
#define LED_RGB_BRIGHTNESS ((uint32_t)CONFIG_LED_RGB_BRIGHTNESS)
#define LED_RGB_REFRESH_MS 200U
#define LED_RGB_RMT_RESOLUTION_HZ (10 * 1000 * 1000) // 10 MHz, 0.1 us/tick

// Alarm states pushed from ThingsBoard (via the led_alarm and humidity_alarm
// shared attributes). The LED task polls these flags; no threshold logic
// lives on the device.
static volatile bool s_temp_alarm;
static volatile bool s_humidity_alarm;

void led_rgb_set_temp_alarm(bool on)
{
    s_temp_alarm = on;
}

void led_rgb_set_humidity_alarm(bool on)
{
    s_humidity_alarm = on;
}

// Scales a 0-255 color channel down to the configured brightness so the
// on-board LED is not blindingly bright.
static inline uint8_t led_scale(uint8_t value)
{
    return (uint8_t)(((uint32_t)value * LED_RGB_BRIGHTNESS) / 255U);
}

void vTaskLedRgb(void *pvParameters)
{
    (void)pvParameters;

    led_strip_handle_t strip = NULL;
    led_strip_config_t strip_cfg = {
        .strip_gpio_num = LED_RGB_GPIO,
        .max_leds = 1,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        .flags = {
            .invert_out = false,
        },
    };
    led_strip_rmt_config_t rmt_cfg = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = LED_RGB_RMT_RESOLUTION_HZ,
        .flags = {
            .with_dma = false,
        },
    };

    esp_err_t err = led_strip_new_rmt_device(&strip_cfg, &rmt_cfg, &strip);
    if (err != ESP_OK) {
        ESP_LOGE(LED_TAG, "led_strip init on GPIO%d failed: %s", LED_RGB_GPIO, esp_err_to_name(err));
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(LED_TAG, "RGB status LED on GPIO%d (brightness %u/255)", LED_RGB_GPIO, (unsigned)LED_RGB_BRIGHTNESS);

    bool last_temp = false;
    bool last_humidity = false;
    bool first = true;
    for (;;) {
        bool temp = s_temp_alarm;
        bool humidity = s_humidity_alarm;
        if (first || temp != last_temp || humidity != last_humidity) {
            // Combine the two alarm flags into a single color:
            //   none -> green, temp -> red, humidity -> blue, both -> purple.
            uint8_t r = 0, g = 0, b = 0;
            const char *label;
            if (temp && humidity) {
                r = led_scale(255);
                b = led_scale(255); // purple
                label = "ALARM temp+humidity (purple)";
            } else if (temp) {
                r = led_scale(255); // red
                label = "ALARM temperature (red)";
            } else if (humidity) {
                b = led_scale(255); // blue
                label = "ALARM humidity (blue)";
            } else {
                g = led_scale(255); // green
                label = "OK (green)";
            }
            led_strip_set_pixel(strip, 0, r, g, b);
            led_strip_refresh(strip);
            ESP_LOGI(LED_TAG, "status -> %s", label);
            last_temp = temp;
            last_humidity = humidity;
            first = false;
        }
        vTaskDelay(pdMS_TO_TICKS(LED_RGB_REFRESH_MS));
    }
}
