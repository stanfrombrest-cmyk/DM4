#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_mac.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "driver/i2c.h"

#include "wifi_manager.h"
#include "webserver.h"
#include "i2c_lock.h"
#include "mcp4728.h"
#include "ads1115.h"
#include "pcf8574.h"
#include "oled_display.h"
#include "ethernet_manager.h"
#include "mqtt_manager.h"
#include "automation.h"
#include "rs485_manager.h"

static const char *TAG = "DM4_MAIN";

static dm4_status_t g_dm4_status = {
    .brightness     = {0, 0, 0, 0},
    .button_state   = {false, false, false, false},
    .analog_inputs  = {0.0f, 0.0f, 0.0f, 0.0f},
    .wifi_connected = false,
    .ip_address     = "0.0.0.0",
};

static bool wifi_paused_by_ethernet = false;

static void network_fallback_update(void)
{
    if (ethernet_is_connected()) {
        if (!wifi_paused_by_ethernet) {
            wifi_manager_stop();
            wifi_paused_by_ethernet = true;
            ESP_LOGI(TAG, "Ethernet active -> WiFi stopped");
        }
    } else {
        if (wifi_paused_by_ethernet) {
            wifi_manager_start();
            wifi_paused_by_ethernet = false;
            ESP_LOGI(TAG, "Ethernet inactive -> WiFi restarted");
        }
    }
}

static void update_status_from_hardware(void)
{
    g_dm4_status.wifi_connected = wifi_is_connected();
    if (g_dm4_status.wifi_connected) {
        strncpy(g_dm4_status.ip_address, wifi_get_ip(), sizeof(g_dm4_status.ip_address) - 1);
        g_dm4_status.ip_address[sizeof(g_dm4_status.ip_address) - 1] = '\0';
    } else {
        strcpy(g_dm4_status.ip_address, "0.0.0.0");
    }

    if (ethernet_is_connected()) {
        strncpy(g_dm4_status.ip_address, ethernet_get_ip(), sizeof(g_dm4_status.ip_address) - 1);
        g_dm4_status.ip_address[sizeof(g_dm4_status.ip_address) - 1] = '\0';
        g_dm4_status.wifi_connected = false;
    }

    char wifi_ip[16] = "";
    char eth_ip[16]   = "";

    if (wifi_is_connected()) {
        strncpy(wifi_ip, wifi_get_ip(), sizeof(wifi_ip) - 1);
        wifi_ip[sizeof(wifi_ip) - 1] = '\0';
    }

    if (ethernet_is_connected()) {
        strncpy(eth_ip, ethernet_get_ip(), sizeof(eth_ip) - 1);
        eth_ip[sizeof(eth_ip) - 1] = '\0';
    }

    oled_show_ip(wifi_ip, eth_ip);

    g_dm4_status.analog_inputs[0] = ads1115_read_voltage(I2C_NUM_0, ADS1115_CHANNEL_0);
    g_dm4_status.analog_inputs[1] = ads1115_read_voltage(I2C_NUM_0, ADS1115_CHANNEL_1);
    g_dm4_status.analog_inputs[2] = ads1115_read_voltage(I2C_NUM_0, ADS1115_CHANNEL_2);
    g_dm4_status.analog_inputs[3] = ads1115_read_voltage(I2C_NUM_0, ADS1115_CHANNEL_3);

    // PCF8574: читаем все 4 входа ОДНОЙ транзакцией
    // (раньше было 4 отдельных чтения — вчетверо дольше держали шину)
    uint8_t pcf = pcf8574_read_all(I2C_NUM_0);
    // Входы сухие контакты через оптрон: активный уровень — 0
    g_dm4_status.button_state[0] = ((pcf & 0x01) == 0);
    g_dm4_status.button_state[1] = ((pcf & 0x02) == 0);
    g_dm4_status.button_state[2] = ((pcf & 0x04) == 0);
    g_dm4_status.button_state[3] = ((pcf & 0x08) == 0);
}

static void status_update_task(void *pv)
{
    uint32_t mqtt_counter = 0;
    while (1) {
        update_status_from_hardware();
        network_fallback_update();

        // Обработка автоматизации на основе аналоговых входов
        automation_process(g_dm4_status.analog_inputs);

        mqtt_counter++;
        if (mqtt_counter >= 4) {
            mqtt_counter = 0;
            mqtt_manager_publish_status(&g_dm4_status);
        }

        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "==========================================");
    ESP_LOGI(TAG, "KinCony DM4 - ESP-IDF");
    ESP_LOGI(TAG, "==========================================");

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    // I2C-шина и мьютекс — до любых драйверов на шине
    i2c_lock_init();

    wifi_manager_start();

    ethernet_init();

    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char mac_str[18];
    snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    mqtt_manager_init(mac_str);

    oled_init(I2C_NUM_0);
    mcp4728_init(I2C_NUM_0);
    pcf8574_init(I2C_NUM_0);
    ads1115_init(I2C_NUM_0);

    // Инициализация автоматизации
    automation_set_status_ptr(&g_dm4_status);
    automation_init();

    // Инициализация RS485
    rs485_set_status_ptr(&g_dm4_status);
    rs485_init();

    webserver_start();
    webserver_update_status(&g_dm4_status);

    mqtt_manager_start(&g_dm4_status);

    xTaskCreate(status_update_task, "status_update", 4096, NULL, 5, NULL);

    ESP_LOGI(TAG, "==========================================");
    ESP_LOGI(TAG, "DM4 ready!");
    ESP_LOGI(TAG, "==========================================");
}
