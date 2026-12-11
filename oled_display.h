#ifndef OLED_DISPLAY_H
#define OLED_DISPLAY_H

#include <stdbool.h>
#include "driver/i2c.h"

#define OLED_I2C_ADDR       0x3C
#define OLED_WIDTH          128
#define OLED_HEIGHT         64

// Функции
void oled_init(i2c_port_t i2c_num);
void oled_clear(void);
void oled_show_ip(const char* wifi_ip, const char* eth_ip);
void oled_show_status(const char* line1, const char* line2, const char* line3, const char* line4);
void oled_show_brightness(int ch_a, int ch_b, int ch_c, int ch_d);
void oled_show_message(const char* msg);

#endif