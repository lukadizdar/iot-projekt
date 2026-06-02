#pragma once

#include <stdbool.h>

// Status LED task for the on-board WS2812 RGB LED. Shows green when the
// system is OK and red when an alarm is active. The alarm state is driven
// entirely from ThingsBoard via the led_alarm shared attribute; no
// threshold logic lives on the device. Takes no parameters.
void vTaskLedRgb(void *pvParameters);

// Sets the alarm state shown by the LED: true -> red, false -> green.
// Safe to call from another task (the LED task polls the flag).
void led_rgb_set_alarm(bool on);
