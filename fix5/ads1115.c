#include "ads1115.h"
#include "esp_log.h"
#include "esp_err.h"
#include "i2c_lock.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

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

// ИСПРАВЛЕНО: все транзакции защищены i2c_mutex (как в mcp4728/pcf8574),
// ошибки I2C обрабатываются вместо возврата мусора.

// ============================================
// FIX: задержки с учётом CONFIG_FREERTOS_HZ=100 (см. sdkconfig).
//
// Тик FreeRTOS в этом проекте = 10 мс, поэтому pdMS_TO_TICKS(9) == 0 и
// pdMS_TO_TICKS(1) == 0, а vTaskDelay(0) НЕ ЖДЁТ — он просто отдаёт квант.
// В предыдущей версии из-за этого:
//   1) ожидание преобразования исчезало совсем;
//   2) цикл опроса OS-бита крутился без пауз и упирался в лимит попыток,
//      не дождавшись конца преобразования (128 SPS = ~7.9 мс);
//   3) после лимита код читал регистр CONVERSION, где ещё лежал результат
//      ПРЕДЫДУЩЕГО канала — показания «перетекали» между входами
//      (1,5 В на входе 1 «всплывало» на входах 2 и 3).
//
// Минимум 1 тик = 10 мс при HZ=100 — преобразование успевает закончиться;
// при HZ>=1000 задержка остаётся честной в миллисекундах.
// ============================================
static inline TickType_t ads_delay_ticks(uint32_t ms)
{
    TickType_t t = pdMS_TO_TICKS(ms);
    return (t == 0) ? 1 : t;
}

