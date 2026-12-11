#include "mcp4728.h"
#include "esp_log.h"
#include "i2c_lock.h"

static const char *TAG = "MCP4728";

// ============================================
// ФОРМИРОВАНИЕ КОМАНДЫ MULTI-WRITE (даташит MCP4728, раздел 6.2)
//
// Командный байт: 0100 DAC1 DAC0 UDAC 0
//   биты 2:1 - номер канала, бит 0 - UDAC (защёлка)
//   0x40 = 0100 0000 (Multi-Write)
//
// ПЕРВЫЙ БАЙТ ДАННЫХ: VREF PD1 PD0 G D11 D10 D9 D8
//   бит 7 - VREF (0=VDD, 1=internal 2.048V)
//   биты 6:5 - Power Down (00=normal, 01=1k, 10=100k, 11=500k)
//   бит 4 - Gain (0=1x, 1=2x)
//   биты 3:0 - старшие 4 бита кода
//
// ВАЖНО: PD/VREF/GAIN находятся в БАЙТЕ ДАННЫХ, а не в командном байте!
// (Раньше pd_mode OR'ился в командный байт и попадал на поле канала:
//  запись CH A с PD_1K превращалась в запись CH B и т.д.)
// ============================================
static uint8_t mcp4728_make_single_command(mcp4728_channel_t channel) {
    return MCP4728_CMD_SINGLE_WRITE | ((channel & 0x03) << 1);
}

static uint8_t mcp4728_make_data_high(uint16_t value, uint8_t vref,
                                      uint8_t pd_mode, uint8_t gain) {
    return (uint8_t)(((vref & 0x01) << 7) |
                     ((pd_mode & 0x03) << 5) |
                     ((gain & 0x01) << 4) |
                     ((value >> 8) & 0x0F));
}

