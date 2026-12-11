#ifndef ADS1115_H
#define ADS1115_H

#include <stdint.h>
#include <stdbool.h>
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

/* FIX: то же чтение, но с флагом валидности.
 * valid=true  — в регистре свежий результат именно этого канала;
 * valid=false — ошибка шины или преобразование не успело завершиться
 *               (в этом случае возвращённый 0 использовать нельзя).
 * Раньше при таймауте драйвер читал регистр CONVERSION с результатом
 * ПРЕДЫДУЩЕГО канала — отсюда «перекрёстные» показания входов. */
int16_t ads1115_read_mv_ok(i2c_port_t i2c_num, ads1115_channel_t channel, bool *valid);

#endif
