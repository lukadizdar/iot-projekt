#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "mqtt_client.h"
#include "nvs_flash.h"
#include "protocol_examples_common.h"
#include "sdkconfig.h"

#include "iot_sensors.h"
#include "led_rgb.h"
#include "mqtt_thingsboard.h"
#include "tb_provision.h"

static const char *TAG = "thingsboard";

#define TB_ACCESS_TOKEN_BUF_LEN 64
#define TB_MQTT_AUTH_FAILURE_THRESHOLD 3

static esp_mqtt_client_handle_t s_mqtt_client;
static volatile bool s_mqtt_connected;
static volatile uint32_t s_current_sample_period_sec = CONFIG_SHTC3_SAMPLE_PERIOD_SEC;
static char s_access_token[TB_ACCESS_TOKEN_BUF_LEN];
static volatile uint32_t s_consecutive_auth_failures;
static volatile bool s_need_reprovision;

#define THINGSBOARD_ATTRIBUTES_TOPIC "v1/devices/me/attributes"
#define THINGSBOARD_RPC_REQUEST_TOPIC "v1/devices/me/rpc/request/+"
#define THINGSBOARD_RPC_REQUEST_TOPIC_PREFIX "v1/devices/me/rpc/request/"
#define THINGSBOARD_RPC_RESPONSE_TOPIC_PREFIX "v1/devices/me/rpc/response/"
#define THINGSBOARD_SHARED_ATTRIBUTES_RESPONSE_TOPIC "v1/devices/me/attributes/response/+"
#define THINGSBOARD_SHARED_ATTRIBUTES_REQUEST_TOPIC "v1/devices/me/attributes/request/1"

static void mqtt_publish_device_attributes(void)
{
    uint8_t mac[6] = {0};
    esp_efuse_mac_get_default(mac);
    char mac_str[18];
    snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    char ssid[33] = "unknown";
    wifi_ap_record_t ap_info = {0};
    if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
        size_t ssid_len = strnlen((const char *)ap_info.ssid, sizeof(ap_info.ssid));
        if (ssid_len >= sizeof(ssid)) {
            ssid_len = sizeof(ssid) - 1;
        }
        memcpy(ssid, ap_info.ssid, ssid_len);
        ssid[ssid_len] = '\0';
    }

    char payload[256];
    int len = snprintf(payload, sizeof(payload),
                       "{\"device_model\":\"%s\","
                       "\"mac_address\":\"%s\","
                       "\"wifi_ssid\":\"%s\","
                       "\"sensor_type\":\"SHTC3\","
                       "\"firmware\":\"%s\"}",
                       CONFIG_DEVICE_MODEL,
                       mac_str,
                       ssid,
                       esp_get_idf_version());
    if (len < 0 || len >= sizeof(payload)) {
        ESP_LOGW(TAG, "Device attributes payload formatting failed");
        return;
    }

    int msg_id = esp_mqtt_client_publish(s_mqtt_client, THINGSBOARD_ATTRIBUTES_TOPIC,
                                         payload, len, 1, 0);
    ESP_LOGI(TAG, "ThingsBoard attributes queued, msg_id=%d, payload=%s", msg_id, payload);
}

static void mqtt_request_shared_attributes(void)
{
    const char *payload = "{\"sharedKeys\":\"telemetry_interval_s,led_alarm,humidity_alarm\"}";
    int msg_id = esp_mqtt_client_publish(s_mqtt_client, THINGSBOARD_SHARED_ATTRIBUTES_REQUEST_TOPIC,
                                         payload, 0, 1, 0);
    ESP_LOGI(TAG, "ThingsBoard shared attributes request queued, msg_id=%d", msg_id);
}

static bool mqtt_topic_equals(const esp_mqtt_event_handle_t event, const char *topic)
{
    size_t len = strlen(topic);
    return event->topic_len == len && strncmp(event->topic, topic, len) == 0;
}

static bool mqtt_topic_starts_with(const esp_mqtt_event_handle_t event, const char *prefix)
{
    size_t len = strlen(prefix);
    return event->topic_len >= len && strncmp(event->topic, prefix, len) == 0;
}

static bool thingsboard_set_sample_period(uint32_t seconds)
{
    if (!iot_sensors_set_sample_period(seconds)) {
        return false;
    }

    s_current_sample_period_sec = seconds;
    return true;
}

static bool json_payload_contains(const char *payload, int payload_len, const char *needle)
{
    size_t needle_len = strlen(needle);
    if (payload_len < needle_len) {
        return false;
    }

    for (int i = 0; i <= payload_len - (int)needle_len; i++) {
        if (strncmp(&payload[i], needle, needle_len) == 0) {
            return true;
        }
    }

    return false;
}