esp_err_t mcp4728_check(i2c_port_t i2c_num) {
    if (i2c_mutex) xSemaphoreTake(i2c_mutex, portMAX_DELAY);
    
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (MCP4728_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
    i2c_master_stop(cmd);
    
    esp_err_t err = i2c_master_cmd_begin(i2c_num, cmd, pdMS_TO_TICKS(100));
    i2c_cmd_link_delete(cmd);
    
    if (i2c_mutex) xSemaphoreGive(i2c_mutex);
    return err;
}

esp_err_t mcp4728_set_voltage(i2c_port_t i2c_num, mcp4728_channel_t channel, uint16_t value) {
    if (value > 4095) value = 4095;
    
    for (int retry = 0; retry < 3; retry++) {
        if (i2c_mutex) xSemaphoreTake(i2c_mutex, portMAX_DELAY);
        
        uint8_t tx_buffer[3];
        tx_buffer[0] = mcp4728_make_single_command(channel);          // 0100 DAC1 DAC0 UDAC 0
        tx_buffer[1] = mcp4728_make_data_high(value, MCP4728_VREF_VDD,
                                              MCP4728_PD_NORMAL, MCP4728_GAIN_1X);
        tx_buffer[2] = value & 0xFF;
        
        ESP_LOGD(TAG, "CH%d: cmd=0x%02X, data=0x%02X%02X", 
                 channel, tx_buffer[0], tx_buffer[1], tx_buffer[2]);
        
        i2c_cmd_handle_t cmd = i2c_cmd_link_create();
        i2c_master_start(cmd);
        i2c_master_write_byte(cmd, (MCP4728_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
        i2c_master_write(cmd, tx_buffer, 3, true);
        i2c_master_stop(cmd);
        
        esp_err_t err = i2c_master_cmd_begin(i2c_num, cmd, pdMS_TO_TICKS(100));
        i2c_cmd_link_delete(cmd);
        
        if (i2c_mutex) xSemaphoreGive(i2c_mutex);
        
        if (err == ESP_OK) {
            ESP_LOGD(TAG, "CH%d set to %d", channel, value);
            return ESP_OK;
        }
        
        ESP_LOGW(TAG, "Retry %d for CH%d", retry+1, channel);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    
    ESP_LOGE(TAG, "CH%d failed after 3 retries", channel);
    return ESP_FAIL;
}

esp_err_t mcp4728_set_power_down(i2c_port_t i2c_num, mcp4728_channel_t channel, uint8_t pd_mode) {
    if (pd_mode > MCP4728_PD_500K) pd_mode = MCP4728_PD_500K;

    for (int retry = 0; retry < 3; retry++) {
        if (i2c_mutex) xSemaphoreTake(i2c_mutex, portMAX_DELAY);
        
        uint8_t tx_buffer[3];
        // PD-биты записываются в ПЕРВЫЙ БАЙТ ДАННЫХ (VREF PD1 PD0 G D11..D8),
        // значение кода - 0 (после выхода из PD канал стартует с 0)
        tx_buffer[0] = mcp4728_make_single_command(channel);
        tx_buffer[1] = mcp4728_make_data_high(0, MCP4728_VREF_VDD, pd_mode, MCP4728_GAIN_1X);
        tx_buffer[2] = 0x00;
        
        ESP_LOGI(TAG, "CH%d PowerDown mode=0x%02X, cmd=0x%02X, data=0x%02X", 
                 channel, pd_mode, tx_buffer[0], tx_buffer[1]);
        
        i2c_cmd_handle_t cmd = i2c_cmd_link_create();
        i2c_master_start(cmd);
        i2c_master_write_byte(cmd, (MCP4728_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
        i2c_master_write(cmd, tx_buffer, 3, true);
        i2c_master_stop(cmd);
        
        esp_err_t err = i2c_master_cmd_begin(i2c_num, cmd, pdMS_TO_TICKS(100));
        i2c_cmd_link_delete(cmd);
        
        if (i2c_mutex) xSemaphoreGive(i2c_mutex);
        
        if (err == ESP_OK) {
            ESP_LOGD(TAG, "CH%d PowerDown set", channel);
            return ESP_OK;
        }
        
        ESP_LOGW(TAG, "Retry %d for CH%d PowerDown", retry+1, channel);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    
    ESP_LOGE(TAG, "CH%d PowerDown failed", channel);
    return ESP_FAIL;
}

esp_err_t mcp4728_set_voltage_percent(i2c_port_t i2c_num,
                                      mcp4728_channel_t channel,
                                      float percent) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;

    // ВАЖНО: для 0-10В выходов при 0% переводим ЦАП в Power Down,
    // чтобы не было остаточного напряжения (~0.458В)
    if (percent < 1.0f) {
        ESP_LOGI(TAG, "CH%d: 0%% -> Power Down", channel);
        return mcp4728_set_power_down(i2c_num, channel, MCP4728_PD_1K);
    }

    uint16_t value = (uint16_t)((percent / 100.0f) * 4095);
    return mcp4728_set_voltage(i2c_num, channel, value);
}

esp_err_t mcp4728_set_all_percent(i2c_port_t i2c_num,
                                  float pct_a, float pct_b,
                                  float pct_c, float pct_d) {
    // Вызываем по одной, чтобы Power Down работал для каждого канала
    esp_err_t err_a = mcp4728_set_voltage_percent(i2c_num, MCP4728_CHANNEL_A, pct_a);
    esp_err_t err_b = mcp4728_set_voltage_percent(i2c_num, MCP4728_CHANNEL_B, pct_b);
    esp_err_t err_c = mcp4728_set_voltage_percent(i2c_num, MCP4728_CHANNEL_C, pct_c);
    esp_err_t err_d = mcp4728_set_voltage_percent(i2c_num, MCP4728_CHANNEL_D, pct_d);

    if (err_a == ESP_OK && err_b == ESP_OK && err_c == ESP_OK && err_d == ESP_OK) {
        return ESP_OK;
    }
    return ESP_FAIL;
}

esp_err_t mcp4728_set_all_voltages(i2c_port_t i2c_num,
                                   uint16_t val_a, uint16_t val_b,
                                   uint16_t val_c, uint16_t val_d) {
    ESP_LOGI(TAG, "Setting: A=%d B=%d C=%d D=%d", val_a, val_b, val_c, val_d);
    
    esp_err_t err_a = mcp4728_set_voltage(i2c_num, MCP4728_CHANNEL_A, val_a);
    esp_err_t err_b = mcp4728_set_voltage(i2c_num, MCP4728_CHANNEL_B, val_b);
    esp_err_t err_c = mcp4728_set_voltage(i2c_num, MCP4728_CHANNEL_C, val_c);
    esp_err_t err_d = mcp4728_set_voltage(i2c_num, MCP4728_CHANNEL_D, val_d);
    
    if (err_a == ESP_OK && err_b == ESP_OK && err_c == ESP_OK && err_d == ESP_OK) {
        ESP_LOGI(TAG, "All 4 channels set OK");
        return ESP_OK;
    } else {
        ESP_LOGE(TAG, "Some channel failed!");
        return ESP_FAIL;
    }
}

esp_err_t mcp4728_init(i2c_port_t i2c_num) {
    ESP_LOGI(TAG, "MCP4728 init at address 0x%02X...", MCP4728_I2C_ADDR);
    
    esp_err_t err = mcp4728_check(i2c_num);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "MCP4728 not found!");
        return err;
    }
    ESP_LOGI(TAG, "MCP4728 found!");
    
    // При загрузке все каналы выключаем (Power Down) — свет НЕ должен
    // вспыхивать при каждом ребуте/пропадании питания.
    // (Раньше здесь был тест A=100% B=50% C=25% — все каналы включались
    //  на полную при каждой загрузке.)
    // Для ручной проверки каналов есть mcp4728_diagnose().
    err = mcp4728_set_all_percent(i2c_num, 0, 0, 0, 0);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "MCP4728 OK: all channels OFF (Power Down)");
    }
    return err;
}

void mcp4728_diagnose(i2c_port_t i2c_num) {
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "Diagnosing MCP4728 channels...");
    ESP_LOGI(TAG, "========================================");
    
    // Выключаем все
    mcp4728_set_all_percent(i2c_num, 0, 0, 0, 0);
    vTaskDelay(pdMS_TO_TICKS(100));
    
    uint16_t test_values[] = {4095, 2048, 1024, 0};
    const char* names[] = {"A", "B", "C", "D"};
    
    for (int ch = 0; ch < 4; ch++) {
        ESP_LOGI(TAG, "Testing CH%s with cmd=0x%02X...", 
                 names[ch], mcp4728_make_single_command((mcp4728_channel_t)ch));
        esp_err_t err = mcp4728_set_voltage(i2c_num, (mcp4728_channel_t)ch, test_values[ch]);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "  CH%s: OK (value=%d)", names[ch], test_values[ch]);
        } else {
            ESP_LOGE(TAG, "  CH%s: FAILED", names[ch]);
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    
    // Выключаем все
    mcp4728_set_all_percent(i2c_num, 0, 0, 0, 0);
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "Check voltages on VOUTA, B, C, D");
    ESP_LOGI(TAG, "   Expected after OFF: A=0V, B=0V, C=0V, D=0V");
    ESP_LOGI(TAG, "   Power Down включен для всех каналов при 0%");
    ESP_LOGI(TAG, "========================================");
}

esp_err_t mcp4728_fast_write_all(i2c_port_t i2c_num, uint16_t v0, uint16_t v1, uint16_t v2, uint16_t v3) {
    // Эта функция не используется, оставлена для совместимости
    return mcp4728_set_all_voltages(i2c_num, v0, v1, v2, v3);
}
