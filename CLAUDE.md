# CLAUDE.md

Shared instructions for Codex agents working anywhere under `/home/luka/repo/iot-projekt`.

## Project Context

This repository contains ESP-IDF firmware projects for a smart agriculture / greenhouse system that reports sensor telemetry to ThingsBoard over MQTT.

Use Croatian for user-facing explanations unless the user asks otherwise. Keep answers practical and concise.

## Repository Layout

- `esp32s3-1/`: NULA ESP32-S3 Soldered board project.
- `esp32s3-2/`: second ESP32-S3 project, initially copied from `esp32s3-1`, intended for a different sensor and a regular Espressif ESP32-S3 board.

Each subfolder is an independent ESP-IDF project. Run ESP-IDF commands from the specific project directory you are modifying.

## Common Architecture

- Framework: ESP-IDF v6.0.1.
- MQTT backend: ThingsBoard.
- MQTT device model: one ESP32 device equals one ThingsBoard device.
- Each ESP32 must use its own ThingsBoard access token.
- Telemetry topic is normally `v1/devices/me/telemetry`.
- MQTT username is the ThingsBoard access token. MQTT password is empty.
- Broker currently used by the project is `mqtt://161.53.133.253:1883` unless the user changes it in `menuconfig`.

Do not combine multiple greenhouse devices under one ThingsBoard token unless the user explicitly asks for a gateway-style design.

## ThingsBoard Data Model

Prefer this split:

- Telemetry: live measurements, for example `temperature`, `humidity`, `soil_moisture`, `light`, `battery`.
- Client/shared attributes: metadata and configuration, for example `greenhouse_id`, `sensor_position`, `crop`, `location`, `sensor_type`, `telemetry_interval_s`.

Existing firmware supports:

- publishing telemetry to ThingsBoard
- publishing client attributes on MQTT connect
- subscribing to RPC requests on `v1/devices/me/rpc/request/+`
- subscribing to attributes on `v1/devices/me/attributes`
- reading shared attribute responses on `v1/devices/me/attributes/response/+`
- RPC method `getTelemetryInterval`
- RPC method `setTelemetryInterval`

## esp32s3-1 Notes

Board:

- NULA ESP32-S3 Soldered board.
- Pinout and datasheets are in `esp32s3-1/datasheets/`.
- SHTC3 I2C pins are SDA GPIO8 and SCL GPIO9.

Sensor:

- SHTC3 temperature/humidity sensor on I2C address `0x70`.
- Sensor flow uses wake, a short wake delay, measure, read, CRC check, then sleep.
- Default telemetry interval is 10 seconds, configurable through `menuconfig` and ThingsBoard RPC/shared attributes.

Current telemetry payload:

```json
{"temperature":23.04,"humidity":42.91}
```

Do not change the NULA pin assumptions in `esp32s3-1` unless the user says the wiring changed.

## esp32s3-2 Notes

Board:

- Intended for a regular Espressif ESP32-S3 board, not the NULA ESP32-S3 Soldered board.
- Do not assume SDA GPIO8 / SCL GPIO9 for this project unless verified from the actual board/wiring.
- Before changing or adding a sensor task, ask for or inspect the board/sensor pinout.

Sensor:

- The sensor type is not finalized yet.
- Expect `sensor task` changes to diverge from `esp32s3-1`.
- Keep the ThingsBoard MQTT/device pattern the same unless the user asks for a different architecture.

## Build And Flash

From the project directory, use:

```bash
source /home/luka/.espressif/v6.0.1/esp-idf/export.sh
idf.py build
idf.py flash monitor
```

If ESP-IDF reports a Python path/cache mismatch, run:

```bash
idf.py fullclean
idf.py build
```

Build output names should match the project folder/project name, for example:

- `esp32s3-1/build/esp32s3-1.bin`
- `esp32s3-2/build/esp32s3-2.bin`

## Menuconfig Checklist Per Device

For every physical ESP32, verify:

- Wi-Fi SSID and password under Example Connection Configuration.
- ThingsBoard broker URI.
- ThingsBoard access token.
- Greenhouse ID.
- Sensor position.
- Crop.
- Location.
- Telemetry interval.

For iPhone hotspot testing, ESP32 may require 2.4 GHz compatibility mode. On iPhone, enable Personal Hotspot and Maximize Compatibility if connection fails.

## Coding Guidelines

- Prefer the existing ESP-IDF style and current project structure.
- Keep sensor acquisition in its own FreeRTOS task.
- Keep MQTT/network handling in its own task.
- Use a queue or another explicit handoff between sensor task and MQTT task.
- Avoid bringing in new managed components unless needed. If a small local parser is sufficient for simple ThingsBoard payloads, prefer keeping the firmware self-contained.
- Do not remove working ThingsBoard/SHTC3 behavior while modifying unrelated code.
- Do not revert user changes unless explicitly asked.

## Useful Runtime Signals

Successful Wi-Fi and ThingsBoard flow should show logs like:

```text
Connected to example_netif_sta
MQTT connected to ThingsBoard
ThingsBoard telemetry queued
ThingsBoard telemetry published
```

If Wi-Fi fails before MQTT starts, it is usually a Wi-Fi credential, hotspot compatibility, or AP reachability problem, not a ThingsBoard problem.
