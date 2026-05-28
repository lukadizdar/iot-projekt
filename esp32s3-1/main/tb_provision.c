#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "mqtt_client.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "tb_provision.h"

static const char *TAG = "tb_provision";

#define TB_NVS_NAMESPACE              "thingsboard"
#define TB_NVS_TOKEN_KEY              "tb_token"

#define TB_PROVISION_REQUEST_TOPIC    "/provision/request"
#define TB_PROVISION_RESPONSE_TOPIC   "/provision/response"
#define TB_PROVISION_USERNAME         "provision"

#define TB_PROVISION_TIMEOUT_MS       30000
#define TB_PROVISION_RETRY_DELAY_MS   10000

#define TB_PROVISION_BIT_SUCCESS      (1 << 0)
#define TB_PROVISION_BIT_FAILURE      (1 << 1)

#define TB_DEVICE_NAME_BUF_LEN        24   /* "ESP32_AABBCCDDEEFF" + slack */
#define TB_REQUEST_PAYLOAD_BUF_LEN    256

typedef struct {
    EventGroupHandle_t event_group;
    char *token_out;
    size_t token_out_size;
} provision_ctx_t;

static esp_err_t nvs_load_token(char *token, size_t token_size)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(TB_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return err;
    }
    size_t required = token_size;
    err = nvs_get_str(handle, TB_NVS_TOKEN_KEY, token, &required);
    nvs_close(handle);
    return err;
}

esp_err_t tb_provision_clear_token(void)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(TB_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_erase_key(handle, TB_NVS_TOKEN_KEY);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    } else if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;
    }
    nvs_close(handle);
    return err;
}

