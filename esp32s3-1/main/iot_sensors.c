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

/* ---- APDS-9960 ambient light (approximate lux) ----
 * Shares the SHTC3 I2C bus (SDA=GPIO8, SCL=GPIO9); the two sensors have distinct
 * addresses (SHTC3 0x70, APDS-9960 0x39) so they coexist on one bus. The sensor
 * has no native lux output; we read the Clear/RGB channels and derive a relative
 * light level (see the lux math below).
 */
static const char *APDS_TAG = "apds9960";

#define APDS_I2C_FREQ_HZ 100000
#define APDS_I2C_TIMEOUT_MS 1000
#define APDS_ADDR 0x39

#define APDS_REG_ENABLE 0x80
#define APDS_REG_ATIME 0x82
#define APDS_REG_CONTROL 0x8F
#define APDS_REG_ID 0x92
#define APDS_REG_STATUS 0x93
#define APDS_REG_CDATAL 0x94

#define APDS_ENABLE_PON 0x01      /* power on */
#define APDS_ENABLE_AEN 0x02      /* ALS enable */
#define APDS_STATUS_AVALID 0x01

/* ALS integration time and gain, set for maximum low-light sensitivity so weak
 * indoor lighting still produces non-zero counts. AGAIN reg: 0=1x,1=4x,2=16x,3=64x.
 * If a bright source pins Clear at 65535 (saturation), drop the gain or shorten
 * integration (raise APDS_ATIME_REG toward 0xFF). */
#define APDS_ATIME_REG 0x00       /* max integration (~712 ms) */
#define APDS_AGAIN_REG 0x03       /* 64x — max gain */

/* The reported "lux" is a relative light level from the IR-compensated Clear
 * channel (Clear also captures warm/incandescent light that the RGB-only formula
 * under-reads). It is NOT calibrated lux. Tune the magnitude: with the lights on,
 * read the raw 'C=' in the log, then set SCALE = desired_value / C. Off -> 0. */
#define APDS_LUX_SCALE 0.20f

/* Once the Clear channel pins at full scale, the IR compensation below collapses
 * 'visible' to ~0 — reporting a bogus 0 lux under very bright light (e.g. a phone
 * flashlight). Detect that and report the ceiling instead. APDS_ALS_FULL_SCALE is
 * this module's observed 'C=' maximum (~1025 here at 64x/max integration; a textbook
 * APDS-9960 at full integration reaches 65535 — set it to your module's ceiling). */
#define APDS_ALS_FULL_SCALE 1025
#define APDS_ALS_SAT_MARGIN 16
#define APDS_LUX_MAX (APDS_LUX_SCALE * (float)APDS_ALS_FULL_SCALE)

static esp_err_t apds_write_reg(i2c_master_dev_handle_t dev_handle, uint8_t reg, uint8_t value)
{
    uint8_t data[2] = {reg, value};
    return i2c_master_transmit(dev_handle, data, sizeof(data), APDS_I2C_TIMEOUT_MS);
}

static esp_err_t apds_read_reg(i2c_master_dev_handle_t dev_handle, uint8_t reg, uint8_t *buf, size_t len)
{
    return i2c_master_transmit_receive(dev_handle, &reg, 1, buf, len, APDS_I2C_TIMEOUT_MS);
}

static esp_err_t apds_init(i2c_master_bus_handle_t bus_handle, i2c_master_dev_handle_t *dev_handle)
{
    const i2c_device_config_t dev_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = APDS_ADDR,
        .scl_speed_hz = APDS_I2C_FREQ_HZ,
        .scl_wait_us = APDS_I2C_TIMEOUT_MS * 1000,
    };

    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus_handle, &dev_config, dev_handle), APDS_TAG, "APDS add device failed");

    uint8_t id = 0;
    if (apds_read_reg(*dev_handle, APDS_REG_ID, &id, 1) == ESP_OK) {
        ESP_LOGI(APDS_TAG, "APDS-9960 detected, ID=0x%02X", id);
    }

    /* Power down, set integration time + gain, then enable power + ALS engine. */
    ESP_RETURN_ON_ERROR(apds_write_reg(*dev_handle, APDS_REG_ENABLE, 0x00), APDS_TAG, "ENABLE off failed");
    ESP_RETURN_ON_ERROR(apds_write_reg(*dev_handle, APDS_REG_ATIME, APDS_ATIME_REG), APDS_TAG, "ATIME write failed");
    ESP_RETURN_ON_ERROR(apds_write_reg(*dev_handle, APDS_REG_CONTROL, APDS_AGAIN_REG), APDS_TAG, "CONTROL write failed");
    ESP_RETURN_ON_ERROR(apds_write_reg(*dev_handle, APDS_REG_ENABLE, APDS_ENABLE_PON | APDS_ENABLE_AEN), APDS_TAG, "ENABLE on failed");

    return ESP_OK;
}

