#pragma once

#include <stdbool.h>

// Status LED task for the on-board WS2812 RGB LED. The color reflects, in
// priority order, the connection state and then the alarm state:
//   - no Wi-Fi                     -> blinking yellow
//   - Wi-Fi up but no ThingsBoard  -> solid yellow
//   - ThingsBoard connected        -> green = OK, red = temperature alarm,
//                                     blue = humidity alarm, purple = both
// Connection state is set by the MQTT/network task; alarm state is pushed from
// ThingsBoard via the led_alarm / humidity_alarm shared attributes. No
// threshold logic lives on the device. Takes no parameters.
void vTaskLedRgb(void *pvParameters);

// Connection state (set by the MQTT/network task).
// Safe to call from another task (the LED task polls the flags).
void led_rgb_set_wifi_connected(bool on);
void led_rgb_set_tb_connected(bool on);

// Alarm state (driven by ThingsBoard shared attributes).
// Safe to call from another task (the LED task polls the flags).
void led_rgb_set_temp_alarm(bool on);
void led_rgb_set_humidity_alarm(bool on);
