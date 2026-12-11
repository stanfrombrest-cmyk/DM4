#include "ads1115.h"
#include "esp_log.h"
#include "esp_err.h"

static const char *TAG = "ADS1115";

// Регистры ADS1115
#define ADS1115_REG_CONVERSION  0x00
#define ADS1115_REG_CONFIG      0x01
#define ADS1115_REG_THRESH_LO   0x02
#define ADS1115_REG_THRESH_HI   0x03

// Настройка конфигурационного регистра
#define ADS1115_CONFIG_OS_SINGLE  (0x01 << 15)
#define ADS1115_CONFIG_MUX_DIFF_0_1  (0x00 << 12)
#define ADS1115_CONFIG_MUX_AIN0_GND  (0x04 << 12)
#define ADS1115_CONFIG_MUX_AIN1_GND  (0x05 << 12)
#define ADS1115_CONFIG_MUX_AIN2_GND  (0x06 << 12)
#define ADS1115_CONFIG_MUX_AIN3_GND  (0x07 << 12)
#define ADS1115_CONFIG_PGA_6_144V    (0x00 << 9)
#define ADS1115_CONFIG_PGA_4_096V    (0x01 << 9)
#define ADS1115_CONFIG_PGA_2_048V    (0x02 << 9)
#define ADS1115_CONFIG_PGA_1_024V    (0x03 << 9)
#define ADS1115_CONFIG_PGA_0_512V    (0x04 << 9)
#define ADS1115_CONFIG_PGA_0_256V    (0x05 << 9)
#define ADS1115_CONFIG_MODE_SINGLE   (0x01 << 8)
#define ADS1115_CONFIG_DR_128SPS     (0x03 << 5)
#define ADS1115_CONFIG_DR_250SPS     (0x04 << 5)
#define ADS1115_CONFIG_DR_475SPS     (0x05 << 5)
#define ADS1115_CONFIG_DR_860SPS     (0x06 << 5)
#define ADS1115_CONFIG_COMP_MODE_HYST (0x00 << 4)
#define ADS1115_CONFIG_COMP_POL_LOW  (0x00 << 3)
#define ADS1115_CONFIG_COMP_LAT_NON  (0x00 << 2)
#define ADS1115_CONFIG_COMP_QUE_DIS  (0x03 << 0)

static uint16_t ads1115_read_register(i2c_port_t i2c_num, uint8_t reg) {
    uint8_t data[2];
    
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (ADS1115_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
    i2c_master_write_byte(cmd, reg, true);
    i2c_master_stop(cmd);
    i2c_master_cmd_begin(i2c_num, cmd, pdMS_TO_TICKS(100));
    i2c_cmd_link_delete(cmd);
    
    cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (ADS1115_I2C_ADDR << 1) | I2C_MASTER_READ, true);
    i2c_master_read_byte(cmd, &data[0], I2C_MASTER_ACK);
    i2c_master_read_byte(cmd, &data[1], I2C_MASTER_LAST_NACK);
    i2c_master_stop(cmd);
    i2c_master_cmd_begin(i2c_num, cmd, pdMS_TO_TICKS(100));
    i2c_cmd_link_delete(cmd);
    
    return (data[0] << 8) | data[1];
}

static esp_err_t ads1115_write_register(i2c_port_t i2c_num, uint8_t reg, uint16_t value) {
    uint8_t data[3];
    data[0] = reg;
    data[1] = (value >> 8) & 0xFF;
    data[2] = value & 0xFF;
    
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (ADS1115_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
    i2c_master_write(cmd, data, 3, true);
    i2c_master_stop(cmd);
    
    esp_err_t err = i2c_master_cmd_begin(i2c_num, cmd, pdMS_TO_TICKS(100));
    i2c_cmd_link_delete(cmd);
    
    return err;
}

esp_err_t ads1115_init(i2c_port_t i2c_num) {
    // Настройка конфигурации: AIN0-GND, PGA ±6.144V, Single-shot, 128SPS
    uint16_t config = ADS1115_CONFIG_OS_SINGLE | 
                      ADS1115_CONFIG_MUX_AIN0_GND |
                      ADS1115_CONFIG_PGA_6_144V |
                      ADS1115_CONFIG_MODE_SINGLE |
                      ADS1115_CONFIG_DR_128SPS |
                      ADS1115_CONFIG_COMP_QUE_DIS;
    
    esp_err_t err = ads1115_write_register(i2c_num, ADS1115_REG_CONFIG, config);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "ADS1115 initialized at address 0x%02X", ADS1115_I2C_ADDR);
    }
    return err;
}

bool ads1115_check(i2c_port_t i2c_num) {
    // Пытаемся прочитать конфигурационный регистр
    uint16_t config = ads1115_read_register(i2c_num, ADS1115_REG_CONFIG);
    return (config != 0xFFFF);
}

int16_t ads1115_read_mv(i2c_port_t i2c_num, ads1115_channel_t channel) {
    // Выбираем мультиплексор для канала
    uint16_t mux;
    switch (channel) {
        case ADS1115_CHANNEL_0: mux = ADS1115_CONFIG_MUX_AIN0_GND; break;
        case ADS1115_CHANNEL_1: mux = ADS1115_CONFIG_MUX_AIN1_GND; break;
        case ADS1115_CHANNEL_2: mux = ADS1115_CONFIG_MUX_AIN2_GND; break;
        case ADS1115_CHANNEL_3: mux = ADS1115_CONFIG_MUX_AIN3_GND; break;
        default: return 0;
    }
    
    // Запускаем преобразование
    uint16_t config = ADS1115_CONFIG_OS_SINGLE | 
                      mux |
                      ADS1115_CONFIG_PGA_6_144V |
                      ADS1115_CONFIG_MODE_SINGLE |
                      ADS1115_CONFIG_DR_128SPS |
                      ADS1115_CONFIG_COMP_QUE_DIS;
    
    ads1115_write_register(i2c_num, ADS1115_REG_CONFIG, config);
    
    // Ждем завершения преобразования
    vTaskDelay(pdMS_TO_TICKS(10));
    
    // Читаем результат
    uint16_t raw = ads1115_read_register(i2c_num, ADS1115_REG_CONVERSION);
    
    // Преобразуем в милливольты (для PGA ±6.144V)
    // ADC Value = (Voltage * 32768) / 6.144
    // Voltage = (ADC Value * 6.144) / 32768
    int16_t voltage_mv = (int16_t)((raw * 6144.0f) / 32768.0f);
    
    return voltage_mv;
}

float ads1115_read_voltage(i2c_port_t i2c_num, ads1115_channel_t channel) {
    return ads1115_read_mv(i2c_num, channel) / 1000.0f;
}