// Возвращаемое значение: 0xFFFF = ошибка шины
static uint16_t ads1115_read_register(i2c_port_t i2c_num, uint8_t reg) {
    uint8_t data[2] = {0, 0};
    esp_err_t err;

    if (i2c_mutex) xSemaphoreTake(i2c_mutex, portMAX_DELAY);

    // 1. Указываем регистр
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (ADS1115_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
    i2c_master_write_byte(cmd, reg, true);
    i2c_master_stop(cmd);
    err = i2c_master_cmd_begin(i2c_num, cmd, pdMS_TO_TICKS(100));
    i2c_cmd_link_delete(cmd);

    // 2. Читаем 2 байта (repeated start)
    if (err == ESP_OK) {
        cmd = i2c_cmd_link_create();
        i2c_master_start(cmd);
        i2c_master_write_byte(cmd, (ADS1115_I2C_ADDR << 1) | I2C_MASTER_READ, true);
        i2c_master_read_byte(cmd, &data[0], I2C_MASTER_ACK);
        i2c_master_read_byte(cmd, &data[1], I2C_MASTER_LAST_NACK);
        i2c_master_stop(cmd);
        err = i2c_master_cmd_begin(i2c_num, cmd, pdMS_TO_TICKS(100));
        i2c_cmd_link_delete(cmd);
    }

    if (i2c_mutex) xSemaphoreGive(i2c_mutex);

    if (err != ESP_OK) {
        ESP_LOGD(TAG, "read reg 0x%02X failed: %s", reg, esp_err_to_name(err));
        return 0xFFFF;
    }
    return (data[0] << 8) | data[1];
}

static esp_err_t ads1115_write_register(i2c_port_t i2c_num, uint8_t reg, uint16_t value) {
    uint8_t data[3];
    data[0] = reg;
    data[1] = (value >> 8) & 0xFF;
    data[2] = value & 0xFF;

    if (i2c_mutex) xSemaphoreTake(i2c_mutex, portMAX_DELAY);

    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (ADS1115_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
    i2c_master_write(cmd, data, 3, true);
    i2c_master_stop(cmd);

    esp_err_t err = i2c_master_cmd_begin(i2c_num, cmd, pdMS_TO_TICKS(100));
    i2c_cmd_link_delete(cmd);

    if (i2c_mutex) xSemaphoreGive(i2c_mutex);

    if (err != ESP_OK) {
        ESP_LOGD(TAG, "write reg 0x%02X failed: %s", reg, esp_err_to_name(err));
    }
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
    } else {
        ESP_LOGE(TAG, "ADS1115 init failed: %s", esp_err_to_name(err));
    }
    return err;
}

bool ads1115_check(i2c_port_t i2c_num) {
    // Пытаемся прочитать конфигурационный регистр
    uint16_t config = ads1115_read_register(i2c_num, ADS1115_REG_CONFIG);
    return (config != 0xFFFF);
}

// ============================================
// FIX: единая точка чтения канала с флагом валидности.
//
// Ключевое отличие от сломанной версии: если преобразование НЕ завершилось
// за отведённое время, мы НИКОГДА не читаем регистр CONVERSION «на удачу» —
// вместо устаревшего (предыдущего канала) значения возвращаем *valid=false.
// Так в фильтр analog_input больше не попадают чужие показания.
// ============================================
static int16_t ads1115_read_channel_mv(i2c_port_t i2c_num,
                                       ads1115_channel_t channel,
                                       bool *valid) {
    if (valid) *valid = false;

    // Выбираем мультиплексор для канала
    uint16_t mux;
    switch (channel) {
        case ADS1115_CHANNEL_0: mux = ADS1115_CONFIG_MUX_AIN0_GND; break;
        case ADS1115_CHANNEL_1: mux = ADS1115_CONFIG_MUX_AIN1_GND; break;
        case ADS1115_CHANNEL_2: mux = ADS1115_CONFIG_MUX_AIN2_GND; break;
        case ADS1115_CHANNEL_3: mux = ADS1115_CONFIG_MUX_AIN3_GND; break;
        default: return 0;
    }

    // Запускаем преобразование (single-shot, 128SPS = ~7.9 мс на канал)
    uint16_t config = ADS1115_CONFIG_OS_SINGLE |
                      mux |
                      ADS1115_CONFIG_PGA_6_144V |
                      ADS1115_CONFIG_MODE_SINGLE |
                      ADS1115_CONFIG_DR_128SPS |
                      ADS1115_CONFIG_COMP_QUE_DIS;

    esp_err_t err = ads1115_write_register(i2c_num, ADS1115_REG_CONFIG, config);
    if (err != ESP_OK) {
        return 0;   // шина недоступна — не возвращаем мусор
    }

    // Ждём окончания преобразования. Минимум 1 тик: при FREERTOS_HZ=100 это
    // 10 мс > 7.9 мс, т.е. чаще всего преобразование уже завершено.
    vTaskDelay(ads_delay_ticks(10));

    // Добиваем опросом OS-бита (бит 15 конфига). Каждая попытка теперь
    // реально ждёт тик, а не «мгновенно» как раньше (pdMS_TO_TICKS(1)==0).
    for (int tries = 0; tries < 3; tries++) {
        uint16_t status = ads1115_read_register(i2c_num, ADS1115_REG_CONFIG);
        if (status == 0xFFFF) return 0;              // ошибка шины
        if (status & 0x8000) {
            // Преобразование завершено — читаем свежий результат
            uint16_t raw = ads1115_read_register(i2c_num, ADS1115_REG_CONVERSION);
            if (raw == 0xFFFF) return 0;             // ошибка шины
            if (valid) *valid = true;
            // Преобразуем в милливольты (для PGA ±6.144V)
            // Voltage = (ADC Value * 6.144) / 32768
            return (int16_t)((raw * 6144.0f) / 32768.0f);
        }
        vTaskDelay(1);   // минимум 1 полный тик
    }

    // Не дождались конца преобразования — сознательно НЕ читаем CONVERSION:
    // там ещё лежит результат предыдущего канала (источник «перекрёстных»
    // показаний в сломанной версии).
    ESP_LOGD(TAG, "CH%d: conversion not ready", (int)channel);
    return 0;
}

int16_t ads1115_read_mv(i2c_port_t i2c_num, ads1115_channel_t channel) {
    bool valid;
    return ads1115_read_channel_mv(i2c_num, channel, &valid);
}

// FIX: новая функция — результат + признак того, что это реальное
// свежее измерение, а не ошибка шины/таймаут.
int16_t ads1115_read_mv_ok(i2c_port_t i2c_num, ads1115_channel_t channel, bool *valid) {
    return ads1115_read_channel_mv(i2c_num, channel, valid);
}

float ads1115_read_voltage(i2c_port_t i2c_num, ads1115_channel_t channel) {
    return ads1115_read_mv(i2c_num, channel) / 1000.0f;
}
