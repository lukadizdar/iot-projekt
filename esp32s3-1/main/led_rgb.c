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
#define LED_RGB_REFRESH_MS 100U
#define LED_RGB_BLINK_HALF_MS 400U
#define LED_RGB_RMT_RESOLUTION_HZ (10 * 1000 * 1000) // 10 MHz, 0.1 us/tick

// Connection and alarm state pushed from the MQTT/network task. The LED task
// polls these flags; no threshold logic lives on the device.
//   - Wi-Fi down                  -> blinking yellow
//   - Wi-Fi up, ThingsBoard down  -> solid yellow
//   - ThingsBoard up              -> alarm colors (green/red/blue/purple)
static volatile bool s_wifi_connected;
static volatile bool s_tb_connected;
static volatile bool s_temp_alarm;
static volatile bool s_humidity_alarm;

void led_rgb_set_wifi_connected(bool on) { s_wifi_connected = on; }
void led_rgb_set_tb_connected(bool on) { s_tb_connected = on; }
void led_rgb_set_temp_alarm(bool on) { s_temp_alarm = on; }
void led_rgb_set_humidity_alarm(bool on) { s_humidity_alarm = on; }

// Logical LED states, in priority order. Used for change-detection logging and
// to pick the displayed color.
typedef enum {
    LED_STATE_NO_WIFI,   // blinking yellow
    LED_STATE_NO_TB,     // solid yellow
    LED_STATE_OK,        // green
    LED_STATE_TEMP,      // red
    LED_STATE_HUMIDITY,  // blue
    LED_STATE_BOTH,      // purple
} led_state_t;

static led_state_t led_compute_state(void)
{
    if (!s_wifi_connected) {
        return LED_STATE_NO_WIFI;
    }
    if (!s_tb_connected) {
        return LED_STATE_NO_TB;
    }
    if (s_temp_alarm && s_humidity_alarm) {
        return LED_STATE_BOTH;
    }
    if (s_temp_alarm) {
        return LED_STATE_TEMP;
    }
    if (s_humidity_alarm) {
        return LED_STATE_HUMIDITY;
    }
    return LED_STATE_OK;
}

static const char *led_state_name(led_state_t state)
{
    switch (state) {
    case LED_STATE_NO_WIFI:  return "NO WIFI (yellow blink)";
    case LED_STATE_NO_TB:    return "NO THINGSBOARD (yellow)";
    case LED_STATE_TEMP:     return "ALARM temperature (red)";
    case LED_STATE_HUMIDITY: return "ALARM humidity (blue)";
    case LED_STATE_BOTH:     return "ALARM temp+humidity (purple)";
    case LED_STATE_OK:
    default:                 return "OK (green)";
    }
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

    int last_state = -1;
    int last_r = -1, last_g = -1, last_b = -1;
    bool blink_on = true;
    TickType_t blink_last = xTaskGetTickCount();
    for (;;) {
        led_state_t state = led_compute_state();

        // Drive the blink phase off elapsed time so it is independent of the
        // poll period.
        TickType_t now = xTaskGetTickCount();
        if ((now - blink_last) >= pdMS_TO_TICKS(LED_RGB_BLINK_HALF_MS)) {
            blink_on = !blink_on;
            blink_last = now;
        }

        uint8_t r = 0, g = 0, b = 0;
        switch (state) {
        case LED_STATE_NO_WIFI: // blinking yellow
            if (blink_on) {
                r = led_scale(255);
                g = led_scale(255);
            }
            break;
        case LED_STATE_NO_TB: // solid yellow
            r = led_scale(255);
            g = led_scale(255);
            break;
        case LED_STATE_TEMP: // red
            r = led_scale(255);
            break;
        case LED_STATE_HUMIDITY: // blue
            b = led_scale(255);
            break;
        case LED_STATE_BOTH: // purple
            r = led_scale(255);
            b = led_scale(255);
            break;
        case LED_STATE_OK: // green
        default:
            g = led_scale(255);
            break;
        }

        if ((int)state != last_state) {
            ESP_LOGI(LED_TAG, "status -> %s", led_state_name(state));
            last_state = (int)state;
        }

        if (r != last_r || g != last_g || b != last_b) {
            led_strip_set_pixel(strip, 0, r, g, b);
            led_strip_refresh(strip);
            last_r = r;
            last_g = g;
            last_b = b;
        }

        vTaskDelay(pdMS_TO_TICKS(LED_RGB_REFRESH_MS));
    }
}
