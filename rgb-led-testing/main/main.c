// ESP-IDF primjer: FreeRTOS task za blink/flash onboard WS2812B RGB LED
// Dodaj komponentu:
// idf.py add-dependency "espressif/led_strip"

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "led_strip.h"

#define RGB_LED_GPIO       2
#define RGB_LED_COUNT      1
#define FLASH_ON_MS        150
#define FLASH_OFF_MS       150

static led_strip_handle_t rgb_strip;

static void rgb_led_flash_task(void *pvParameters)
{
    const uint8_t colors[][3] = {
        {255, 0,   0},   // crvena
        {0,   255, 0},   // zelena
        {0,   0,   255}, // plava
        {255, 255, 255}  // bijela
    };

    while (1) {
        for (int i = 0; i < 4; i++) {
            led_strip_set_pixel(
                rgb_strip,
                0,
                colors[i][0],
                colors[i][1],
                colors[i][2]
            );
            led_strip_refresh(rgb_strip);
            vTaskDelay(pdMS_TO_TICKS(FLASH_ON_MS));

            led_strip_clear(rgb_strip);
            vTaskDelay(pdMS_TO_TICKS(FLASH_OFF_MS));
        }
    }
}

void app_main(void)
{
    led_strip_config_t strip_config = {
        .strip_gpio_num = RGB_LED_GPIO,
        .max_leds = RGB_LED_COUNT,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        .flags = {
            .invert_out = false,
        }
    };

    led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
        .mem_block_symbols = 64,
        .flags = {
            .with_dma = false,
        }
    };

    ESP_ERROR_CHECK(
        led_strip_new_rmt_device(&strip_config, &rmt_config, &rgb_strip)
    );

    led_strip_clear(rgb_strip);

    xTaskCreate(
        rgb_led_flash_task,
        "rgb_led_flash_task",
        4096,
        NULL,
        5,
        NULL
    );
}