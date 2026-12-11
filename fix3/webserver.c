#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "cJSON.h"
#include "webserver.h"
#include "mcp4728.h"
#include "channel_manager.h"   // <-- ЭТАП 2: запись яркости через менеджер каналов
#include "button_manager.h"    // <-- ЭТАП 2: настройка кнопок
#include "analog_input.h"      // <-- ЭТАП 3: аналоговые входы 0-5V / 4-20mA / R
#include "wifi_manager.h"
#include "mqtt_manager.h"
#include "automation.h"
#include "rs485_manager.h"   // <-- NEW

static const char *TAG = "WEBSERVER";
static httpd_handle_t server = NULL;
static dm4_status_t *g_status = NULL;

#include "webserver_pages.h"   // <-- ЭТАП 3: HTML-страницы вынесены сюда


// ============================================
// ОБРАБОТЧИК GET /
// ============================================
static esp_err_t root_get_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> GET %s", req->uri);
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, HTML_PAGE, strlen(HTML_PAGE));
    return ESP_OK;
}

// ============================================
// ОБРАБОТЧИК GET /setup
// ============================================
static esp_err_t setup_get_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> GET %s", req->uri);
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, SETUP_PAGE, strlen(SETUP_PAGE));
    return ESP_OK;
}

// ============================================
// ОБРАБОТЧИК GET /settings
// ============================================
static esp_err_t settings_get_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> GET %s", req->uri);
    mqtt_settings_t settings;
    mqtt_manager_get_settings(&settings);
    char page[2048];
    snprintf(page, sizeof(page), SETTINGS_PAGE,
             settings.enabled ? "checked" : "",
             settings.host,
             (unsigned)settings.port,
             settings.user,
             settings.pass,
             settings.device_name);
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, page, strlen(page));
    return ESP_OK;
}

// ============================================
// ОБРАБОТЧИК GET /automation
// ============================================
static esp_err_t automation_get_page_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> GET %s", req->uri);
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, AUTOMATION_PAGE, strlen(AUTOMATION_PAGE));
    return ESP_OK;
}

// ============================================
// ОБРАБОТЧИК GET /api/automation
// ============================================
static esp_err_t automation_api_get_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> GET %s", req->uri);

    cJSON *root = cJSON_CreateObject();
    cJSON *rules_json = cJSON_AddArrayToObject(root, "rules");

    uint8_t count = automation_get_rule_count();
    for (uint8_t i = 0; i < count; i++) {
        automation_rule_t rule;
        automation_state_t state;
        if (automation_get_rule(i, &rule)) {
            automation_get_state(i, &state);

            cJSON *r = cJSON_CreateObject();
            cJSON_AddNumberToObject(r, "id", i);
            cJSON_AddStringToObject(r, "name", rule.name);
            cJSON_AddBoolToObject(r, "enabled", rule.enabled);
            cJSON_AddBoolToObject(r, "resume_state", rule.resume_state);
            cJSON_AddNumberToObject(r, "sensor_type", rule.sensor_type);
            cJSON_AddNumberToObject(r, "input_channel", rule.input_channel);
            cJSON_AddNumberToObject(r, "condition_type", rule.condition_type);
            cJSON_AddNumberToObject(r, "min_value", rule.min_value);
            cJSON_AddNumberToObject(r, "max_value", rule.max_value);
            cJSON_AddNumberToObject(r, "hysteresis", rule.hysteresis);
            cJSON_AddNumberToObject(r, "output_channel", rule.output_channel);
            cJSON_AddNumberToObject(r, "action", rule.action);
            cJSON_AddNumberToObject(r, "brightness", rule.brightness);
            cJSON_AddNumberToObject(r, "off_delay", rule.off_delay);
            cJSON_AddBoolToObject(r, "condition_met", state.condition_met);
            cJSON_AddBoolToObject(r, "output_active", state.output_active);
            cJSON_AddNumberToObject(r, "last_reading", state.last_reading);
            cJSON_AddItemToArray(rules_json, r);
        }
    }

    cJSON *analog = cJSON_AddArrayToObject(root, "analog");
    if (g_status) {
        for (int i = 0; i < 4; i++) {
            cJSON_AddItemToArray(analog, cJSON_CreateNumber(g_status->analog_inputs[i]));
        }
    } else {
        for (int i = 0; i < 4; i++) {
            cJSON_AddItemToArray(analog, cJSON_CreateNumber(0.0));
        }
    }

    char *json = cJSON_Print(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, json, strlen(json));
    free(json);
    cJSON_Delete(root);
    return ESP_OK;
}

