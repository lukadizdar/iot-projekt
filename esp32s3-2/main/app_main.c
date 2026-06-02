#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "iot_sensors.h"
#include "led_rgb.h"
#include "mqtt_thingsboard.h"

static const char *TAG = "app_main";

void app_main(void)
{
    esp_log_level_set("*", ESP_LOG_INFO);

    QueueHandle_t sensor_sample_queue = xQueueCreate(1, sizeof(iot_sensor_sample_t));
    if (sensor_sample_queue == NULL) {
        ESP_LOGE(TAG, "Failed to create sensor sample queue");
        return;
    }

    xTaskCreate(vTaskShtc3, "shtc3_task", 4096, sensor_sample_queue, 5, NULL);
    xTaskCreate(vTaskMqtt, "mqtt_task", 8192, sensor_sample_queue, 5, NULL);
    xTaskCreate(vTaskLedRgb, "led_rgb_task", 4096, NULL, 3, NULL);
}

