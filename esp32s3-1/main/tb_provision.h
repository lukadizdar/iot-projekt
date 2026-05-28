#pragma once

#include <stddef.h>

#include "esp_err.h"

/*
 * Resolve a ThingsBoard MQTT access token to use as the MQTT username.
 *
 * Resolution order:
 *   1. Token previously stored in NVS under namespace "thingsboard", key "tb_token".
 *   2. ThingsBoard device provisioning over a temporary MQTT connection,
 *      using CONFIG_TB_PROVISION_KEY / CONFIG_TB_PROVISION_SECRET and a
 *      deviceName derived from the factory MAC address ("ESP32_AABBCCDDEEFF").
 *      A successful provisioning is persisted to NVS for subsequent boots.
 *
 * NVS and the network must be up before calling. Blocks while provisioning,
 * with an internal retry loop on failure.
 */
esp_err_t tb_provision_get_token(char *token, size_t token_size);

/*
 * Erase the persisted ThingsBoard token from NVS so that the next call to
 * tb_provision_get_token() will trigger a fresh provisioning round. Call this
 * after the broker rejects the current token (e.g. the device was deleted
 * server-side).
 */
esp_err_t tb_provision_clear_token(void);