// ============================================
// ОБРАБОТЧИК POST /api/automation
// ============================================
static esp_err_t automation_api_post_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> POST %s", req->uri);

    char buf[512];
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid body");
        return ESP_FAIL;
    }
    buf[ret] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }

    cJSON *id_obj = cJSON_GetObjectItem(root, "id");
    if (!id_obj || !cJSON_IsNumber(id_obj)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing id");
        return ESP_FAIL;
    }

    int id = id_obj->valueint;

    automation_rule_t rule = {0};
    cJSON *item;
    item = cJSON_GetObjectItem(root, "name"); if (item && cJSON_IsString(item)) strncpy(rule.name, item->valuestring, sizeof(rule.name) - 1);
    item = cJSON_GetObjectItem(root, "enabled"); if (item && cJSON_IsBool(item)) rule.enabled = cJSON_IsTrue(item);
    item = cJSON_GetObjectItem(root, "resume_state"); if (item && cJSON_IsBool(item)) rule.resume_state = cJSON_IsTrue(item);
    item = cJSON_GetObjectItem(root, "sensor_type"); if (item && cJSON_IsNumber(item)) rule.sensor_type = item->valueint;
    item = cJSON_GetObjectItem(root, "input_channel"); if (item && cJSON_IsNumber(item)) rule.input_channel = item->valueint;
    item = cJSON_GetObjectItem(root, "condition_type"); if (item && cJSON_IsNumber(item)) rule.condition_type = item->valueint;
    item = cJSON_GetObjectItem(root, "min_value"); if (item && cJSON_IsNumber(item)) rule.min_value = item->valuedouble;
    item = cJSON_GetObjectItem(root, "max_value"); if (item && cJSON_IsNumber(item)) rule.max_value = item->valuedouble;
    item = cJSON_GetObjectItem(root, "hysteresis"); if (item && cJSON_IsNumber(item)) rule.hysteresis = item->valuedouble;
    item = cJSON_GetObjectItem(root, "output_channel"); if (item && cJSON_IsNumber(item)) rule.output_channel = item->valueint;
    item = cJSON_GetObjectItem(root, "action"); if (item && cJSON_IsNumber(item)) rule.action = item->valueint;
    item = cJSON_GetObjectItem(root, "brightness"); if (item && cJSON_IsNumber(item)) rule.brightness = item->valueint;
    item = cJSON_GetObjectItem(root, "off_delay"); if (item && cJSON_IsNumber(item)) rule.off_delay = item->valueint;

    if (id == -1) {
        uint8_t new_id = 0;
        if (!automation_add_rule(&rule, &new_id)) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Max rules reached");
            return ESP_FAIL;
        }
    } else {
        if (!automation_update_rule((uint8_t)id, &rule)) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid rule id");
            return ESP_FAIL;
        }
    }

    cJSON_Delete(root);
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
    return ESP_OK;
}

// ============================================
// ОБРАБОТЧИК DELETE /api/automation/delete
// ============================================
static esp_err_t automation_api_delete_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> DELETE %s", req->uri);

    char query[64] = {0};
    httpd_req_get_url_query_str(req, query, sizeof(query));

    char id_str[8] = {0};
    if (httpd_query_key_value(query, "id", id_str, sizeof(id_str)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing id");
        return ESP_FAIL;
    }

    int id = atoi(id_str);
    if (id < 0 || id >= MAX_AUTOMATION_RULES) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid id");
        return ESP_FAIL;
    }

    if (!automation_delete_rule((uint8_t)id)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Rule not found");
        return ESP_FAIL;
    }

    httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
    return ESP_OK;
}

// ============================================
// URL DECODER
// ============================================
static void url_decode(const char *src, char *dst, size_t dst_size) {
    size_t i = 0, j = 0;
    while (src[i] && j < dst_size - 1) {
        if (src[i] == '+') {
            dst[j++] = ' ';
            i++;
        } else if (src[i] == '%' && src[i+1] && src[i+2]) {
            char hex[3] = {src[i+1], src[i+2], '\0'};
            dst[j++] = (char)strtol(hex, NULL, 16);
            i += 3;
        } else {
            dst[j++] = src[i++];
        }
    }
    dst[j] = '\0';
}

// ============================================
// ОБРАБОТЧИК POST /setup
// ============================================
static esp_err_t setup_post_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> POST %s", req->uri);
    
    char buf[256] = {0};
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    buf[ret] = '\0';
    
    ESP_LOGI(TAG, "Raw form: %s", buf);
    
    char ssid_raw[32] = {0};
    char pass_raw[64] = {0};
    
    char *p = strstr(buf, "ssid=");
    if (p) sscanf(p + 5, "%31[^&]", ssid_raw);
    p = strstr(buf, "pass=");
    if (p) sscanf(p + 5, "%63[^&]", pass_raw);
    
    char ssid[32] = {0};
    char pass[64] = {0};
    url_decode(ssid_raw, ssid, sizeof(ssid));
    url_decode(pass_raw, pass, sizeof(pass));
    
    ESP_LOGI(TAG, "SSID: '%s', Pass: '%s'", ssid, pass);
    
    if (strlen(ssid) == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "SSID is empty");
        return ESP_OK;
    }
    
    wifi_apply_credentials(ssid, pass);
    
    char resp[512];
    snprintf(resp, sizeof(resp),
             "<html><body style='font-family: Arial; background: #1a1a2e; color: #eee; padding: 20px'>"
             "<h3>✅ Credentials Saved!</h3>"
             "<p><b>SSID:</b> %s</p>"
             "<p><b>Password:</b> %s</p>"
             "<p>ESP32 is connecting to the network...</p>"
             "<p>If the IP changes, refresh this page.</p>"
             "</body></html>",
             ssid, pass);
    
    httpd_resp_set_type(req, "text/html; charset=UTF-8");
    httpd_resp_send(req, resp, strlen(resp));
    return ESP_OK;
}

