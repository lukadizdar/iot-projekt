# CLAUDE.md

Shared instructions for Codex/Claude agents working anywhere under `/home/luka/repo/iot-projekt`.

> This file and `AGENTS.md` are kept identical. Edit one and mirror the change.

## Project Context

This repository contains ESP-IDF firmware projects for a smart agriculture / greenhouse system that reports sensor telemetry to ThingsBoard over MQTT. Each device auto-provisions with ThingsBoard on first boot, persists the assigned access token in NVS, and reuses it for telemetry afterwards. Temperature and humidity alarms (and the on-board RGB status LED's alarm colors) are driven server-side from ThingsBoard, not by on-device thresholds. The status LED additionally shows local connection state (yellow) before ThingsBoard is reachable.

Use Croatian for user-facing explanations unless the user asks otherwise. Keep answers practical and concise.

## Repository Layout

- `esp32s3-1/`: NULA ESP32-S3 Soldered board project.
- `esp32s3-2/`: regular Espressif ESP32-S3-DevKitC-1 project.
- `instructions.md`: original Croatian brief that drove the provisioning implementation. Treat as historical context, not a spec.
- `alarm_plan.md`: design/how-to for the dynamic per-OPG temperature alarm threshold in ThingsBoard (`temperatureHighThreshold`). Server-side config, not firmware.
- `thingsboard_info.md`: ThingsBoard-side reference for the companion web app — instance/customers (OPGs), assets (plasteniki), devices, the `ESP32 Plastenik Kontroler` device profile, alarm thresholds (`temperatureHighThreshold`, `humidityThresholdLow`, `humidityThresholdHigh`), the Root Rule Chain, and REST API recipes. Reflects the live ThingsBoard config (treat the TB UI/REST API as the source of truth).
- `rgb-led-testing/`: scratch area for WS2812 LED experiments; not part of either firmware build.

The two firmware projects now run the **same firmware**; the SHTC3 + APDS-9960 sensors and the RGB LED behave identically on both. They differ **only** in their `Kconfig.projbuild` — specifically the default `LED_RGB_GPIO` (the on-board RGB LED is wired to a different pin on each board). Everything else in `main/` is byte-for-byte equal.

Each subfolder is an independent ESP-IDF project. Run ESP-IDF commands from the specific project directory you are modifying.

## Source Tree (both projects, identical except `Kconfig.projbuild`)

`main/`:
- `app_main.c` — creates a 1-slot sample queue and spawns three tasks: `vTaskShtc3` (sensors), `vTaskMqtt` (network/ThingsBoard), `vTaskLedRgb` (status LED).
- `iot_sensors.c/.h` — SHTC3 (temp/humidity) + APDS-9960 (approximate ambient light) drivers and `vTaskShtc3`. Sample struct is `iot_sensor_sample_t { temperature, humidity, lux, lux_valid }`. Exposes `iot_sensors_set_sample_period(seconds)`. I2C pins come from Kconfig (`CONFIG_SHTC3_I2C_SDA_GPIO`, `CONFIG_SHTC3_I2C_SCL_GPIO`; defaults 8/9) on **both** projects.
- `led_rgb.c/.h` — on-board WS2812 RGB status LED task `vTaskLedRgb`. Setters: connection state `led_rgb_set_wifi_connected(bool)` / `led_rgb_set_tb_connected(bool)`, and alarm state `led_rgb_set_temp_alarm(bool)` / `led_rgb_set_humidity_alarm(bool)`. The task polls these flags and picks a color by priority: **no Wi-Fi → blinking yellow**, **Wi-Fi up but no ThingsBoard → solid yellow**, otherwise the alarm display: green = OK, red = temperature alarm, blue = humidity alarm, purple = both. Connection state is set locally by the MQTT/network task; the alarm states are pushed from ThingsBoard via the `led_alarm` (temperature) and `humidity_alarm` shared attributes. No threshold logic lives on the device. Uses the `espressif/led_strip` managed component (declared in `idf_component.yml`).
- `mqtt_thingsboard.c/.h` — Wi-Fi up, NVS init, token acquisition, MQTT client, telemetry/attribute/RPC handling. Routes the `led_alarm` shared attribute to `led_rgb_set_temp_alarm()` and `humidity_alarm` to `led_rgb_set_humidity_alarm()`, and drives the LED's connection state via `led_rgb_set_wifi_connected()` (IP/Wi-Fi events) and `led_rgb_set_tb_connected()` (MQTT connect/disconnect). Entry point `vTaskMqtt`.
- `tb_provision.c/.h` — ThingsBoard device provisioning, NVS persistence. Public API: `tb_provision_get_token(buf, size)` and `tb_provision_clear_token()`.
- `Kconfig.projbuild` — menuconfig options (see Menuconfig Checklist). This is the only file that differs between the two projects.
- `idf_component.yml` — managed component manifest (includes `espressif/led_strip`).
- `mosquitto.org.crt` — historical artifact; TLS verification uses `esp_crt_bundle_attach` (ESP-IDF CA bundle), not this file.

Keep the two projects in sync unless the user explicitly wants them to diverge. Since `main/` is identical apart from `Kconfig.projbuild`, a code change in one project should normally be mirrored to the other.

## ThingsBoard / MQTT Architecture

- Framework: ESP-IDF v6.0.1.
- MQTT backend: ThingsBoard, one ESP32 = one ThingsBoard device.
- Default broker URI in Kconfig is `mqtt://demo.thingsboard.io:1883`; override in menuconfig per device or environment.
- Telemetry topic: `CONFIG_THINGSBOARD_TELEMETRY_TOPIC` (default `v1/devices/me/telemetry`).
- MQTT username on the telemetry connection is the ThingsBoard access token. Password is empty.
- Telemetry payload currently published (the `lux` field is included only when the APDS-9960 read succeeds):
  ```json
  {"temperature":23.04,"humidity":42.91,"lux":118.40}
  ```

Do not combine multiple greenhouse devices under one ThingsBoard token unless the user explicitly asks for a gateway-style design.

### Device provisioning flow (`tb_provision.c`)

1. On boot, `tb_provision_get_token` checks NVS namespace `thingsboard`, key `tb_token`.
2. If absent: open a temporary MQTT client with username `provision` (empty password) against `CONFIG_THINGSBOARD_MQTT_BROKER_URI`, subscribe to `/provision/response`, and publish a JSON request to `/provision/request`:
   ```json
   {
     "deviceName": "ESP32_AABBCCDDEEFF",
     "provisionDeviceKey":   "<CONFIG_TB_PROVISION_KEY>",
     "provisionDeviceSecret":"<CONFIG_TB_PROVISION_SECRET>"
   }
   ```
   `deviceName` is derived from the factory MAC via `esp_efuse_mac_get_default()`.
3. On `status=SUCCESS` and `credentialsType=ACCESS_TOKEN`, extract `credentialsValue`, persist to NVS, tear down the temporary client.
4. The acquired token is then used as the MQTT username for the long-lived telemetry connection.
5. Provisioning failures retry every 10 s. Each provisioning attempt has a 30 s response timeout.
6. **Auto re-provisioning:** if the telemetry MQTT broker rejects the token with `MQTT_ERROR_TYPE_CONNECTION_REFUSED` three times in a row, the firmware clears the NVS token and re-runs provisioning. Use `tb_provision_clear_token()` to force the same flow manually.

### ThingsBoard data split

- **Telemetry**: live measurements — `temperature`, `humidity`, and `lux` (the last only when the APDS-9960 read succeeds). Published to the configured telemetry topic.
- **Client attributes** (published to `v1/devices/me/attributes` on each connect): hardware/runtime identity — `device_model`, `mac_address`, `wifi_ssid`, `sensor_type` (currently hard-coded `SHTC3`; the APDS-9960 is not yet reflected here), `firmware` (IDF version).
- **Shared attributes** (server → device, requested on connect via `v1/devices/me/attributes/request/1` with `sharedKeys=telemetry_interval_s,led_alarm,humidity_alarm`): operational metadata such as `greenhouse_id`, `sensor_position`, `crop`, `location`, plus runtime knobs `telemetry_interval_s` (sample period), `led_alarm` (bool → temperature alarm) and `humidity_alarm` (bool → humidity alarm); the two alarm flags together drive the RGB status LED. Operational metadata is managed in ThingsBoard, not in firmware Kconfig.
- **Server attributes (alarm thresholds)**: alarm thresholds are configured in ThingsBoard, not in firmware.
  - **Temperature** — `temperatureHighThreshold` is set per **Device** (override) or per **Customer/OPG** (the OPG default) via *Devices/Customer → Attributes → Server attributes* (or a customer-scoped dashboard widget). The "High temperature" Device Profile alarm reads it as a dynamic value with `inherit` (device → customer → tenant → default 28); the clear condition uses `temperatureHighThresholdClear` (= threshold − 1). See `alarm_plan.md`.
  - **Humidity** — `humidityThresholdLow` and `humidityThresholdHigh` (per **Device**, e.g. 45 / 60) bound the allowed range. The "Bad humidity" Device Profile alarm fires when `humidity < humidityThresholdLow` **or** `humidity > humidityThresholdHigh`, and clears once humidity is back inside the range.
  - Live keys/values per device are documented in `thingsboard_info.md`.

The MQTT client subscribes to:
- `v1/devices/me/rpc/request/+` — RPC requests (responds on `v1/devices/me/rpc/response/<id>`).
- `v1/devices/me/attributes` — push of shared attributes.
- `v1/devices/me/attributes/response/+` — response to the initial shared-attribute fetch.

Supported RPC methods:
- `getTelemetryInterval` — returns current sample period.
- `setTelemetryInterval` — updates the SHTC3 sample period (accepts the value either at top-level key `telemetry_interval_s` or under `params`). Bounded to `[5, 3600]` seconds.

### RGB status LED & temperature / humidity alarms

The on-device RGB LED is a pure display of server state — there is **no** temperature or humidity threshold logic in firmware:

1. The Device Profile alarms fire server-side: "High temperature" using the dynamic `temperatureHighThreshold` (see `alarm_plan.md`), and "Bad humidity" when humidity leaves the configured range (server-side `humidityThresholdLow` / `humidityThresholdHigh` attributes, set per Device — e.g. 45 / 60).
2. ThingsBoard rule chains reflect those alarms into the `led_alarm` (temperature) and `humidity_alarm` shared attributes (true on create, false on clear).
3. The device receives `led_alarm` / `humidity_alarm` (on connect via the shared-attribute fetch, and on later pushes), calls `led_rgb_set_temp_alarm()` / `led_rgb_set_humidity_alarm()`, and the WS2812 shows the combined color: green (OK), red (temperature), blue (humidity), purple (both).

**Connection state takes precedence over the alarm colors** (this part is local/on-device, not server-driven): while the device has no Wi-Fi the LED blinks yellow, and once Wi-Fi is up but ThingsBoard isn't connected (including during provisioning) it is solid yellow. Only after the telemetry MQTT connects does it show the green/red/blue/purple alarm display above. The MQTT task sets this via `led_rgb_set_wifi_connected()` (IP/Wi-Fi events) and `led_rgb_set_tb_connected()` (MQTT connect/disconnect).

Changing `temperatureHighThreshold` for one Device/Customer therefore only affects that entity's alarm and its LED — never other OPGs.

## Sensors (both projects)

- **SHTC3** (temp/humidity), I2C addr `0x70` on `I2C_NUM_0`, pins from Kconfig (`CONFIG_SHTC3_I2C_SDA_GPIO`/`SCL`, defaults 8/9). Cycle: wake → 20 ms delay → measure → read 6 bytes → CRC8 (poly 0x31, init 0xFF) on both halves → sleep. On `ESP_ERR_INVALID_RESPONSE`, retries once after 20 ms.
- **APDS-9960** (ambient light), I2C addr `0x39`, **shares the SHTC3 bus** (`I2C_NUM_0`, same SDA/SCL) — the two distinct addresses coexist on one bus. The reported `lux` is an approximate, **uncalibrated** relative light level derived from the IR-compensated Clear channel and scaled by `APDS_LUX_SCALE` (tune in `iot_sensors.c`). **Saturation:** the channels top out near **1025 counts** at the configured 64x gain / max integration (not the textbook 65535); when Clear pins at full scale the IR compensation would collapse to a bogus 0, so the firmware instead reports the ceiling `APDS_LUX_MAX` (≈ 205) and logs `(saturated)`. At 64x gain, bright daylight sits at that ceiling — lower `APDS_AGAIN_REG` (0x03 → 0x01/0x00) for more high-light range at the cost of low-light sensitivity. It is optional: if APDS init or a read fails, `lux_valid` is false and temperature/humidity telemetry still flows without a `lux` field.

## Board Notes

- **esp32s3-1** — NULA ESP32-S3 Soldered. Pinout/datasheets in `esp32s3-1/datasheets/`. Confirm SHTC3 and RGB LED wiring against the board before changing Kconfig defaults.
- **esp32s3-2** — Espressif ESP32-S3-DevKitC-1. Silkscreen marks the WS2812 as "RGB @ IO38" (`LED_RGB_GPIO` default 38; some revisions route it to GPIO48). ESP32-S3-DevKitC-1 exposes GPIO8/9 on header J1 for the SHTC3 bus.

Both boards run the same firmware; the only intended divergence is the default `LED_RGB_GPIO` in each `Kconfig.projbuild`. If you introduce a different sensor on one board, keep the MQTT/provisioning architecture unchanged unless the user asks otherwise, and decide whether the change should also land in the other project.

## Build And Flash

From the project directory:

```bash
source /home/luka/.espressif/v6.0.1/esp-idf/export.sh
idf.py build
idf.py flash monitor
```

If ESP-IDF reports a Python path/cache mismatch:

```bash
idf.py fullclean
idf.py build
```

Build output names match the project folder:
- `esp32s3-1/build/esp32s3-1.bin`
- `esp32s3-2/build/esp32s3-2.bin`

## Menuconfig Checklist Per Device

Verify the following before flashing a fresh device. All keys live under "Example Configuration" plus the standard "Example Connection Configuration".

Common (both projects):
- Wi-Fi SSID and password (Example Connection Configuration).
- `THINGSBOARD_MQTT_BROKER_URI`.
- `TB_PROVISION_KEY` — ThingsBoard provisioning device key.
- `TB_PROVISION_SECRET` — ThingsBoard provisioning device secret.
- `THINGSBOARD_TELEMETRY_TOPIC` (rarely changed).
- `DEVICE_MODEL` — short hardware ID reported as a client attribute (default `ESP32-S3`; e.g. `ESP32-S3-NULA`, `ESP32-S3-DevKitC`).
- `SHTC3_SAMPLE_PERIOD_SEC` — default telemetry interval (5–3600 s; default 10).
- `SHTC3_I2C_SDA_GPIO`, `SHTC3_I2C_SCL_GPIO` — SHTC3 (and APDS-9960) I2C bus pins (defaults 8/9).
- `LED_RGB_GPIO` — on-board WS2812 RGB LED pin. **This default differs per board** (e.g. 38 on the DevKitC-1) and is the only intended difference between the two projects.
- `LED_RGB_BRIGHTNESS` — master brightness 1–255 (default 40; the WS2812 is very bright at full scale).

Operational metadata (`greenhouse_id`, `sensor_position`, `crop`, `location`) and alarm thresholds (`temperatureHighThreshold`, `humidityThresholdLow`, `humidityThresholdHigh`) are not configured in firmware; set them server-side in ThingsBoard as shared/server attributes.

For iPhone hotspot testing, ESP32 may require 2.4 GHz compatibility mode. On iPhone, enable Personal Hotspot and Maximize Compatibility if connection fails.

## Coding Guidelines

- Prefer the existing ESP-IDF style and current project structure.
- Keep sensor acquisition in its own FreeRTOS task; keep MQTT/network handling in its own task; keep the LED in its own task. The SHTC3 task (producer) and MQTT task (consumer) hand off via the existing 1-slot queue (`xQueueOverwrite` from the producer, drop-on-stale on the consumer). The LED task takes no queue — it polls the connection + alarm flags set by `led_rgb_set_wifi_connected()`, `led_rgb_set_tb_connected()`, `led_rgb_set_temp_alarm()` and `led_rgb_set_humidity_alarm()`.
- Don't add managed components when a small local routine suffices. The WS2812 is the accepted exception: it uses `espressif/led_strip`. JSON parsing for ThingsBoard payloads is done with hand-rolled helpers (`json_get_string_after_key`, `json_get_uint_after_key`, `json_get_bool_after_key`, `json_payload_contains`) and JSON building with `snprintf` + a tiny `json_escape_into` — match this style unless the payload genuinely needs cJSON.
- Don't remove working ThingsBoard / SHTC3 / APDS-9960 / RGB-LED / provisioning behavior while modifying unrelated code.
- Don't revert user changes unless explicitly asked.
- When changing one project's `main/`, mirror it to the other (the two are identical apart from `Kconfig.projbuild`); ask if a divergence is intended.

## Useful Runtime Signals

Healthy provisioning + telemetry flow:

```text
Connected to example_netif_sta
No token in NVS, starting ThingsBoard provisioning      (only on first boot)
Provisioning MQTT connected
Provisioning request sent, msg_id=..., deviceName=ESP32_AABBCCDDEEFF
Provisioning response: topic=/provision/response payload={...}
Provisioning succeeded and token saved to NVS
APDS-9960 detected, ID=0x... / APDS-9960 on shared I2C bus (SDA=8 SCL=9)
RGB status LED on GPIO38 (brightness 40/255)
MQTT connected to ThingsBoard
ThingsBoard attributes queued, ...
ThingsBoard shared attributes request queued, ...
ThingsBoard telemetry queued, ..., payload={"temperature":...,"humidity":...,"lux":...}
ThingsBoard telemetry published, msg_id=...
led_alarm shared attribute = true        (when a temperature alarm is active)
humidity_alarm shared attribute = true   (when a humidity alarm is active)
status -> NO WIFI (yellow blink) -> NO THINGSBOARD (yellow) -> OK (green)   (typical boot sequence)
status -> ALARM temperature (red) / ALARM humidity (blue) / ALARM temp+humidity (purple)
ALS C=1025 R=502 G=333 B=303 -> lux~205.0 (saturated)   (very bright light pins the sensor)
```

Diagnosis hints:
- Hang before "MQTT connected to ThingsBoard": Wi-Fi credentials, hotspot compatibility, or AP reachability. Not a ThingsBoard problem.
- `APDS-9960 init failed; lux telemetry disabled`: light sensor absent or miswired. Temperature/humidity still publish without a `lux` field — not fatal.
- LED never changes color on a real over-temperature / over-humidity: check the **server side** (Device Profile alarms + the rule chains that set `led_alarm` / `humidity_alarm`), not the firmware — the device only mirrors those two shared attributes.
- LED stuck **blinking yellow** = no Wi-Fi (SSID/password/AP reachability); **solid yellow** = Wi-Fi up but ThingsBoard not connected (broker URI/token/provisioning, or simply mid-provisioning). The green/red/blue/purple display only appears once the telemetry MQTT connects.
- `lux` pinned at ~205 with `(saturated)` in the log: the scene is brighter than the sensor's range at the current gain (normal under a flashlight or direct daylight) — not a fault. Lower `APDS_AGAIN_REG` for more high-light range, or treat ~205 as "max".
- Repeated `MQTT connection refused`: bad/expired token. After 3 in a row, the firmware will wipe NVS and re-provision automatically; otherwise check `TB_PROVISION_KEY`/`SECRET` and that the device profile in ThingsBoard accepts provisioning.
- `Provisioning rejected by server (status=...)`: provisioning key/secret mismatch or device-profile policy rejection — verify in the ThingsBoard UI.
