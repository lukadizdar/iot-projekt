idf_component_register(
    SRCS "app_main.c" "iot_sensors.c" "mqtt_thingsboard.c" "tb_provision.c"
    PRIV_REQUIRES esp_driver_i2c esp-tls esp_wifi esp_event nvs_flash esp_hw_support
    INCLUDE_DIRS "."
)