// ============================================
// ОБРАБОТЧИК POST /settings
// ============================================
static esp_err_t settings_post_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> POST %s", req->uri);

    char buf[512] = {0};
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    buf[ret] = '\0';

    mqtt_settings_t settings;
    mqtt_manager_get_settings(&settings);

    char enabled_raw[4] = {0};
    char *p = strstr(buf, "mqtt_enabled=");
    if (p) sscanf(p + 13, "%3[^&]", enabled_raw);
    settings.enabled = (strlen(enabled_raw) > 0);

    char host_raw[64] = {0};
    p = strstr(buf, "mqtt_host=");
    if (p) sscanf(p + 10, "%63[^&]", host_raw);
    url_decode(host_raw, settings.host, sizeof(settings.host));

    char port_raw[8] = {0};
    p = strstr(buf, "mqtt_port=");
    if (p) sscanf(p + 10, "%7[^&]", port_raw);
    int port = atoi(port_raw);
    if (port > 0 && port <= 65535) settings.port = (uint16_t)port;

    char user_raw[32] = {0};
    p = strstr(buf, "mqtt_user=");
    if (p) sscanf(p + 10, "%31[^&]", user_raw);
    url_decode(user_raw, settings.user, sizeof(settings.user));

    char pass_raw[64] = {0};
    p = strstr(buf, "mqtt_pass=");
    if (p) sscanf(p + 10, "%63[^&]", pass_raw);
    url_decode(pass_raw, settings.pass, sizeof(settings.pass));

    char devname_raw[32] = {0};
    p = strstr(buf, "device_name=");
    if (p) sscanf(p + 12, "%31[^&]", devname_raw);
    url_decode(devname_raw, settings.device_name, sizeof(settings.device_name));
    if (settings.device_name[0] == '\0') strcpy(settings.device_name, "DM4");

    mqtt_manager_apply_settings(&settings);

    httpd_resp_set_type(req, "text/html; charset=UTF-8");
    const char *resp = "<html><body style='font-family: Arial; background: #1a1a2e; color: #eee; padding: 20px'>"
                       "<h3>✅ Settings Saved!</h3>"
                       "<p>MQTT: %s</p>"
                       "<p>Host: %s:%u</p>"
                       "<p>Device Name: %s</p>"
                       "<a href='/'>← Back</a>"
                       "</body></html>";
    char out[512];
    snprintf(out, sizeof(out), resp,
             settings.enabled ? "Enabled" : "Disabled",
             settings.host,
             (unsigned)settings.port,
             settings.device_name);
    httpd_resp_send(req, out, strlen(out));
    return ESP_OK;
}

// ============================================
// ОБРАБОТЧИК GET /api/status
// ============================================
static esp_err_t status_get_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> GET %s", req->uri);
    
    if (g_status == NULL) {
        const char *json = "{\"brightness\":[0,0,0,0],\"analog\":[0,0,0,0],\"digital\":[false,false,false,false],\"ip\":\"0.0.0.0\",\"wifi\":false}";
        httpd_resp_set_type(req, "application/json");
        httpd_resp_send(req, json, strlen(json));
        return ESP_OK;
    }
    
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    
    cJSON *brightness = cJSON_CreateArray();
    for (int i = 0; i < 4; i++) {
        cJSON_AddItemToArray(brightness, cJSON_CreateNumber(g_status->brightness[i]));
    }
    cJSON_AddItemToObject(root, "brightness", brightness);
    
    cJSON *analog = cJSON_CreateArray();
    for (int i = 0; i < 4; i++) {
        cJSON_AddItemToArray(analog, cJSON_CreateNumber(g_status->analog_inputs[i]));
    }
    cJSON_AddItemToObject(root, "analog", analog);
    
    cJSON *digital = cJSON_CreateArray();
    for (int i = 0; i < 4; i++) {
        cJSON_AddItemToArray(digital, cJSON_CreateBool(g_status->button_state[i]));
    }
    cJSON_AddItemToObject(root, "digital", digital);
    
    cJSON_AddStringToObject(root, "ip", g_status->ip_address);
    cJSON_AddBoolToObject(root, "wifi", g_status->wifi_connected);
    
    char *response = cJSON_Print(root);
    cJSON_Delete(root);
    
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, response, strlen(response));
    free(response);
    
    return ESP_OK;
}

// ============================================
// ОБРАБОТЧИК POST /api/set
// ============================================
static esp_err_t set_post_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> POST %s", req->uri);
    char buffer[128];
    int ret = httpd_req_recv(req, buffer, sizeof(buffer) - 1);
    
    if (ret <= 0) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    buffer[ret] = '\0';
    
    ESP_LOGI(TAG, "📩 POST received: %s", buffer);
    
    cJSON *root = cJSON_Parse(buffer);
    if (root == NULL) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    
    cJSON *channel_json = cJSON_GetObjectItem(root, "channel");
    cJSON *value_json = cJSON_GetObjectItem(root, "value");
    
    if (!channel_json || !value_json) {
        cJSON_Delete(root);
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    
    int channel = channel_json->valueint;
    int value = value_json->valueint;
    
    if (channel >= 0 && channel < 4 && value >= 0 && value <= 100) {
        // ЭТАП 2: через единый channel_manager (фейд + статус + MQTT state)
        channel_set_level(channel, (float)value, CH_SRC_WEB);
        ESP_LOGI(TAG, "Set CH%d = %d%% (web)", channel, value);
    }
    
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, "{\"status\":\"ok\"}", 14);
    return ESP_OK;
}

