#include "i2c_lock.h"
#include "esp_log.h"
#include "driver/i2c.h"
#include "driver/gpio.h"

// ==========================================
// I2C для KinCony DM4 — по схеме!
// ==========================================
#define I2C_PORT        I2C_NUM_0
#define I2C_SDA_PIN     8        // SDA = GPIO8 (по схеме)
#define I2C_SCL_PIN     18       // SCL = GPIO18 (по схеме, НЕ 9!)
#define I2C_FREQ_HZ     400000

SemaphoreHandle_t i2c_mutex = NULL;

void i2c_lock_init(void)
{
    if (i2c_mutex == NULL) {
        i2c_mutex = xSemaphoreCreateMutex();
    }

    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = I2C_SDA_PIN,
        .scl_io_num = I2C_SCL_PIN,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = I2C_FREQ_HZ,
    };

    esp_err_t err = i2c_param_config(I2C_PORT, &conf);
    if (err != ESP_OK) {
        ESP_LOGE("I2C_LOCK", "i2c_param_config failed: %s", esp_err_to_name(err));
        return;
    }

    err = i2c_driver_install(I2C_PORT, I2C_MODE_MASTER, 0, 0, 0);
    if (err != ESP_OK) {
        ESP_LOGE("I2C_LOCK", "i2c_driver_install failed: %s", esp_err_to_name(err));
        return;
    }
}