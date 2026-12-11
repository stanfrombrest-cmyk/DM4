#ifndef ADS1115_H
#define ADS1115_H

#include <stdint.h>
#include "driver/i2c.h"

#define ADS1115_I2C_ADDR    0x48

// Каналы ADS1115
typedef enum {
    ADS1115_CHANNEL_0 = 0,
    ADS1115_CHANNEL_1 = 1,
    ADS1115_CHANNEL_2 = 2,
    ADS1115_CHANNEL_3 = 3
} ads1115_channel_t;

esp_err_t ads1115_init(i2c_port_t i2c_num);
int16_t ads1115_read_mv(i2c_port_t i2c_num, ads1115_channel_t channel);
float ads1115_read_voltage(i2c_port_t i2c_num, ads1115_channel_t channel);
bool ads1115_check(i2c_port_t i2c_num);

#endif