// ============================================
// ОБРАБОТЧИК POST /api/set_all
// ============================================
static esp_err_t set_all_post_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> POST %s", req->uri);
    char buffer[128];
    int ret = httpd_req_recv(req, buffer, sizeof(buffer) - 1);
    
    if (ret <= 0) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    buffer[ret] = '\0';
    
    cJSON *root = cJSON_Parse(buffer);
    if (root == NULL) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    
    cJSON *value_json = cJSON_GetObjectItem(root, "value");
    
    if (value_json) {
        int value = value_json->valueint;
        if (value >= 0 && value <= 100) {
            // ЭТАП 2: через единый channel_manager (фейд + статус + MQTT)
            for (int i = 0; i < 4; i++) {
                channel_set_level(i, (float)value, CH_SRC_WEB);
            }
            ESP_LOGI(TAG, "Set ALL channels to %d%% (web)", value);
        }
    }
    
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, "{\"status\":\"ok\"}", 14);
    return ESP_OK;
}

// ============================================
// ОБРАБОТЧИК GET /rs485 (ИСПРАВЛЕННЫЙ)
// ============================================
static esp_err_t rs485_get_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> GET %s", req->uri);

    rs485_config_t cfg;
    rs485_get_config(&cfg);

    const char *slave_sel = cfg.mode == RS485_MODE_SLAVE ? "selected" : "";
    const char *master_sel = cfg.mode == RS485_MODE_MASTER ? "selected" : "";

    char baud_1200[16]   = "", baud_2400[16]   = "", baud_4800[16]   = "";
    char baud_9600[16]   = "", baud_19200[16]  = "", baud_38400[16]  = "";
    char baud_57600[16]  = "", baud_115200[16] = "";

    switch (cfg.baud_rate) {
        case 1200:   strcpy(baud_1200, "selected"); break;
        case 2400:   strcpy(baud_2400, "selected"); break;
        case 4800:   strcpy(baud_4800, "selected"); break;
        case 9600:   strcpy(baud_9600, "selected"); break;
        case 19200:  strcpy(baud_19200, "selected"); break;
        case 38400:  strcpy(baud_38400, "selected"); break;
        case 57600:  strcpy(baud_57600, "selected"); break;
        case 115200: strcpy(baud_115200, "selected"); break;
        default:     strcpy(baud_9600, "selected"); break;
    }

    char page[4096];
    snprintf(page, sizeof(page), RS485_PAGE,
             slave_sel, master_sel,
             baud_1200, baud_2400, baud_4800, baud_9600,
             baud_19200, baud_38400, baud_57600, baud_115200,
             cfg.slave_address, cfg.timeout_ms);

    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, page, strlen(page));
    return ESP_OK;
}

// ============================================
// ОБРАБОТЧИК POST /rs485 (ИСПРАВЛЕННЫЙ)
// ============================================
static esp_err_t rs485_post_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> POST %s", req->uri);

    char buf[256] = {0};
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    buf[ret] = '\0';

    char mode_str[8] = {0};
    char baud_str[8] = {0};
    char addr_str[8] = {0};
    char timeout_str[8] = {0};

    char *p = strstr(buf, "mode=");
    if (p) sscanf(p + 5, "%7[^&]", mode_str);
    p = strstr(buf, "baud=");
    if (p) sscanf(p + 5, "%7[^&]", baud_str);
    p = strstr(buf, "addr=");
    if (p) sscanf(p + 5, "%7[^&]", addr_str);
    p = strstr(buf, "timeout=");
    if (p) sscanf(p + 8, "%7[^&]", timeout_str);

    rs485_config_t cfg;
    rs485_get_config(&cfg);

    cfg.mode = atoi(mode_str) == 1 ? RS485_MODE_MASTER : RS485_MODE_SLAVE;
    cfg.baud_rate = atoi(baud_str);
    cfg.slave_address = (uint8_t)atoi(addr_str);
    cfg.timeout_ms = (uint16_t)atoi(timeout_str);

    if (cfg.slave_address == 0 || cfg.slave_address > 247) {
        cfg.slave_address = 1;
    }
    if (cfg.timeout_ms < 10) cfg.timeout_ms = 10;

    esp_err_t err = rs485_set_config(&cfg);
    if (err != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "text/html; charset=UTF-8");
    const char *resp = "<html><body style='font-family: Arial; background: #1a1a2e; color: #eee; padding: 20px'>"
                       "<h3>✅ RS485 Settings Applied!</h3>"
                       "<p>Mode: %s</p>"
                       "<p>Baud: %lu</p>"
                       "<p>Address: %u</p>"
                       "<p>Timeout: %u ms</p>"
                       "<a href='/'>← Back</a> | <a href='/rs485'>← RS485</a>"
                       "</body></html>";
    char out[512];
    snprintf(out, sizeof(out), resp,
             cfg.mode == RS485_MODE_MASTER ? "Master" : "Slave",
             (unsigned long)cfg.baud_rate,
             (unsigned)cfg.slave_address,
             (unsigned)cfg.timeout_ms);
    httpd_resp_send(req, out, strlen(out));
    return ESP_OK;
}

// GET /api/rs485/status
static esp_err_t rs485_status_get_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> GET %s", req->uri);

    rs485_config_t cfg;
    rs485_get_config(&cfg);

    char json[128];
    snprintf(json, sizeof(json),
             "{\"mode\":%d,\"baud\":%lu,\"addr\":%u,\"frames\":%lu,\"errors\":%lu}",
             cfg.mode, (unsigned long)cfg.baud_rate, (unsigned)cfg.slave_address,
             (unsigned long)rs485_get_frame_count(), (unsigned long)rs485_get_error_count());

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, json, strlen(json));
    return ESP_OK;
}


