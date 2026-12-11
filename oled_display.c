#include "oled_display.h"
#include "esp_log.h"
#include "i2c_lock.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "OLED";
static i2c_port_t oled_i2c_num;
static bool oled_initialized = false;

#define OLED_CMD_DISPLAY_OFF        0xAE
#define OLED_CMD_DISPLAY_ON         0xAF
#define OLED_CMD_SET_DISPLAY_CLOCK  0xD5
#define OLED_CMD_SET_MULTIPLEX      0xA8
#define OLED_CMD_SET_DISPLAY_OFFSET 0xD3
#define OLED_CMD_SET_START_LINE     0x40
#define OLED_CMD_CHARGE_PUMP        0x8D
#define OLED_CMD_SET_MEMORY_MODE    0x20
#define OLED_CMD_SET_COM_PINS       0xDA
#define OLED_CMD_SET_CONTRAST       0x81
#define OLED_CMD_SET_PRECHARGE      0xD9
#define OLED_CMD_SET_VCOM_DETECT    0xDB
#define OLED_CMD_DISPLAY_ALL_ON     0xA4
#define OLED_CMD_DISPLAY_NORMAL     0xA6

static void oled_write_cmd(uint8_t cmd) {
    if (!oled_initialized) return;
    if (i2c_mutex) xSemaphoreTake(i2c_mutex, portMAX_DELAY);
    
    i2c_cmd_handle_t cmd_handle = i2c_cmd_link_create();
    i2c_master_start(cmd_handle);
    i2c_master_write_byte(cmd_handle, (OLED_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
    i2c_master_write_byte(cmd_handle, 0x00, true);
    i2c_master_write_byte(cmd_handle, cmd, true);
    i2c_master_stop(cmd_handle);
    i2c_master_cmd_begin(oled_i2c_num, cmd_handle, pdMS_TO_TICKS(100));
    i2c_cmd_link_delete(cmd_handle);
    
    if (i2c_mutex) xSemaphoreGive(i2c_mutex);
}

static void oled_write_data(const uint8_t *data, size_t len) {
    if (!oled_initialized) return;
    if (i2c_mutex) xSemaphoreTake(i2c_mutex, portMAX_DELAY);
    
    i2c_cmd_handle_t cmd_handle = i2c_cmd_link_create();
    i2c_master_start(cmd_handle);
    i2c_master_write_byte(cmd_handle, (OLED_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
    i2c_master_write_byte(cmd_handle, 0x40, true);
    i2c_master_write(cmd_handle, data, len, true);
    i2c_master_stop(cmd_handle);
    i2c_master_cmd_begin(oled_i2c_num, cmd_handle, pdMS_TO_TICKS(100));
    i2c_cmd_link_delete(cmd_handle);
    
    if (i2c_mutex) xSemaphoreGive(i2c_mutex);
}

// ============================================
// 5x7 ШРИФТ (только заглавные + цифры + символы)
// ============================================
static const uint8_t font5x7[][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x5F, 0x00, 0x00},
    {0x00, 0x07, 0x00, 0x07, 0x00},
    {0x14, 0x7F, 0x14, 0x7F, 0x14},
    {0x24, 0x2A, 0x7F, 0x2A, 0x12},
    {0x23, 0x13, 0x08, 0x64, 0x62},
    {0x36, 0x49, 0x55, 0x22, 0x50},
    {0x00, 0x05, 0x03, 0x00, 0x00},
    {0x00, 0x1C, 0x22, 0x41, 0x00},
    {0x00, 0x41, 0x22, 0x1C, 0x00},
    {0x08, 0x2A, 0x1C, 0x2A, 0x08},
    {0x08, 0x08, 0x3E, 0x08, 0x08},
    {0x00, 0x50, 0x30, 0x00, 0x00},
    {0x08, 0x08, 0x08, 0x08, 0x08},
    {0x00, 0x30, 0x30, 0x00, 0x00},
    {0x20, 0x10, 0x08, 0x04, 0x02},
    {0x3E, 0x51, 0x49, 0x45, 0x3E},
    {0x00, 0x42, 0x7F, 0x40, 0x00},
    {0x42, 0x61, 0x51, 0x49, 0x46},
    {0x21, 0x41, 0x45, 0x4B, 0x31},
    {0x18, 0x14, 0x12, 0x7F, 0x10},
    {0x27, 0x45, 0x45, 0x45, 0x39},
    {0x3C, 0x4A, 0x49, 0x49, 0x30},
    {0x01, 0x71, 0x09, 0x05, 0x03},
    {0x36, 0x49, 0x49, 0x49, 0x36},
    {0x06, 0x49, 0x49, 0x29, 0x1E},
    {0x00, 0x36, 0x36, 0x00, 0x00},
    {0x00, 0x56, 0x36, 0x00, 0x00},
    {0x08, 0x14, 0x22, 0x41, 0x00},
    {0x14, 0x14, 0x14, 0x14, 0x14},
    {0x00, 0x41, 0x22, 0x14, 0x08},
    {0x02, 0x01, 0x51, 0x09, 0x06},
    {0x32, 0x49, 0x79, 0x41, 0x3E},
    {0x7E, 0x11, 0x11, 0x11, 0x7E},
    {0x7F, 0x49, 0x49, 0x49, 0x36},
    {0x3E, 0x41, 0x41, 0x41, 0x22},
    {0x7F, 0x41, 0x41, 0x22, 0x1C},
    {0x7F, 0x49, 0x49, 0x49, 0x41},
    {0x7F, 0x09, 0x09, 0x09, 0x01},
    {0x3E, 0x41, 0x49, 0x49, 0x7A},
    {0x7F, 0x08, 0x08, 0x08, 0x7F},
    {0x00, 0x41, 0x7F, 0x41, 0x00},
    {0x20, 0x40, 0x41, 0x3F, 0x01},
    {0x7F, 0x08, 0x14, 0x22, 0x41},
    {0x7F, 0x40, 0x40, 0x40, 0x40},
    {0x7F, 0x02, 0x04, 0x02, 0x7F},
    {0x7F, 0x04, 0x08, 0x10, 0x7F},
    {0x3E, 0x41, 0x41, 0x41, 0x3E},
    {0x7F, 0x09, 0x09, 0x09, 0x06},
    {0x3E, 0x41, 0x51, 0x21, 0x5E},
    {0x7F, 0x09, 0x19, 0x29, 0x46},
    {0x46, 0x49, 0x49, 0x49, 0x31},
    {0x01, 0x01, 0x7F, 0x01, 0x01},
    {0x3F, 0x40, 0x40, 0x40, 0x3F},
    {0x1F, 0x20, 0x40, 0x20, 0x1F},
    {0x7F, 0x20, 0x18, 0x20, 0x7F},
    {0x63, 0x14, 0x08, 0x14, 0x63},
    {0x03, 0x04, 0x78, 0x04, 0x03},
    {0x61, 0x51, 0x49, 0x45, 0x43}
};

static void oled_draw_char(uint8_t x, uint8_t y, char c) {
    if (!oled_initialized) return;
    if (x > 120 || y > 7) return;
    
    uint8_t idx = (uint8_t)c - 32;
    if (idx > 58) return; // нет строчных букв, используем только заглавные
    
    const uint8_t *glyph = font5x7[idx];
    
    oled_write_cmd(0xB0 | y);
    oled_write_cmd(0x00 | (x & 0x0F));
    oled_write_cmd(0x10 | ((x >> 4) & 0x0F));
    oled_write_data(glyph, 5);
}

static void oled_draw_string(uint8_t x, uint8_t y, const char* str) {
    if (!str) return;
    while (*str && x < 120) {
        if (*str >= 32 && *str <= 126) {
            // Если строчная — преобразуем в заглавную, чтобы отобразилась
            char upper = (*str >= 'a' && *str <= 'z') ? (*str - 32) : *str;
            oled_draw_char(x, y, upper);
            x += 6;
        }
        str++;
    }
}

// ============================================
// ИНИЦИАЛИЗАЦИЯ
// ============================================
void oled_init(i2c_port_t i2c_num) {
    oled_i2c_num = i2c_num;
    ESP_LOGI(TAG, "Initializing OLED at address 0x%02X...", OLED_I2C_ADDR);

    if (i2c_mutex) xSemaphoreTake(i2c_mutex, portMAX_DELAY);
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (OLED_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
    i2c_master_stop(cmd);
    esp_err_t err = i2c_master_cmd_begin(oled_i2c_num, cmd, pdMS_TO_TICKS(100));
    i2c_cmd_link_delete(cmd);
    if (i2c_mutex) xSemaphoreGive(i2c_mutex);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OLED not found at 0x%02X!", OLED_I2C_ADDR);
        return;
    }
    ESP_LOGI(TAG, "OLED found!");

    oled_initialized = true;

    oled_write_cmd(OLED_CMD_DISPLAY_OFF);
    oled_write_cmd(OLED_CMD_SET_DISPLAY_CLOCK);
    oled_write_cmd(0x80);
    oled_write_cmd(OLED_CMD_SET_MULTIPLEX);
    oled_write_cmd(0x3F);
    oled_write_cmd(OLED_CMD_SET_DISPLAY_OFFSET);
    oled_write_cmd(0x00);
    oled_write_cmd(OLED_CMD_SET_START_LINE);
    oled_write_cmd(0x40);
    oled_write_cmd(OLED_CMD_CHARGE_PUMP);
    oled_write_cmd(0x14);
    oled_write_cmd(OLED_CMD_SET_MEMORY_MODE);
    oled_write_cmd(0x00);
    oled_write_cmd(OLED_CMD_SET_COM_PINS);
    oled_write_cmd(0x12);
    oled_write_cmd(OLED_CMD_SET_CONTRAST);
    oled_write_cmd(0xCF);
    oled_write_cmd(OLED_CMD_SET_PRECHARGE);
    oled_write_cmd(0xF1);
    oled_write_cmd(OLED_CMD_SET_VCOM_DETECT);
    oled_write_cmd(0x40);
    oled_write_cmd(OLED_CMD_DISPLAY_ALL_ON);
    oled_write_cmd(OLED_CMD_DISPLAY_NORMAL);
    oled_write_cmd(OLED_CMD_DISPLAY_ON);
    oled_write_cmd(0xA1);
    oled_write_cmd(0xC8);

    ESP_LOGI(TAG, "OLED initialized successfully!");

    oled_clear();
    oled_draw_string(0, 0, "DM4 READY!");
    oled_draw_string(0, 3, "WAIT FOR IP...");
}

// ============================================
// ОЧИСТКА
// ============================================
void oled_clear(void) {
    if (!oled_initialized) return;
    uint8_t zero[128] = {0};
    for (int page = 0; page < 8; page++) {
        oled_write_cmd(0xB0 | page);
        oled_write_cmd(0x00);
        oled_write_cmd(0x10);
        oled_write_data(zero, 128);
    }
}

// ============================================
// ПОКАЗ IP (без мерцания, с uppercase)
// ============================================

void oled_show_ip(const char* wifi_ip, const char* eth_ip) {
    if (!oled_initialized) return;

    static char last_wifi[16] = "";
    static char last_eth[16]  = "";
    static int  last_type = -1; // 0=eth, 1=wifi, 2=none

    int current_type;
    if (eth_ip && strlen(eth_ip) > 0) {
        current_type = 0;
    } else if (wifi_ip && strlen(wifi_ip) > 0) {
        current_type = 1;
    } else {
        current_type = 2;
    }

    bool changed = false;
    if (current_type != last_type) changed = true;
    if (current_type == 0 && strcmp(eth_ip, last_eth) != 0) changed = true;
    if (current_type == 1 && strcmp(wifi_ip, last_wifi) != 0) changed = true;

    if (!changed) return;

    oled_clear();
    oled_draw_string(0, 0, "DM4 CONTROLLER");

    if (current_type == 0) {
        oled_draw_string(0, 3, "ETHERNET:");
        oled_draw_string(0, 5, eth_ip);
        strncpy(last_eth, eth_ip, sizeof(last_eth) - 1);
        last_eth[sizeof(last_eth) - 1] = '\0';
    } else if (current_type == 1) {
        oled_draw_string(0, 3, "WIFI:");
        oled_draw_string(0, 5, wifi_ip);
        strncpy(last_wifi, wifi_ip, sizeof(last_wifi) - 1);
        last_wifi[sizeof(last_wifi) - 1] = '\0';
    } else {
        oled_draw_string(0, 3, "NO CONNECTION");
    }

    last_type = current_type;
}

// ============================================
// СТАТУС
// ============================================
void oled_show_status(const char* line1, const char* line2, const char* line3, const char* line4) {
    if (!oled_initialized) return;
    oled_clear();
    if (line1) oled_draw_string(0, 0, line1);
    if (line2) oled_draw_string(0, 2, line2);
    if (line3) oled_draw_string(0, 4, line3);
    if (line4) oled_draw_string(0, 6, line4);
}

// ============================================
// ЯРКОСТЬ
// ============================================
void oled_show_brightness(int ch_a, int ch_b, int ch_c, int ch_d) {
    if (!oled_initialized) return;
    
    char buf[20];
    oled_clear();
    oled_draw_string(0, 0, "BRIGHTNESS:");
    
    snprintf(buf, sizeof(buf), "A:%d%% B:%d%%", ch_a, ch_b);
    oled_draw_string(0, 2, buf);
    
    snprintf(buf, sizeof(buf), "C:%d%% D:%d%%", ch_c, ch_d);
    oled_draw_string(0, 4, buf);
}

// ============================================
// СООБЩЕНИЕ
// ============================================
void oled_show_message(const char* msg) {
    if (!oled_initialized) return;
    oled_clear();
    oled_draw_string(0, 3, msg);
}