static bool json_get_uint_after_key(const char *payload, int payload_len, const char *key, uint32_t *value)
{
    size_t key_len = strlen(key);
    if (payload_len < key_len) {
        return false;
    }

    for (int i = 0; i <= payload_len - (int)key_len; i++) {
        if (strncmp(&payload[i], key, key_len) != 0) {
            continue;
        }

        int pos = i + key_len;
        while (pos < payload_len && payload[pos] != ':') {
            pos++;
        }
        if (pos >= payload_len) {
            return false;
        }
        pos++;

        while (pos < payload_len && (payload[pos] == ' ' || payload[pos] == '\t' || payload[pos] == '"')) {
            pos++;
        }

        uint32_t parsed = 0;
        bool have_digit = false;
        while (pos < payload_len && payload[pos] >= '0' && payload[pos] <= '9') {
            have_digit = true;
            parsed = (parsed * 10U) + (uint32_t)(payload[pos] - '0');
            pos++;
        }

        if (!have_digit) {
            return false;
        }

        *value = parsed;
        return true;
    }

    return false;
}

static bool json_get_bool_after_key(const char *payload, int payload_len, const char *key, bool *value)
{
    size_t key_len = strlen(key);
    if (payload_len < (int)key_len) {
        return false;
    }

    for (int i = 0; i <= payload_len - (int)key_len; i++) {
        if (strncmp(&payload[i], key, key_len) != 0) {
            continue;
        }

        int pos = i + key_len;
        while (pos < payload_len && payload[pos] != ':') {
            pos++;
        }
        if (pos >= payload_len) {
            return false;
        }
        pos++;

        while (pos < payload_len && (payload[pos] == ' ' || payload[pos] == '\t' || payload[pos] == '"')) {
            pos++;
        }

        if (pos + 4 <= payload_len && strncmp(&payload[pos], "true", 4) == 0) {
            *value = true;
            return true;
        }
        if (pos + 5 <= payload_len && strncmp(&payload[pos], "false", 5) == 0) {
            *value = false;
            return true;
        }
        if (pos < payload_len && (payload[pos] == '0' || payload[pos] == '1')) {
            *value = (payload[pos] == '1');
            return true;
        }

        return false;
    }

    return false;
}

static void mqtt_publish_rpc_response(const char *request_id, int request_id_len, bool success, uint32_t interval_s)
{
    char topic[96];
    char payload[96];

    int topic_len = snprintf(topic, sizeof(topic), "%s%.*s",
                             THINGSBOARD_RPC_RESPONSE_TOPIC_PREFIX, request_id_len, request_id);
    int payload_len = snprintf(payload, sizeof(payload),
                               "{\"success\":%s,\"telemetry_interval_s\":%" PRIu32 "}",
                               success ? "true" : "false", interval_s);

    if (topic_len < 0 || topic_len >= sizeof(topic) ||
        payload_len < 0 || payload_len >= sizeof(payload)) {
        ESP_LOGW(TAG, "RPC response formatting failed");
        return;
    }

    int msg_id = esp_mqtt_client_publish(s_mqtt_client, topic, payload, payload_len, 1, 0);
    ESP_LOGI(TAG, "ThingsBoard RPC response queued, msg_id=%d, topic=%s, payload=%s",
             msg_id, topic, payload);
}

static void mqtt_handle_rpc_request(const esp_mqtt_event_handle_t event, const char *payload)
{
    const char *request_id = event->topic + strlen(THINGSBOARD_RPC_REQUEST_TOPIC_PREFIX);
    int request_id_len = event->topic_len - (int)strlen(THINGSBOARD_RPC_REQUEST_TOPIC_PREFIX);
    bool success = false;

    if (json_payload_contains(payload, event->data_len, "setTelemetryInterval")) {
        uint32_t seconds = 0;
        if (json_get_uint_after_key(payload, event->data_len, "\"telemetry_interval_s\"", &seconds) ||
            json_get_uint_after_key(payload, event->data_len, "\"params\"", &seconds)) {
            success = thingsboard_set_sample_period(seconds);
        }
    } else if (json_payload_contains(payload, event->data_len, "getTelemetryInterval")) {
        success = true;
    } else {
        ESP_LOGW(TAG, "Unsupported RPC payload: %.*s", event->data_len, payload);
    }

    mqtt_publish_rpc_response(request_id, request_id_len, success, s_current_sample_period_sec);
}