// POST /api/rs485/read
static esp_err_t rs485_api_read_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> POST %s", req->uri);

    char buf[128];
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid body");
        return ESP_FAIL;
    }
    buf[ret] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }

    cJSON *slave_obj = cJSON_GetObjectItem(root, "slave");
    cJSON *reg_obj   = cJSON_GetObjectItem(root, "reg");
    cJSON *count_obj = cJSON_GetObjectItem(root, "count");

    if (!cJSON_IsNumber(slave_obj) || !cJSON_IsNumber(reg_obj) || !cJSON_IsNumber(count_obj)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing fields");
        return ESP_FAIL;
    }

    uint8_t slave = (uint8_t)slave_obj->valueint;
    uint16_t reg = (uint16_t)reg_obj->valueint;
    uint16_t count = (uint16_t)count_obj->valueint;

    if (count > 125) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Count too high");
        return ESP_FAIL;
    }

    uint16_t values[125];
    esp_err_t err = rs485_master_read_holding(slave, reg, count, values);
    if (err != ESP_OK) {
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_send(req, "{\"error\":\"read failed\"}", 22);
        return ESP_OK;
    }

    cJSON *resp = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(resp, "values");
    for (uint16_t i = 0; i < count; i++) {
        cJSON_AddItemToArray(arr, cJSON_CreateNumber(values[i]));
    }

    char *json = cJSON_Print(resp);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, json, strlen(json));
    free(json);
    cJSON_Delete(resp);
    cJSON_Delete(root);
    return ESP_OK;
}

// POST /api/rs485/write
static esp_err_t rs485_api_write_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> POST %s", req->uri);

    char buf[128];
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid body");
        return ESP_FAIL;
    }
    buf[ret] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }

    cJSON *slave_obj = cJSON_GetObjectItem(root, "slave");
    cJSON *reg_obj   = cJSON_GetObjectItem(root, "reg");
    cJSON *value_obj = cJSON_GetObjectItem(root, "value");

    if (!cJSON_IsNumber(slave_obj) || !cJSON_IsNumber(reg_obj) || !cJSON_IsNumber(value_obj)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing fields");
        return ESP_FAIL;
    }

    uint8_t slave = (uint8_t)slave_obj->valueint;
    uint16_t reg = (uint16_t)reg_obj->valueint;
    uint16_t value = (uint16_t)value_obj->valueint;

    esp_err_t err = rs485_master_write_holding(slave, reg, value);
    if (err != ESP_OK) {
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_send(req, "{\"error\":\"write failed\"}", 23);
        return ESP_OK;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, "{\"status\":\"ok\"}", 14);
    cJSON_Delete(root);
    return ESP_OK;
}

// ============================================
// ЭТАП 2: ОБРАБОТЧИК GET /api/buttons
// Конфигурация событий кнопок + живое состояние
// ============================================
static esp_err_t buttons_api_get_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> GET %s", req->uri);

    btn_action_cfg_t cfg[BTN_COUNT][BTN_EVENT_COUNT];
    button_manager_get_actions(cfg);

    static const char *const ev_names[BTN_EVENT_COUNT] = { "click1", "click2", "click3", "long" };

    cJSON *root = cJSON_CreateObject();
    if (!root) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    cJSON *arr = cJSON_AddArrayToObject(root, "buttons");
    for (int b = 0; b < BTN_COUNT; b++) {
        cJSON *jb = cJSON_CreateObject();
        cJSON_AddNumberToObject(jb, "index", b);

        btn_runtime_t rt;
        if (button_manager_get_runtime((uint8_t)b, &rt)) {
            cJSON_AddBoolToObject(jb, "pressed", rt.pressed);
            cJSON_AddStringToObject(jb, "last_event", rt.last_event);
            cJSON_AddNumberToObject(jb, "last_event_ms", (double)rt.last_event_ms);
        }

        cJSON *acts = cJSON_AddObjectToObject(jb, "actions");
        for (int e = 0; e < BTN_EVENT_COUNT; e++) {
            cJSON *je = cJSON_CreateObject();
            cJSON_AddStringToObject(je, "action", button_manager_action_to_name(cfg[b][e].action));
            cJSON_AddNumberToObject(je, "channel", cfg[b][e].channel);
            cJSON_AddNumberToObject(je, "brightness", cfg[b][e].brightness);
            cJSON_AddItemToObject(acts, ev_names[e], je);
        }
        cJSON_AddItemToArray(arr, jb);
    }

    char *out = cJSON_Print(root);
    cJSON_Delete(root);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, out, strlen(out));
    free(out);
    return ESP_OK;
}

