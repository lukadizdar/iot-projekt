idf_component_register(
    SRCS "app_main.c" "iot_sensors.c" "mqtt_thingsboard.c" "tb_provision.c" "led_rgb.c"
    PRIV_REQUIRES esp_driver_i2c esp-tls esp_wifi esp_event nvs_flash esp_hw_support led_strip
    INCLUDE_DIRS "."
)
