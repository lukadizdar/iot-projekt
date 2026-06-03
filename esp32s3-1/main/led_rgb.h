#pragma once

#include <stdbool.h>

// Status LED task for the on-board WS2812 RGB LED. Colors reflect the alarm
// state pushed from ThingsBoard: green = OK, red = temperature alarm,
// blue = humidity alarm, purple = both alarms active. The states are driven
// entirely from ThingsBoard via the led_alarm (temperature) and humidity_alarm
// shared attributes; no threshold logic lives on the device. Takes no
// parameters.
void vTaskLedRgb(void *pvParameters);

// Sets the temperature alarm state (led_alarm shared attribute).
// Safe to call from another task (the LED task polls the flag).
void led_rgb_set_temp_alarm(bool on);

// Sets the humidity alarm state (humidity_alarm shared attribute).
// Safe to call from another task (the LED task polls the flag).
void led_rgb_set_humidity_alarm(bool on);