// ============================================
// ЭТАП 2: ОБРАБОТЧИК POST /api/buttons
// {"button":0,"event":"click1","action":"toggle",
//  "channel":0,"brightness":50}
// event:  click1|click2|click3|long
// action: none|toggle|on|off|dim|brightness_set
// ============================================
static esp_err_t buttons_api_post_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> POST %s", req->uri);

    char buffer[192] = {0};
    int ret = httpd_req_recv(req, buffer, sizeof(buffer) - 1);
    if (ret <= 0) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    cJSON *root = cJSON_Parse(buffer);
    if (!root) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    cJSON *btn_j = cJSON_GetObjectItem(root, "button");
    cJSON *ev_j  = cJSON_GetObjectItem(root, "event");
    cJSON *act_j = cJSON_GetObjectItem(root, "action");
    cJSON *ch_j  = cJSON_GetObjectItem(root, "channel");
    cJSON *br_j  = cJSON_GetObjectItem(root, "brightness");

    if (!cJSON_IsNumber(btn_j) || !cJSON_IsString(ev_j) || !cJSON_IsString(act_j) ||
        btn_j->valueint < 0 || btn_j->valueint >= BTN_COUNT) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad fields");
        return ESP_FAIL;
    }

    btn_event_t ev;
    if      (strcmp(ev_j->valuestring, "click1") == 0) ev = BTN_EV_CLICK1;
    else if (strcmp(ev_j->valuestring, "click2") == 0) ev = BTN_EV_CLICK2;
    else if (strcmp(ev_j->valuestring, "click3") == 0) ev = BTN_EV_CLICK3;
    else if (strcmp(ev_j->valuestring, "long")   == 0) ev = BTN_EV_LONG;
    else {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad event");
        return ESP_FAIL;
    }

    btn_action_cfg_t cfg = {0};
    cfg.action     = (uint8_t)button_manager_action_from_name(act_j->valuestring);
    cfg.channel    = cJSON_IsNumber(ch_j) ? (uint8_t)ch_j->valueint : (uint8_t)btn_j->valueint;
    cfg.brightness = cJSON_IsNumber(br_j) ? (uint8_t)br_j->valueint : 50;

    esp_err_t err = button_manager_set_action((uint8_t)btn_j->valueint, ev, &cfg);
    cJSON_Delete(root);

    httpd_resp_set_type(req, "application/json");
    if (err != ESP_OK) {
        httpd_resp_send(req, "{\"status\":\"error\"}", 20);
        return ESP_OK;
    }
    httpd_resp_send(req, "{\"status\":\"ok\"}", 14);
    return ESP_OK;
}

// ============================================
// ЭТАП 2: ОБРАБОТЧИК POST /api/buttons/reset
// Возврат к заводским назначениям кнопок
// ============================================
static esp_err_t buttons_api_reset_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> POST %s", req->uri);
    button_manager_reset_defaults();
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, "{\"status\":\"ok\"}", 14);
    return ESP_OK;
}

// ============================================
// ЭТАП 3: ОБРАБОТЧИК GET /api/analog
// Конфиг + живые значения всех аналоговых входов
// ============================================
static esp_err_t analog_api_get_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> GET %s", req->uri);

    cJSON *root = cJSON_CreateObject();
    if (!root) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    cJSON *arr = cJSON_AddArrayToObject(root, "channels");
    for (int ch = 0; ch < AI_COUNT; ch++) {
        ai_config_t cfg;
        ai_runtime_t rt;
        analog_input_get_config(ch, &cfg);
        analog_input_get_runtime(ch, &rt);

        cJSON *jc = cJSON_CreateObject();
        cJSON_AddNumberToObject(jc, "index", ch);
        cJSON_AddStringToObject(jc, "mode", analog_input_mode_to_name(cfg.mode));
        cJSON_AddStringToObject(jc, "unit", analog_input_unit(cfg.mode));
        cJSON_AddStringToObject(jc, "fault", analog_input_fault_to_name(rt.fault));

        cJSON_AddNumberToObject(jc, "raw_mv", (double)rt.raw_mv);
        cJSON_AddNumberToObject(jc, "value", (double)rt.value);
        cJSON_AddNumberToObject(jc, "percent", (double)rt.percent);

        cJSON *cal = cJSON_AddObjectToObject(jc, "cal");
        cJSON_AddNumberToObject(cal, "raw_low", (double)cfg.raw_low);
        cJSON_AddNumberToObject(cal, "eng_low", (double)cfg.eng_low);
        cJSON_AddNumberToObject(cal, "raw_high", (double)cfg.raw_high);
        cJSON_AddNumberToObject(cal, "eng_high", (double)cfg.eng_high);

        cJSON *map = cJSON_AddObjectToObject(jc, "map");
        cJSON_AddBoolToObject(map, "enabled", cfg.map_enabled);
        cJSON_AddNumberToObject(map, "channel", cfg.map_channel);
        cJSON_AddBoolToObject(map, "invert", cfg.map_invert);
        cJSON_AddNumberToObject(map, "min", (double)cfg.map_min);
        cJSON_AddNumberToObject(map, "max", (double)cfg.map_max);

        cJSON_AddItemToArray(arr, jc);
    }

    char *out = cJSON_Print(root);
    cJSON_Delete(root);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, out, strlen(out));
    free(out);
    return ESP_OK;
}

