#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

typedef struct {
    float temperature;
    float humidity;
} iot_sensor_sample_t;

void vTaskIotSensors(void *pvParameters);
void vTaskShtc3(void *pvParameters);
bool iot_sensors_set_sample_period(uint32_t seconds);
