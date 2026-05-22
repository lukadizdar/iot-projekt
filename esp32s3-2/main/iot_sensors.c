#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "iot_sensors.h"

static const char *SHTC3_TAG = "shtc3";
static volatile uint32_t s_shtc3_sample_period_ms = CONFIG_SHTC3_SAMPLE_PERIOD_SEC * 1000U;

#define SHTC3_I2C_PORT I2C_NUM_0
#define SHTC3_I2C_SDA_PIN ((gpio_num_t)CONFIG_SHTC3_I2C_SDA_GPIO)
#define SHTC3_I2C_SCL_PIN ((gpio_num_t)CONFIG_SHTC3_I2C_SCL_GPIO)
#define SHTC3_I2C_FREQ_HZ 100000
#define SHTC3_I2C_TIMEOUT_MS 1000
#define SHTC3_ADDR 0x70
#define SHTC3_WAKEUP_DELAY_MS 20
#define SHTC3_READ_RETRY_DELAY_MS 20

#define SHTC3_CMD_WAKEUP 0x3517
#define SHTC3_CMD_MEASURE_NORMAL_STRETCH 0x7CA2
#define SHTC3_CMD_SLEEP 0xB098

#define SHTC3_MIN_SAMPLE_PERIOD_SEC 5
#define SHTC3_MAX_SAMPLE_PERIOD_SEC 3600

bool iot_sensors_set_sample_period(uint32_t seconds)
{
    if (seconds < SHTC3_MIN_SAMPLE_PERIOD_SEC || seconds > SHTC3_MAX_SAMPLE_PERIOD_SEC) {
        ESP_LOGW(SHTC3_TAG, "Rejected telemetry interval %" PRIu32 " s", seconds);
        return false;
    }

    s_shtc3_sample_period_ms = seconds * 1000U;
    ESP_LOGI(SHTC3_TAG, "Telemetry interval set to %" PRIu32 " s", seconds);
    return true;
}

static uint8_t shtc3_crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0xFF;

    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 0x80) ? (crc << 1) ^ 0x31 : (crc << 1);
        }
    }

    return crc;
}

static esp_err_t shtc3_write_cmd(i2c_master_dev_handle_t dev_handle, uint16_t cmd)
{
    uint8_t data[2] = {
        (uint8_t)(cmd >> 8),
        (uint8_t)(cmd & 0xFF),
    };

    return i2c_master_transmit(dev_handle, data, sizeof(data), SHTC3_I2C_TIMEOUT_MS);
}

static esp_err_t shtc3_wakeup(i2c_master_dev_handle_t dev_handle)
{
    esp_err_t err = shtc3_write_cmd(dev_handle, SHTC3_CMD_WAKEUP);
    if (err != ESP_OK && err != ESP_ERR_INVALID_RESPONSE) {
        return err;
    }

    vTaskDelay(pdMS_TO_TICKS(SHTC3_WAKEUP_DELAY_MS));
    return ESP_OK;
}

static esp_err_t shtc3_read(i2c_master_dev_handle_t dev_handle, float *temperature, float *humidity)
{
    uint8_t data[6] = {0};
    esp_err_t err = shtc3_wakeup(dev_handle);
    if (err != ESP_OK) {
        return err;
    }

    err = shtc3_write_cmd(dev_handle, SHTC3_CMD_MEASURE_NORMAL_STRETCH);
    if (err != ESP_OK) {
        return err;
    }

    err = i2c_master_receive(dev_handle, data, sizeof(data), SHTC3_I2C_TIMEOUT_MS);
    if (err != ESP_OK) {
        return err;
    }

    if (shtc3_crc8(&data[0], 2) != data[2] || shtc3_crc8(&data[3], 2) != data[5]) {
        (void)shtc3_write_cmd(dev_handle, SHTC3_CMD_SLEEP);
        return ESP_ERR_INVALID_CRC;
    }

    uint16_t raw_temp = ((uint16_t)data[0] << 8) | data[1];
    uint16_t raw_hum = ((uint16_t)data[3] << 8) | data[4];

    *temperature = -45.0f + 175.0f * ((float)raw_temp / 65535.0f);
    *humidity = 100.0f * ((float)raw_hum / 65535.0f);

    err = shtc3_write_cmd(dev_handle, SHTC3_CMD_SLEEP);
    if (err != ESP_OK) {
        ESP_LOGW(SHTC3_TAG, "Failed to put sensor to sleep: %s", esp_err_to_name(err));
    }

    return ESP_OK;
}

static esp_err_t shtc3_read_with_retry(i2c_master_dev_handle_t dev_handle, float *temperature, float *humidity)
{
    esp_err_t err = shtc3_read(dev_handle, temperature, humidity);
    if (err != ESP_ERR_INVALID_RESPONSE) {
        return err;
    }

    vTaskDelay(pdMS_TO_TICKS(SHTC3_READ_RETRY_DELAY_MS));
    return shtc3_read(dev_handle, temperature, humidity);
}

static esp_err_t shtc3_i2c_init(i2c_master_bus_handle_t *bus_handle, i2c_master_dev_handle_t *dev_handle)
{
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = SHTC3_I2C_PORT,
        .sda_io_num = SHTC3_I2C_SDA_PIN,
        .scl_io_num = SHTC3_I2C_SCL_PIN,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    const i2c_device_config_t dev_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SHTC3_ADDR,
        .scl_speed_hz = SHTC3_I2C_FREQ_HZ,
        .scl_wait_us = SHTC3_I2C_TIMEOUT_MS * 1000,
    };

    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_config, bus_handle), SHTC3_TAG, "I2C bus init failed");
    return i2c_master_bus_add_device(*bus_handle, &dev_config, dev_handle);
}

void vTaskShtc3(void *pvParameters)
{
    QueueHandle_t sample_queue = (QueueHandle_t)pvParameters;
    i2c_master_bus_handle_t bus_handle = NULL;
    i2c_master_dev_handle_t dev_handle = NULL;
    esp_err_t err = shtc3_i2c_init(&bus_handle, &dev_handle);
    if (err != ESP_OK) {
        ESP_LOGE(SHTC3_TAG, "I2C init failed: %s", esp_err_to_name(err));
        vTaskDelete(NULL);
    }

    ESP_LOGI(SHTC3_TAG, "SHTC3 task started on SDA=%d SCL=%d", SHTC3_I2C_SDA_PIN, SHTC3_I2C_SCL_PIN);

    while (true) {
        float temperature = 0.0f;
        float humidity = 0.0f;

        err = shtc3_read_with_retry(dev_handle, &temperature, &humidity);
        if (err == ESP_OK) {
            const iot_sensor_sample_t sample = {
                .temperature = temperature,
                .humidity = humidity,
            };

            if (sample_queue != NULL) {
                xQueueOverwrite(sample_queue, &sample);
            }

            ESP_LOGI(SHTC3_TAG, "Temperature: %.2f C, Humidity: %.2f %%RH", temperature, humidity);
        } else {
            ESP_LOGW(SHTC3_TAG, "Sensor read failed: %s", esp_err_to_name(err));
        }

        vTaskDelay(pdMS_TO_TICKS(s_shtc3_sample_period_ms));
    }
}
