written for STM32, applies to any microcontroller

#define SENSOR_ADDR 0x70
uint8_t wake_cmd[2] = {0x35, 0x17}; // wakeup cmd
HAL_I2C_Master_Transmit(&hi2c3, SENSOR_ADDR << 1, wake_cmd, 2, HAL_MAX_DELAY);
 HAL_Delay(1);
uint8_t cmd[2] = { 0x7C, 0xA2 };  // measure cmd
HAL_I2C_Master_Transmit_IT(&hi2c3, SENSOR_ADDR << 1, cmd, 2);
uint16_t raw_temp = (rx_buf[0] << 8) | rx_buf[1];
uint16_t raw_hum  = (rx_buf[3] << 8) | rx_buf[4];
temp = -45.0 + 175.0 * ((float)raw_temp / 65535.0);
hum  = 100.0 * ((float)raw_hum / 65535.0);

put the sensor to sleep
uint8_t cmd[2] = {0xB0, 0x98};
HAL_I2C_Master_Transmit(&hi2c3, SENSOR_ADDR << 1, cmd, 2, HAL_MAX_DELAY);