static esp_err_t nvs_save_token(const char *token)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(TB_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(handle, TB_NVS_TOKEN_KEY, token);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

static void build_device_name(char *out, size_t out_size)
{
    uint8_t mac[6] = {0};
    esp_efuse_mac_get_default(mac);
    snprintf(out, out_size, "ESP32_%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

/*
 * Find a quoted string value associated with a "key" in a JSON payload.
 * Looks for the pattern   "<key>" : "<value>"   and copies <value> into out.
 * Returns true on success. Escape sequences inside the value are not
 * decoded — ThingsBoard credentialsValue and status fields do not contain
 * escapable characters.
 */
static bool json_get_string_after_key(const char *payload, int payload_len,
                                      const char *key, char *out, size_t out_size)
{
    if (!payload || !key || !out || out_size == 0) {
        return false;
    }

    size_t key_len = strlen(key);
    if (payload_len < (int)(key_len + 4)) {
        return false;
    }

    for (int i = 0; i + (int)key_len + 2 < payload_len; i++) {
        if (payload[i] != '"' ||
            strncmp(&payload[i + 1], key, key_len) != 0 ||
            payload[i + 1 + key_len] != '"') {
            continue;
        }

        int pos = i + 1 + (int)key_len + 1;
        while (pos < payload_len && (payload[pos] == ' ' || payload[pos] == '\t')) {
            pos++;
        }
        if (pos >= payload_len || payload[pos] != ':') {
            continue;
        }
        pos++;
        while (pos < payload_len && (payload[pos] == ' ' || payload[pos] == '\t')) {
            pos++;
        }
        if (pos >= payload_len || payload[pos] != '"') {
            return false;
        }
        pos++;

        int start = pos;
        while (pos < payload_len && payload[pos] != '"') {
            pos++;
        }
        if (pos >= payload_len) {
            return false;
        }

        int len = pos - start;
        if (len < 0 || (size_t)len >= out_size) {
            return false;
        }
        memcpy(out, &payload[start], len);
        out[len] = '\0';
        return true;
    }

    return false;
}

static int json_escape_into(char *dst, size_t dst_size, const char *src)
{
    size_t pos = 0;
    for (const char *p = src; *p != '\0'; p++) {
        char esc[3] = {0};
        const char *to_copy = esc;
        size_t to_copy_len = 1;
        switch (*p) {
        case '"':  esc[0] = '\\'; esc[1] = '"';  to_copy_len = 2; break;
        case '\\': esc[0] = '\\'; esc[1] = '\\'; to_copy_len = 2; break;
        case '\n': esc[0] = '\\'; esc[1] = 'n';  to_copy_len = 2; break;
        case '\r': esc[0] = '\\'; esc[1] = 'r';  to_copy_len = 2; break;
        case '\t': esc[0] = '\\'; esc[1] = 't';  to_copy_len = 2; break;
        default:   esc[0] = *p;                                   break;
        }
        if (pos + to_copy_len >= dst_size) {
            return -1;
        }
        memcpy(&dst[pos], to_copy, to_copy_len);
        pos += to_copy_len;
    }
    dst[pos] = '\0';
    return (int)pos;
}

static int build_provision_request(char *out, size_t out_size, const char *device_name)
{
    char dn[TB_DEVICE_NAME_BUF_LEN * 2];
    char key[128];
    char secret[128];
    if (json_escape_into(dn, sizeof(dn), device_name) < 0 ||
        json_escape_into(key, sizeof(key), CONFIG_TB_PROVISION_KEY) < 0 ||
        json_escape_into(secret, sizeof(secret), CONFIG_TB_PROVISION_SECRET) < 0) {
        return -1;
    }
    return snprintf(out, out_size,
                    "{\"deviceName\":\"%s\","
                    "\"provisionDeviceKey\":\"%s\","
                    "\"provisionDeviceSecret\":\"%s\"}",
                    dn, key, secret);
}

static void provision_handle_response(provision_ctx_t *ctx, const char *data, int data_len)
{
    char status[32] = {0};
    if (!json_get_string_after_key(data, data_len, "status", status, sizeof(status))) {
        ESP_LOGW(TAG, "Provisioning response has no 'status' field");
        xEventGroupSetBits(ctx->event_group, TB_PROVISION_BIT_FAILURE);
        return;
    }
    if (strcmp(status, "SUCCESS") != 0) {
        ESP_LOGW(TAG, "Provisioning rejected by server (status=%s): %.*s",
                 status, data_len, data);
        xEventGroupSetBits(ctx->event_group, TB_PROVISION_BIT_FAILURE);
        return;
    }

    char creds_type[32] = {0};
    if (json_get_string_after_key(data, data_len, "credentialsType",
                                  creds_type, sizeof(creds_type)) &&
        strcmp(creds_type, "ACCESS_TOKEN") != 0) {
        ESP_LOGW(TAG, "Unsupported credentialsType: %s", creds_type);
        xEventGroupSetBits(ctx->event_group, TB_PROVISION_BIT_FAILURE);
        return;
    }

    if (!json_get_string_after_key(data, data_len, "credentialsValue",
                                   ctx->token_out, ctx->token_out_size)) {
        ESP_LOGW(TAG, "Provisioning response missing credentialsValue");
        xEventGroupSetBits(ctx->event_group, TB_PROVISION_BIT_FAILURE);
        return;
    }

    xEventGroupSetBits(ctx->event_group, TB_PROVISION_BIT_SUCCESS);
}

static void provision_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    provision_ctx_t *ctx = handler_args;
    esp_mqtt_event_handle_t event = event_data;
    esp_mqtt_client_handle_t client = event->client;

    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED: {
        ESP_LOGI(TAG, "Provisioning MQTT connected");
        esp_mqtt_client_subscribe(client, TB_PROVISION_RESPONSE_TOPIC, 1);

        char device_name[TB_DEVICE_NAME_BUF_LEN];
        build_device_name(device_name, sizeof(device_name));

        char payload[TB_REQUEST_PAYLOAD_BUF_LEN];
        int len = build_provision_request(payload, sizeof(payload), device_name);
        if (len < 0 || len >= (int)sizeof(payload)) {
            ESP_LOGE(TAG, "Failed to build provisioning request");
            xEventGroupSetBits(ctx->event_group, TB_PROVISION_BIT_FAILURE);
            break;
        }
        int msg_id = esp_mqtt_client_publish(client, TB_PROVISION_REQUEST_TOPIC,
                                             payload, len, 1, 0);
        ESP_LOGI(TAG, "Provisioning request sent, msg_id=%d, deviceName=%s", msg_id, device_name);
        break;
    }
    case MQTT_EVENT_DATA:
        ESP_LOGI(TAG, "Provisioning response: topic=%.*s payload=%.*s",
                 event->topic_len, event->topic, event->data_len, event->data);
        provision_handle_response(ctx, event->data, event->data_len);
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGW(TAG, "Provisioning MQTT error (type=0x%x)",
                 event->error_handle ? event->error_handle->error_type : 0);
        xEventGroupSetBits(ctx->event_group, TB_PROVISION_BIT_FAILURE);
        break;
    default:
        break;
    }
}

static esp_err_t provision_via_mqtt(char *token, size_t token_size)
{
    provision_ctx_t ctx = {
        .event_group = xEventGroupCreate(),
        .token_out = token,
        .token_out_size = token_size,
    };
    if (!ctx.event_group) {
        return ESP_ERR_NO_MEM;
    }

    const esp_mqtt_client_config_t cfg = {
        .broker = {
            .address.uri = CONFIG_THINGSBOARD_MQTT_BROKER_URI,
        },
        .credentials = {
            .username = TB_PROVISION_USERNAME,
        },
    };
    esp_mqtt_client_handle_t client = esp_mqtt_client_init(&cfg);
    if (!client) {
        vEventGroupDelete(ctx.event_group);
        return ESP_FAIL;
    }
    esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, provision_event_handler, &ctx);
    esp_mqtt_client_start(client);

    EventBits_t bits = xEventGroupWaitBits(ctx.event_group,
                                           TB_PROVISION_BIT_SUCCESS | TB_PROVISION_BIT_FAILURE,
                                           pdFALSE, pdFALSE,
                                           pdMS_TO_TICKS(TB_PROVISION_TIMEOUT_MS));

    esp_mqtt_client_stop(client);
    esp_mqtt_client_destroy(client);
    vEventGroupDelete(ctx.event_group);

    if (bits & TB_PROVISION_BIT_SUCCESS) {
        return ESP_OK;
    }
    if (bits == 0) {
        ESP_LOGW(TAG, "Provisioning timed out after %d ms", TB_PROVISION_TIMEOUT_MS);
        return ESP_ERR_TIMEOUT;
    }
    return ESP_FAIL;
}