static void mqtt_handle_attribute_payload(const esp_mqtt_event_handle_t event, const char *payload)
{
    bool handled = false;

    uint32_t seconds = 0;
    if (json_get_uint_after_key(payload, event->data_len, "\"telemetry_interval_s\"", &seconds)) {
        (void)thingsboard_set_sample_period(seconds);
        handled = true;
    }

    bool alarm = false;
    if (json_get_bool_after_key(payload, event->data_len, "\"led_alarm\"", &alarm)) {
        led_rgb_set_temp_alarm(alarm);
        ESP_LOGI(TAG, "led_alarm shared attribute = %s", alarm ? "true" : "false");
        handled = true;
    }

    bool humidity_alarm = false;
    if (json_get_bool_after_key(payload, event->data_len, "\"humidity_alarm\"", &humidity_alarm)) {
        led_rgb_set_humidity_alarm(humidity_alarm);
        ESP_LOGI(TAG, "humidity_alarm shared attribute = %s", humidity_alarm ? "true" : "false");
        handled = true;
    }

    if (!handled) {
        ESP_LOGI(TAG, "ThingsBoard attributes received: %.*s", event->data_len, payload);
    }
}

// Tracks Wi-Fi link state for the status LED: blinking yellow until we have an
// IP, solid yellow once associated (until ThingsBoard connects). example_connect
// registers its own handlers; these coexist on the default event loop.
static void wifi_status_event_handler(void *handler_args, esp_event_base_t base,
                                      int32_t event_id, void *event_data)
{
    (void)handler_args;
    (void)event_data;
    if (base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        led_rgb_set_wifi_connected(true);
    } else if (base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        led_rgb_set_wifi_connected(false);
        led_rgb_set_tb_connected(false);
    }
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    ESP_LOGD(TAG, "Event dispatched from event loop base=%s, event_id=%" PRIi32, base, event_id);
    esp_mqtt_event_handle_t event = event_data;
    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED:
        s_mqtt_connected = true;
        s_consecutive_auth_failures = 0;
        led_rgb_set_tb_connected(true);
        ESP_LOGI(TAG, "MQTT connected to ThingsBoard");
        esp_mqtt_client_subscribe(s_mqtt_client, THINGSBOARD_RPC_REQUEST_TOPIC, 1);
        esp_mqtt_client_subscribe(s_mqtt_client, THINGSBOARD_ATTRIBUTES_TOPIC, 1);
        esp_mqtt_client_subscribe(s_mqtt_client, THINGSBOARD_SHARED_ATTRIBUTES_RESPONSE_TOPIC, 1);
        mqtt_publish_device_attributes();
        mqtt_request_shared_attributes();
        break;
    case MQTT_EVENT_DISCONNECTED:
        s_mqtt_connected = false;
        led_rgb_set_tb_connected(false);
        ESP_LOGI(TAG, "MQTT disconnected");
        break;
    case MQTT_EVENT_SUBSCRIBED:
        ESP_LOGI(TAG, "ThingsBoard subscription confirmed, msg_id=%d", event->msg_id);
        break;
    case MQTT_EVENT_PUBLISHED:
        ESP_LOGI(TAG, "ThingsBoard telemetry published, msg_id=%d", event->msg_id);
        break;
    case MQTT_EVENT_DATA:
        if (mqtt_topic_starts_with(event, THINGSBOARD_RPC_REQUEST_TOPIC_PREFIX)) {
            ESP_LOGI(TAG, "ThingsBoard RPC request: topic=%.*s, payload=%.*s",
                     event->topic_len, event->topic, event->data_len, event->data);
            mqtt_handle_rpc_request(event, event->data);
        } else if (mqtt_topic_equals(event, THINGSBOARD_ATTRIBUTES_TOPIC) ||
                   mqtt_topic_starts_with(event, "v1/devices/me/attributes/response/")) {
            mqtt_handle_attribute_payload(event, event->data);
        } else {
            ESP_LOGI(TAG, "ThingsBoard message: topic=%.*s, payload=%.*s",
                     event->topic_len, event->topic, event->data_len, event->data);
        }
        break;
    case MQTT_EVENT_ERROR:
        if (event->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
            ESP_LOGW(TAG, "MQTT transport error: esp_tls=0x%x, tls_stack=0x%x, errno=%d (%s)",
                     event->error_handle->esp_tls_last_esp_err,
                     event->error_handle->esp_tls_stack_err,
                     event->error_handle->esp_transport_sock_errno,
                     strerror(event->error_handle->esp_transport_sock_errno));
        } else if (event->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
            s_consecutive_auth_failures++;
            ESP_LOGW(TAG, "MQTT connection refused (%" PRIu32 "/%d): code=0x%x",
                     s_consecutive_auth_failures, TB_MQTT_AUTH_FAILURE_THRESHOLD,
                     event->error_handle->connect_return_code);
            if (s_consecutive_auth_failures >= TB_MQTT_AUTH_FAILURE_THRESHOLD) {
                ESP_LOGW(TAG, "Auth failure threshold reached; triggering token re-provisioning");
                s_need_reprovision = true;
            }
        } else {
            ESP_LOGW(TAG, "MQTT error type: 0x%x", event->error_handle->error_type);
        }
        break;
    default:
        ESP_LOGD(TAG, "MQTT event id:%d", event->event_id);
        break;
    }
}

