#include <inttypes.h>
#include <stdint.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "iot_sensors.h"

static const char *TAG = "iot_sensors";
static volatile uint32_t s_sample_period_ms = CONFIG_SHTC3_SAMPLE_PERIOD_SEC * 1000U;

#define IOT_SENSORS_MIN_SAMPLE_PERIOD_SEC 5
#define IOT_SENSORS_MAX_SAMPLE_PERIOD_SEC 3600

#define SIMULATED_TEMPERATURE_C 26.0f
#define SIMULATED_HUMIDITY_PERCENT 40.0f

bool iot_sensors_set_sample_period(uint32_t seconds)
{
    if (seconds < IOT_SENSORS_MIN_SAMPLE_PERIOD_SEC || seconds > IOT_SENSORS_MAX_SAMPLE_PERIOD_SEC) {
        ESP_LOGW(TAG, "Rejected telemetry interval %" PRIu32 " s", seconds);
        return false;
    }

    s_sample_period_ms = seconds * 1000U;
    ESP_LOGI(TAG, "Telemetry interval set to %" PRIu32 " s", seconds);
    return true;
}

void vTaskIotSensors(void *pvParameters)
{
    QueueHandle_t sample_queue = (QueueHandle_t)pvParameters;

    ESP_LOGI(TAG, "Simulated sensor task started");

    while (true) {
        const iot_sensor_sample_t sample = {
            .temperature = SIMULATED_TEMPERATURE_C,
            .humidity = SIMULATED_HUMIDITY_PERCENT,
        };

        if (sample_queue != NULL) {
            xQueueOverwrite(sample_queue, &sample);
        }

        ESP_LOGI(TAG, "Temperature: %.2f C, Humidity: %.2f %%RH", sample.temperature, sample.humidity);
        vTaskDelay(pdMS_TO_TICKS(s_sample_period_ms));
    }
}

void vTaskShtc3(void *pvParameters)
{
    vTaskIotSensors(pvParameters);
}