esp_err_t tb_provision_get_token(char *token, size_t token_size)
{
    if (!token || token_size < 32) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = nvs_load_token(token, token_size);
    if (err == ESP_OK && strlen(token) > 0) {
        ESP_LOGI(TAG, "Loaded ThingsBoard token from NVS");
        return ESP_OK;
    }
    if (err != ESP_ERR_NVS_NOT_FOUND && err != ESP_OK) {
        ESP_LOGW(TAG, "NVS token load error (%s), falling through to provisioning",
                 esp_err_to_name(err));
    }

    if (strlen(CONFIG_TB_PROVISION_KEY) == 0 || strlen(CONFIG_TB_PROVISION_SECRET) == 0) {
        ESP_LOGE(TAG, "TB_PROVISION_KEY/SECRET are empty; set them in menuconfig");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "No token in NVS, starting ThingsBoard provisioning");
    while (true) {
        err = provision_via_mqtt(token, token_size);
        if (err == ESP_OK) {
            esp_err_t save_err = nvs_save_token(token);
            if (save_err != ESP_OK) {
                ESP_LOGE(TAG, "Failed to persist provisioned token: %s",
                         esp_err_to_name(save_err));
                return save_err;
            }
            ESP_LOGI(TAG, "Provisioning succeeded and token saved to NVS");
            return ESP_OK;
        }
        ESP_LOGW(TAG, "Provisioning attempt failed (%s), retrying in %d ms",
                 esp_err_to_name(err), TB_PROVISION_RETRY_DELAY_MS);
        vTaskDelay(pdMS_TO_TICKS(TB_PROVISION_RETRY_DELAY_MS));
    }
}