static void mqtt_app_start(const char *access_token)
{
    const esp_mqtt_client_config_t mqtt_cfg = {
        .broker = {
            .address.uri = CONFIG_THINGSBOARD_MQTT_BROKER_URI,
            .verification.crt_bundle_attach = esp_crt_bundle_attach,
        },
        .credentials = {
            .username = access_token,
        },
    };

    s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    esp_mqtt_client_register_event(s_mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(s_mqtt_client);
}

static void mqtt_publish_sample(const iot_sensor_sample_t *sample)
{
    char payload[96];
    int len;
    if (sample->lux_valid) {
        len = snprintf(payload, sizeof(payload),
                       "{\"temperature\":%.2f,\"humidity\":%.2f,\"lux\":%.2f}",
                       sample->temperature, sample->humidity, sample->lux);
    } else {
        len = snprintf(payload, sizeof(payload),
                       "{\"temperature\":%.2f,\"humidity\":%.2f}",
                       sample->temperature, sample->humidity);
    }
    if (len < 0 || len >= sizeof(payload)) {
        ESP_LOGW(TAG, "Telemetry payload formatting failed");
        return;
    }

    int msg_id = esp_mqtt_client_publish(s_mqtt_client, CONFIG_THINGSBOARD_TELEMETRY_TOPIC,
                                         payload, len, 1, 0);
    ESP_LOGI(TAG, "ThingsBoard telemetry queued, msg_id=%d, payload=%s", msg_id, payload);
}

void vTaskMqtt(void *pvParameters)
{
    QueueHandle_t sample_queue = (QueueHandle_t)pvParameters;

    ESP_LOGI(TAG, "[APP] Startup..");
    ESP_LOGI(TAG, "[APP] Free memory: %" PRIu32 " bytes", esp_get_free_heap_size());
    ESP_LOGI(TAG, "[APP] IDF version: %s", esp_get_idf_version());

    esp_log_level_set("*", ESP_LOG_INFO);

    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                               &wifi_status_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED,
                                               &wifi_status_event_handler, NULL));

    esp_err_t err = example_connect();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Network connection failed. Check Wi-Fi SSID/password in menuconfig.");
        vTaskDelete(NULL);
    }
    led_rgb_set_wifi_connected(true);

    err = tb_provision_get_token(s_access_token, sizeof(s_access_token));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to obtain ThingsBoard access token: %s", esp_err_to_name(err));
        vTaskDelete(NULL);
    }

    mqtt_app_start(s_access_token);

    iot_sensor_sample_t latest_sample = {0};
    bool have_latest_sample = false;

    while (true) {
        if (s_need_reprovision) {
            ESP_LOGW(TAG, "Re-provisioning: tearing down MQTT client");
            esp_mqtt_client_stop(s_mqtt_client);
            esp_mqtt_client_destroy(s_mqtt_client);
            s_mqtt_client = NULL;
            s_mqtt_connected = false;
            led_rgb_set_tb_connected(false);

            esp_err_t clr_err = tb_provision_clear_token();
            if (clr_err != ESP_OK) {
                ESP_LOGW(TAG, "Failed to clear NVS token: %s", esp_err_to_name(clr_err));
            }
            memset(s_access_token, 0, sizeof(s_access_token));

            esp_err_t prov_err = tb_provision_get_token(s_access_token, sizeof(s_access_token));
            if (prov_err != ESP_OK) {
                ESP_LOGE(TAG, "Re-provisioning failed: %s, retrying in 10s",
                         esp_err_to_name(prov_err));
                vTaskDelay(pdMS_TO_TICKS(10000));
                continue;
            }

            s_consecutive_auth_failures = 0;
            s_need_reprovision = false;
            have_latest_sample = false;
            mqtt_app_start(s_access_token);
            continue;
        }

        if (xQueueReceive(sample_queue, &latest_sample, pdMS_TO_TICKS(1000)) == pdTRUE) {
            have_latest_sample = true;
        }

        if (s_mqtt_connected && have_latest_sample) {
            mqtt_publish_sample(&latest_sample);
            have_latest_sample = false;
        }
    }
}