// ============================================
// ЭТАП 3: ОБРАБОТЧИК POST /api/analog
// Конфиг канала: {"channel":0, "mode":"voltage",
//   "cal":{"raw_low":0,"eng_low":0,"raw_high":5000,"eng_high":5},
//   "map":{"enabled":true,"channel":1,"invert":false,"min":0,"max":5}}
// mode: disabled|voltage|current|resistance
// Все поля кроме channel — необязательные, обновляются только переданные.
// Сброс к заводским: {"channel":0,"reset":true} или {"reset":true}
// ============================================
static esp_err_t analog_api_post_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> POST %s", req->uri);

    char buffer[512] = {0};
    int ret = httpd_req_recv(req, buffer, sizeof(buffer) - 1);
    if (ret <= 0) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    cJSON *root = cJSON_Parse(buffer);
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");
        return ESP_FAIL;
    }

    cJSON *ch_j = cJSON_GetObjectItem(root, "channel");

    // Сброс к заводским (одного канала или всех)
    cJSON *reset_j = cJSON_GetObjectItem(root, "reset");
    if (reset_j && cJSON_IsTrue(reset_j)) {
        analog_input_reset_channel(cJSON_IsNumber(ch_j) ? ch_j->valueint : -1);
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_send(req, "{\"status\":\"ok\"}", 14);
        return ESP_OK;
    }

    if (!cJSON_IsNumber(ch_j) || ch_j->valueint < 0 || ch_j->valueint >= AI_COUNT) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad channel");
        return ESP_FAIL;
    }
    int ch = ch_j->valueint;

    ai_config_t cfg;
    analog_input_get_config(ch, &cfg);

    cJSON *f;
    f = cJSON_GetObjectItem(root, "mode");
    if (f && cJSON_IsString(f)) cfg.mode = (uint8_t)analog_input_mode_from_name(f->valuestring);

    cJSON *cal = cJSON_GetObjectItem(root, "cal");
    if (cal && cJSON_IsObject(cal)) {
        f = cJSON_GetObjectItem(cal, "raw_low");  if (f && cJSON_IsNumber(f)) cfg.raw_low  = (float)f->valuedouble;
        f = cJSON_GetObjectItem(cal, "eng_low");  if (f && cJSON_IsNumber(f)) cfg.eng_low  = (float)f->valuedouble;
        f = cJSON_GetObjectItem(cal, "raw_high"); if (f && cJSON_IsNumber(f)) cfg.raw_high = (float)f->valuedouble;
        f = cJSON_GetObjectItem(cal, "eng_high"); if (f && cJSON_IsNumber(f)) cfg.eng_high = (float)f->valuedouble;
    }

    cJSON *map = cJSON_GetObjectItem(root, "map");
    if (map && cJSON_IsObject(map)) {
        f = cJSON_GetObjectItem(map, "enabled"); if (f && cJSON_IsBool(f))   cfg.map_enabled = cJSON_IsTrue(f);
        f = cJSON_GetObjectItem(map, "channel"); if (f && cJSON_IsNumber(f) && f->valueint >= 0 && f->valueint < AI_COUNT) cfg.map_channel = (uint8_t)f->valueint;
        f = cJSON_GetObjectItem(map, "invert");  if (f && cJSON_IsBool(f))   cfg.map_invert = cJSON_IsTrue(f);
        f = cJSON_GetObjectItem(map, "min");     if (f && cJSON_IsNumber(f)) cfg.map_min = (float)f->valuedouble;
        f = cJSON_GetObjectItem(map, "max");     if (f && cJSON_IsNumber(f)) cfg.map_max = (float)f->valuedouble;
    }

    esp_err_t err = analog_input_set_config(ch, &cfg);
    cJSON_Delete(root);

    httpd_resp_set_type(req, "application/json");
    if (err != ESP_OK) {
        httpd_resp_send(req, "{\"status\":\"error\"}", 20);
        return ESP_OK;
    }
    httpd_resp_send(req, "{\"status\":\"ok\"}", 14);
    return ESP_OK;
}

// ============================================
// ЭТАП 3: ОБРАБОТЧИК POST /api/analog/calibrate
// Захват калибровочной точки из ТЕКУЩЕГО показания:
//   {"channel":0,"point":"low","eng_value":0.0}
//   {"channel":0,"point":"high","eng_value":5.0}
// point: low|high; eng_value — необязательно (по умолчанию
// остаётся прежнее инженерное значение точки).
// Порядок калибровки: подать нижний сигнал -> point=low,
// подать верхний сигнал -> point=high.
// ============================================
static esp_err_t analog_api_calibrate_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, ">>> POST %s", req->uri);

    char buffer[160] = {0};
    int ret = httpd_req_recv(req, buffer, sizeof(buffer) - 1);
    if (ret <= 0) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    cJSON *root = cJSON_Parse(buffer);
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");
        return ESP_FAIL;
    }

    cJSON *ch_j = cJSON_GetObjectItem(root, "channel");
    cJSON *pt_j = cJSON_GetObjectItem(root, "point");
    cJSON *ev_j = cJSON_GetObjectItem(root, "eng_value");

    if (!cJSON_IsNumber(ch_j) || ch_j->valueint < 0 || ch_j->valueint >= AI_COUNT ||
        !cJSON_IsString(pt_j)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad fields");
        return ESP_FAIL;
    }

    bool high_point;
    if      (strcmp(pt_j->valuestring, "low")  == 0) high_point = false;
    else if (strcmp(pt_j->valuestring, "high") == 0) high_point = true;
    else {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad point");
        return ESP_FAIL;
    }

    float eng_value = NAN;   // не передано — оставить прежнее значение
    if (ev_j && cJSON_IsNumber(ev_j)) eng_value = (float)ev_j->valuedouble;

    esp_err_t err = analog_input_capture_point(ch_j->valueint, high_point, eng_value);
    cJSON_Delete(root);

    httpd_resp_set_type(req, "application/json");
    if (err != ESP_OK) {
        httpd_resp_send(req, "{\"status\":\"error\"}", 20);
        return ESP_OK;
    }
    httpd_resp_send(req, "{\"status\":\"ok\"}", 14);
    return ESP_OK;
}

