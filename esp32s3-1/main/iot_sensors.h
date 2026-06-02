#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

typedef struct {
    float temperature;
    float humidity;
    float lux;       /* approximate ambient light from APDS-9960 (uncalibrated) */
    bool lux_valid;  /* false when the APDS-9960 read failed or sensor absent */
} iot_sensor_sample_t;

void vTaskShtc3(void *pvParameters);
bool iot_sensors_set_sample_period(uint32_t seconds);
