#include "mcp4728.h"
#include "esp_log.h"
#include "i2c_lock.h"

static const char *TAG = "MCP4728";

// ============================================
// ПРАВИЛЬНОЕ ФОРМИРОВАНИЕ КОМАНДЫ (КАК В ADAFRUIT)
// ============================================
static uint8_t mcp4728_make_single_command(mcp4728_channel_t channel, uint8_t pd_mode) {
    // Команда: 01 DAC1 DAC0 UDAC PD1 PD0 0
    // 0x40 = 0100 0000
    // Сдвиг на 1 бит для канала, затем добавляем power down биты (PD1 PD0)
    uint8_t cmd = MCP4728_CMD_SINGLE_WRITE;  // 0x40
    cmd |= (channel & 0x03) << 1;            // биты канала
    cmd |= pd_mode;                          // биты PD1 PD0

    return cmd;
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
        tx_buffer[0] = mcp4728_make_single_command(channel, MCP4728_PD_NORMAL);
        tx_buffer[1] = (value >> 8) & 0x0F;  // 4 бита
        tx_buffer[2] = value & 0xFF;          // 8 бит
        
        ESP_LOGI(TAG, "📤 CH%d: cmd=0x%02X, data=0x%02X%02X", 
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
            ESP_LOGI(TAG, "✅ CH%d set to %d", channel, value);
            return ESP_OK;
        }
        
        ESP_LOGW(TAG, "⚠️ Retry %d for CH%d", retry+1, channel);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    
    ESP_LOGE(TAG, "❌ CH%d failed after 3 retries", channel);
    return ESP_FAIL;
}

esp_err_t mcp4728_set_power_down(i2c_port_t i2c_num, mcp4728_channel_t channel, uint8_t pd_mode) {
    if (pd_mode > MCP4728_PD_500K) pd_mode = MCP4728_PD_500K;

    for (int retry = 0; retry < 3; retry++) {
        if (i2c_mutex) xSemaphoreTake(i2c_mutex, portMAX_DELAY);
        
        uint8_t tx_buffer[3];
        tx_buffer[0] = mcp4728_make_single_command(channel, pd_mode);
        tx_buffer[1] = 0x00;
        tx_buffer[2] = 0x00;
        
        ESP_LOGI(TAG, "🔋 CH%d PowerDown mode=0x%02X, cmd=0x%02X", 
                 channel, pd_mode, tx_buffer[0]);
        
        i2c_cmd_handle_t cmd = i2c_cmd_link_create();
        i2c_master_start(cmd);
        i2c_master_write_byte(cmd, (MCP4728_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
        i2c_master_write(cmd, tx_buffer, 3, true);
        i2c_master_stop(cmd);
        
        esp_err_t err = i2c_master_cmd_begin(i2c_num, cmd, pdMS_TO_TICKS(100));
        i2c_cmd_link_delete(cmd);
        
        if (i2c_mutex) xSemaphoreGive(i2c_mutex);
        
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "✅ CH%d PowerDown set", channel);
            return ESP_OK;
        }
        
        ESP_LOGW(TAG, "⚠️ Retry %d for CH%d PowerDown", retry+1, channel);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    
    ESP_LOGE(TAG, "❌ CH%d PowerDown failed", channel);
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
        ESP_LOGI(TAG, "🔋 CH%d: 0%% -> Power Down", channel);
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
    ESP_LOGI(TAG, "📦 Setting: A=%d B=%d C=%d D=%d", val_a, val_b, val_c, val_d);
    
    esp_err_t err_a = mcp4728_set_voltage(i2c_num, MCP4728_CHANNEL_A, val_a);
    esp_err_t err_b = mcp4728_set_voltage(i2c_num, MCP4728_CHANNEL_B, val_b);
    esp_err_t err_c = mcp4728_set_voltage(i2c_num, MCP4728_CHANNEL_C, val_c);
    esp_err_t err_d = mcp4728_set_voltage(i2c_num, MCP4728_CHANNEL_D, val_d);
    
    if (err_a == ESP_OK && err_b == ESP_OK && err_c == ESP_OK && err_d == ESP_OK) {
        ESP_LOGI(TAG, "✅ All 4 channels set OK");
        return ESP_OK;
    } else {
        ESP_LOGE(TAG, "❌ Some channel failed!");
        return ESP_FAIL;
    }
}

esp_err_t mcp4728_init(i2c_port_t i2c_num) {
    ESP_LOGI(TAG, "🔍 MCP4728 init at address 0x%02X...", MCP4728_I2C_ADDR);
    
    esp_err_t err = mcp4728_check(i2c_num);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "❌ MCP4728 not found!");
        return err;
    }
    ESP_LOGI(TAG, "✅ MCP4728 found!");
    
    // Тест: как в Arduino примере
    err = mcp4728_set_all_voltages(i2c_num, 4095, 2048, 1024, 0);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "✅ MCP4728 OK: A=100%% B=50%% C=25%% D=0%%");
    }
    return err;
}

void mcp4728_diagnose(i2c_port_t i2c_num) {
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "🔍 Diagnosing MCP4728 channels...");
    ESP_LOGI(TAG, "========================================");
    
    // Выключаем все
    mcp4728_set_all_percent(i2c_num, 0, 0, 0, 0);
    vTaskDelay(pdMS_TO_TICKS(100));
    
    uint16_t test_values[] = {4095, 2048, 1024, 0};
    const char* names[] = {"A", "B", "C", "D"};
    
    for (int ch = 0; ch < 4; ch++) {
        ESP_LOGI(TAG, "Testing CH%s with cmd=0x%02X...", 
                 names[ch], mcp4728_make_single_command((mcp4728_channel_t)ch, MCP4728_PD_NORMAL));
        esp_err_t err = mcp4728_set_voltage(i2c_num, (mcp4728_channel_t)ch, test_values[ch]);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "  ✅ CH%s: OK (value=%d)", names[ch], test_values[ch]);
        } else {
            ESP_LOGE(TAG, "  ❌ CH%s: FAILED", names[ch]);
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    
    // Выключаем все
    mcp4728_set_all_percent(i2c_num, 0, 0, 0, 0);
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "💡 Check voltages on VOUTA, B, C, D");
    ESP_LOGI(TAG, "   Expected after OFF: A=0V, B=0V, C=0V, D=0V");
    ESP_LOGI(TAG, "   Power Down включен для всех каналов при 0%");
    ESP_LOGI(TAG, "========================================");
}

esp_err_t mcp4728_fast_write_all(i2c_port_t i2c_num, uint16_t v0, uint16_t v1, uint16_t v2, uint16_t v3) {
    // Эта функция не используется, оставлена для совместимости
    return mcp4728_set_all_voltages(i2c_num, v0, v1, v2, v3);
}