// ============================================
// CORS
// ============================================
static esp_err_t options_handler(httpd_req_t *req) {
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type");
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

// ============================================
// ЗАПУСК ВЕБ-СЕРВЕРА
// ============================================
void webserver_start(void) {
    if (server != NULL) {
        ESP_LOGW(TAG, "Webserver already running");
        return;
    }
    
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.lru_purge_enable = true;
    config.max_uri_handlers = 27;   // ЭТАП 3: +3 обработчика /api/analog (было 24)
    config.stack_size = 8192;
    config.core_id = 0;
    
    if (httpd_start(&server, &config) == ESP_OK) {
        httpd_uri_t uri_root = {
            .uri       = "/",
            .method    = HTTP_GET,
            .handler   = root_get_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_root);
        
        httpd_uri_t uri_setup_get = {
            .uri       = "/setup",
            .method    = HTTP_GET,
            .handler   = setup_get_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_setup_get);
        
        httpd_uri_t uri_setup_post = {
            .uri       = "/setup",
            .method    = HTTP_POST,
            .handler   = setup_post_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_setup_post);
        
        httpd_uri_t uri_settings_get = {
            .uri       = "/settings",
            .method    = HTTP_GET,
            .handler   = settings_get_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_settings_get);
        
        httpd_uri_t uri_settings_post = {
            .uri       = "/settings",
            .method    = HTTP_POST,
            .handler   = settings_post_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_settings_post);
        
        httpd_uri_t uri_automation_get = {
            .uri       = "/automation",
            .method    = HTTP_GET,
            .handler   = automation_get_page_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_automation_get);
        
        httpd_uri_t uri_automation_api_get = {
            .uri       = "/api/automation",
            .method    = HTTP_GET,
            .handler   = automation_api_get_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_automation_api_get);
        
        httpd_uri_t uri_automation_api_post = {
            .uri       = "/api/automation",
            .method    = HTTP_POST,
            .handler   = automation_api_post_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_automation_api_post);
        
        httpd_uri_t uri_automation_delete = {
            .uri       = "/api/automation/delete",
            .method    = HTTP_DELETE,
            .handler   = automation_api_delete_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_automation_delete);
        
        // RS485 handlers
        httpd_uri_t uri_rs485_get = {
            .uri       = "/rs485",
            .method    = HTTP_GET,
            .handler   = rs485_get_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_rs485_get);
        
        httpd_uri_t uri_rs485_post = {
            .uri       = "/rs485",
            .method    = HTTP_POST,
            .handler   = rs485_post_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_rs485_post);
        
        httpd_uri_t uri_rs485_status = {
            .uri       = "/api/rs485/status",
            .method    = HTTP_GET,
            .handler   = rs485_status_get_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_rs485_status);
                
                httpd_uri_t uri_rs485_read = {
                            .uri       = "/api/rs485/read",
                            .method    = HTTP_POST,
                            .handler   = rs485_api_read_handler,
                            .user_ctx  = NULL
                        };
                        httpd_register_uri_handler(server, &uri_rs485_read);
                        
                        httpd_uri_t uri_rs485_write = {
                            .uri       = "/api/rs485/write",
                            .method    = HTTP_POST,
                            .handler   = rs485_api_write_handler,
                            .user_ctx  = NULL
                        };
                        httpd_register_uri_handler(server, &uri_rs485_write);
        
        httpd_uri_t uri_status = {
            .uri       = "/api/status",
            .method    = HTTP_GET,
            .handler   = status_get_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_status);
        
        httpd_uri_t uri_set = {
            .uri       = "/api/set",
            .method    = HTTP_POST,
            .handler   = set_post_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_set);
        
        httpd_uri_t uri_set_all = {
            .uri       = "/api/set_all",
            .method    = HTTP_POST,
            .handler   = set_all_post_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_set_all);

        // ЭТАП 2: настройка кнопок/входов
        httpd_uri_t uri_buttons_get = {
            .uri       = "/api/buttons",
            .method    = HTTP_GET,
            .handler   = buttons_api_get_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_buttons_get);

        httpd_uri_t uri_buttons_post = {
            .uri       = "/api/buttons",
            .method    = HTTP_POST,
            .handler   = buttons_api_post_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_buttons_post);

        httpd_uri_t uri_buttons_reset = {
            .uri       = "/api/buttons/reset",
            .method    = HTTP_POST,
            .handler   = buttons_api_reset_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_buttons_reset);

        // ЭТАП 3: настройка/калибровка аналоговых входов
        httpd_uri_t uri_analog_get = {
            .uri       = "/api/analog",
            .method    = HTTP_GET,
            .handler   = analog_api_get_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_analog_get);

        httpd_uri_t uri_analog_post = {
            .uri       = "/api/analog",
            .method    = HTTP_POST,
            .handler   = analog_api_post_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_analog_post);

        httpd_uri_t uri_analog_cal = {
            .uri       = "/api/analog/calibrate",
            .method    = HTTP_POST,
            .handler   = analog_api_calibrate_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_analog_cal);

        httpd_uri_t uri_options = {
            .uri       = "/*",
            .method    = HTTP_OPTIONS,
            .handler   = options_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &uri_options);
        
        ESP_LOGI(TAG, "✅ Webserver started on port %d", config.server_port);
    } else {
        ESP_LOGE(TAG, "Failed to start webserver");
    }
}

void webserver_update_status(dm4_status_t *status) {
    g_status = status;
}

bool webserver_is_running(void) {
    return server != NULL;
}