static esp_err_t apds_read_lux(i2c_master_dev_handle_t dev_handle, float *lux)
{
    /* Wait (bounded) for a completed ALS conversion before reading the channels. */
    for (int i = 0; i < 20; i++) {
        uint8_t status = 0;
        esp_err_t err = apds_read_reg(dev_handle, APDS_REG_STATUS, &status, 1);
        if (err != ESP_OK) {
            return err;
        }
        if (status & APDS_STATUS_AVALID) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    uint8_t buf[8] = {0};
    esp_err_t err = apds_read_reg(dev_handle, APDS_REG_CDATAL, buf, sizeof(buf));
    if (err != ESP_OK) {
        return err;
    }

    uint16_t clear = (uint16_t)buf[0] | ((uint16_t)buf[1] << 8);
    uint16_t red = (uint16_t)buf[2] | ((uint16_t)buf[3] << 8);
    uint16_t green = (uint16_t)buf[4] | ((uint16_t)buf[5] << 8);
    uint16_t blue = (uint16_t)buf[6] | ((uint16_t)buf[7] << 8);

    bool saturated = (clear >= APDS_ALS_FULL_SCALE - APDS_ALS_SAT_MARGIN);

    float value;
    if (saturated) {
        /* Clear is pinned at full scale: the scene is brighter than the sensor can
         * measure, and the IR estimate would drive 'visible' to ~0. Report the
         * ceiling so very bright light reads high, not zero. */
        value = APDS_LUX_MAX;
    } else {
        /* Estimate the IR component and subtract it from Clear so warm/incandescent
         * light isn't over-counted, then scale to a relative light level. */
        float ir = 0.0f;
        int32_t rgb_sum = (int32_t)red + (int32_t)green + (int32_t)blue;
        if (rgb_sum > (int32_t)clear) {
            ir = (float)(rgb_sum - (int32_t)clear) / 2.0f;
        }

        float visible = (float)clear - ir;
        if (visible < 0.0f) {
            visible = 0.0f;
        }

        value = APDS_LUX_SCALE * visible;
    }

    *lux = value;
    ESP_LOGI(APDS_TAG, "ALS C=%u R=%u G=%u B=%u -> lux~%.1f%s", clear, red, green, blue, value,
             saturated ? " (saturated)" : "");
    return ESP_OK;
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

    /* APDS-9960 shares the SHTC3 bus; optional, temp/humidity still flow if it fails. */
    i2c_master_dev_handle_t apds_dev_handle = NULL;
    bool apds_ready = (apds_init(bus_handle, &apds_dev_handle) == ESP_OK);
    if (apds_ready) {
        ESP_LOGI(APDS_TAG, "APDS-9960 on shared I2C bus (SDA=%d SCL=%d)", SHTC3_I2C_SDA_PIN, SHTC3_I2C_SCL_PIN);
    } else {
        ESP_LOGW(APDS_TAG, "APDS-9960 init failed; lux telemetry disabled");
    }

    ESP_LOGI(SHTC3_TAG, "SHTC3 task started on SDA=%d SCL=%d", SHTC3_I2C_SDA_PIN, SHTC3_I2C_SCL_PIN);

    while (true) {
        float temperature = 0.0f;
        float humidity = 0.0f;

        err = shtc3_read_with_retry(dev_handle, &temperature, &humidity);
        if (err == ESP_OK) {
            iot_sensor_sample_t sample = {
                .temperature = temperature,
                .humidity = humidity,
                .lux = 0.0f,
                .lux_valid = false,
            };

            if (apds_ready) {
                float lux = 0.0f;
                if (apds_read_lux(apds_dev_handle, &lux) == ESP_OK) {
                    sample.lux = lux;
                    sample.lux_valid = true;
                } else {
                    ESP_LOGW(APDS_TAG, "APDS-9960 read failed");
                }
            }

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
