# CLAUDE.md

Shared instructions for Codex/Claude agents working anywhere under `/home/luka/repo/iot-projekt`.

> This file and `AGENTS.md` are kept identical. Edit one and mirror the change.

## Project Context

This repository contains ESP-IDF firmware projects for a smart agriculture / greenhouse system that reports sensor telemetry to ThingsBoard over MQTT. Each device auto-provisions with ThingsBoard on first boot, persists the assigned access token in NVS, and reuses it for telemetry afterwards.

Use Croatian for user-facing explanations unless the user asks otherwise. Keep answers practical and concise.

## Repository Layout

- `esp32s3-1/`: NULA ESP32-S3 Soldered board project (SHTC3 on fixed SDA=GPIO8, SCL=GPIO9).
- `esp32s3-2/`: regular Espressif ESP32-S3-DevKitC-1 project (SHTC3 on GPIO pins selected via `menuconfig`).
- `instructions.md`: original Croatian brief that drove the provisioning implementation. Treat as historical context, not a spec.

Each subfolder is an independent ESP-IDF project. Run ESP-IDF commands from the specific project directory you are modifying.

## Source Tree (both projects, identical except where noted)

`main/`:
- `app_main.c` — creates a 1-slot sample queue and spawns the two tasks.
- `iot_sensors.c/.h` — SHTC3 driver and `vTaskShtc3`. Exposes `iot_sensors_set_sample_period(seconds)`. In `esp32s3-1` the I2C pins are hard-coded (GPIO8/9); in `esp32s3-2` they come from Kconfig (`CONFIG_SHTC3_I2C_SDA_GPIO`, `CONFIG_SHTC3_I2C_SCL_GPIO`).
- `mqtt_thingsboard.c/.h` — Wi-Fi up, NVS init, token acquisition, MQTT client, telemetry/attribute/RPC handling. Entry point `vTaskMqtt`.
- `tb_provision.c/.h` — ThingsBoard device provisioning, NVS persistence. Public API: `tb_provision_get_token(buf, size)` and `tb_provision_clear_token()`.
- `Kconfig.projbuild` — menuconfig options (see Menuconfig Checklist).
- `mosquitto.org.crt` — historical artifact; TLS verification uses `esp_crt_bundle_attach` (ESP-IDF CA bundle), not this file.

Apart from the two files above (`iot_sensors.c`, `Kconfig.projbuild`), the `main/` contents of the two projects are byte-for-byte equal. Keep them in sync unless the user explicitly wants them to diverge.

## ThingsBoard / MQTT Architecture

- Framework: ESP-IDF v6.0.1.
- MQTT backend: ThingsBoard, one ESP32 = one ThingsBoard device.
- Default broker URI in Kconfig is `mqtt://demo.thingsboard.io:1883`; override in menuconfig per device or environment.
- Telemetry topic: `CONFIG_THINGSBOARD_TELEMETRY_TOPIC` (default `v1/devices/me/telemetry`).
- MQTT username on the telemetry connection is the ThingsBoard access token. Password is empty.
- Telemetry payload currently published:
  ```json
  {"temperature":23.04,"humidity":42.91}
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

- **Telemetry**: live measurements (currently `temperature`, `humidity`). Published to the configured telemetry topic.
- **Client attributes** (published to `v1/devices/me/attributes` on each connect): hardware/runtime identity — `device_model`, `mac_address`, `wifi_ssid`, `sensor_type` (currently hard-coded `SHTC3`), `firmware` (IDF version).
- **Shared attributes** (server → device, requested on connect via `v1/devices/me/attributes/request/1` with `sharedKeys=telemetry_interval_s`): operational metadata such as `greenhouse_id`, `sensor_position`, `crop`, `location`, plus runtime knobs like `telemetry_interval_s`. Operational metadata is managed in ThingsBoard, not in firmware Kconfig.

The MQTT client subscribes to:
- `v1/devices/me/rpc/request/+` — RPC requests (responds on `v1/devices/me/rpc/response/<id>`).
- `v1/devices/me/attributes` — push of shared attributes.
- `v1/devices/me/attributes/response/+` — response to the initial shared-attribute fetch.

Supported RPC methods:
- `getTelemetryInterval` — returns current sample period.
- `setTelemetryInterval` — updates the SHTC3 sample period (accepts the value either at top-level key `telemetry_interval_s` or under `params`). Bounded to `[5, 3600]` seconds.

## esp32s3-1 Notes

- Board: NULA ESP32-S3 Soldered. Pinout/datasheets in `esp32s3-1/datasheets/`.
- SHTC3 wired to fixed I2C pins (SDA=GPIO8, SCL=GPIO9). Do not change unless the user says the wiring changed.
- SHTC3 cycle: wake → 20 ms delay → measure → read 6 bytes → CRC8 (poly 0x31, init 0xFF) on both halves → sleep. On `ESP_ERR_INVALID_RESPONSE`, retries once after 20 ms.

## esp32s3-2 Notes

- Board: Espressif ESP32-S3-DevKitC-1.
- Same firmware as `esp32s3-1`, but I2C pins are picked from Kconfig (`CONFIG_SHTC3_I2C_SDA_GPIO`, `CONFIG_SHTC3_I2C_SCL_GPIO`; defaults 8/9). Confirm the actual wiring on the DevKitC before changing defaults.
- If a different sensor is introduced here, expect divergence in `iot_sensors.*` and possibly the telemetry payload, but keep the MQTT/provisioning architecture unchanged unless the user asks otherwise.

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
- `DEVICE_MODEL` — short hardware ID reported as a client attribute (e.g. `ESP32-S3-NULA`, `ESP32-S3-DevKitC`).
- `SHTC3_SAMPLE_PERIOD_SEC` — default telemetry interval (5–3600 s).

`esp32s3-2` only:
- `SHTC3_I2C_SDA_GPIO`, `SHTC3_I2C_SCL_GPIO`.

Operational metadata (`greenhouse_id`, `sensor_position`, `crop`, `location`) is not configured in firmware; set it server-side in ThingsBoard as a shared attribute.

For iPhone hotspot testing, ESP32 may require 2.4 GHz compatibility mode. On iPhone, enable Personal Hotspot and Maximize Compatibility if connection fails.

## Coding Guidelines

- Prefer the existing ESP-IDF style and current project structure.
- Keep sensor acquisition in its own FreeRTOS task; keep MQTT/network handling in its own task; hand off via the existing 1-slot queue (`xQueueOverwrite` from the producer, drop-on-stale on the consumer).
- Don't add managed components when a small local routine suffices. JSON parsing for ThingsBoard payloads is currently done with hand-rolled helpers (`json_get_string_after_key`, `json_get_uint_after_key`, `json_payload_contains`) and JSON building with `snprintf` + a tiny `json_escape_into` — match this style unless the payload genuinely needs cJSON.
- Don't remove working ThingsBoard / SHTC3 / provisioning behavior while modifying unrelated code.
- Don't revert user changes unless explicitly asked.
- When changing one project's `main/`, decide whether the change should also land in the other project to keep them in sync, and ask if unclear.

## Useful Runtime Signals

Healthy provisioning + telemetry flow:

```text
Connected to example_netif_sta
No token in NVS, starting ThingsBoard provisioning      (only on first boot)
Provisioning MQTT connected
Provisioning request sent, msg_id=..., deviceName=ESP32_AABBCCDDEEFF
Provisioning response: topic=/provision/response payload={...}
Provisioning succeeded and token saved to NVS
MQTT connected to ThingsBoard
ThingsBoard attributes queued, ...
ThingsBoard telemetry queued, ..., payload={"temperature":...,"humidity":...}
ThingsBoard telemetry published, msg_id=...
```

Diagnosis hints:
- Hang before "MQTT connected to ThingsBoard": Wi-Fi credentials, hotspot compatibility, or AP reachability. Not a ThingsBoard problem.
- Repeated `MQTT connection refused`: bad/expired token. After 3 in a row, the firmware will wipe NVS and re-provision automatically; otherwise check `TB_PROVISION_KEY`/`SECRET` and that the device profile in ThingsBoard accepts provisioning.
- `Provisioning rejected by server (status=...)`: provisioning key/secret mismatch or device-profile policy rejection — verify in the ThingsBoard UI.
