#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "cJSON.h"
#include "webserver.h"
#include "mcp4728.h"
#include "channel_manager.h"   // <-- ЭТАП 2: запись яркости через менеджер каналов
#include "button_manager.h"    // <-- ЭТАП 2: настройка кнопок
#include "wifi_manager.h"
#include "mqtt_manager.h"
#include "automation.h"
#include "rs485_manager.h"   // <-- NEW

static const char *TAG = "WEBSERVER";
static httpd_handle_t server = NULL;
static dm4_status_t *g_status = NULL;

// ============================================
// HTML-СТРАНИЦА (главная)
// ============================================
static const char* HTML_PAGE = 
"<!DOCTYPE html>"
"<html>"
"<head>"
"<meta charset='UTF-8'>"
"<meta name='viewport' content='width=device-width, initial-scale=1.0'>"
"<title>KinCony DM4 Controller</title>"
"<style>"
"body { font-family: Arial, sans-serif; margin: 20px; background: #1a1a2e; color: #eee; }"
".container { max-width: 800px; margin: 0 auto; }"
".card { background: #16213e; border-radius: 10px; padding: 20px; margin: 10px 0; box-shadow: 0 4px 6px rgba(0,0,0,0.3); }"
".channel { display: flex; align-items: center; margin: 10px 0; padding: 10px; background: #0f3460; border-radius: 5px; }"
".channel-label { width: 60px; font-weight: bold; color: #4fc3f7; }"
".slider { flex: 1; margin: 0 15px; cursor: pointer; height: 8px; border-radius: 4px; background: #333; }"
".slider::-webkit-slider-thumb { -webkit-appearance: none; appearance: none; width: 20px; height: 20px; border-radius: 50%; background: #4fc3f7; cursor: pointer; }"
".slider::-moz-range-thumb { width: 20px; height: 20px; border-radius: 50%; background: #4fc3f7; cursor: pointer; }"
".value { width: 60px; text-align: right; font-size: 18px; color: #4fc3f7; }"
".btn { background: #e94560; color: white; border: none; padding: 10px 20px; border-radius: 5px; cursor: pointer; font-size: 16px; margin: 5px; }"
".btn:hover { background: #c73d54; }"
".btn-on { background: #4CAF50; }"
".btn-on:hover { background: #45a049; }"
".status { color: #aaa; font-size: 14px; }"
".status-online { color: #4CAF50; }"
".input-value { color: #ffd54f; font-size: 14px; }"
".input-label { color: #aaa; }"
".info { color: #4fc3f7; font-size: 12px; margin-top: 10px; }"
".digital-on { color: #4CAF50; font-weight: bold; }"
".digital-off { color: #e94560; font-weight: bold; }"
".digital-row { display: flex; gap: 20px; flex-wrap: wrap; margin: 5px 0; }"
".digital-item { background: #0f3460; padding: 5px 15px; border-radius: 5px; }"
".setup-link { background: #0f3460; padding: 10px 15px; border-radius: 5px; text-align: center; margin-top: 10px; }"
".setup-link a { color: #4fc3f7; text-decoration: none; font-weight: bold; margin: 0 5px; }"
".setup-link a:hover { text-decoration: underline; }"
"</style>"
"</head>"
"<body>"
"<div class='container'>"
"<h1>🎚️ KinCony DM4 Controller</h1>"
"<div class='card'>"
"<h3>📶 Wi-Fi Status: <span id='wifi-status' class='status-online'>Connected</span></h3>"
"<p>IP: <span id='ip-address'>192.168.1.xxx</span></p>"
"<p class='info'>💡 All 4 channels are active | Buttons: P0-P3</p>"
"</div>"
"<div class='card'>"
"<h3>🔆 Output Channels</h3>"
"<div class='channel'>"
"<span class='channel-label'>CH A</span>"
"<input type='range' class='slider' id='slider0' min='0' max='100' value='0' oninput='updateChannel(0, this.value)'>"
"<span class='value' id='value0'>0%</span>"
"</div>"
"<div class='channel'>"
"<span class='channel-label'>CH B</span>"
"<input type='range' class='slider' id='slider1' min='0' max='100' value='0' oninput='updateChannel(1, this.value)'>"
"<span class='value' id='value1'>0%</span>"
"</div>"
"<div class='channel'>"
"<span class='channel-label'>CH C</span>"
"<input type='range' class='slider' id='slider2' min='0' max='100' value='0' oninput='updateChannel(2, this.value)'>"
"<span class='value' id='value2'>0%</span>"
"</div>"
"<div class='channel'>"
"<span class='channel-label'>CH D</span>"
"<input type='range' class='slider' id='slider3' min='0' max='100' value='0' oninput='updateChannel(3, this.value)'>"
"<span class='value' id='value3'>0%</span>"
"</div>"
"<button class='btn btn-on' onclick='setAll(100)'>ON ALL</button>"
"<button class='btn' onclick='setAll(0)'>OFF ALL</button>"
"</div>"
"<div class='card'>"
"<h3>📊 Analog Inputs</h3>"
"<div><span class='input-label'>A0 (0-5V): </span><span class='input-value' id='analog0'>0.000V</span></div>"
"<div><span class='input-label'>A1 (0-5V): </span><span class='input-value' id='analog1'>0.000V</span></div>"
"<div><span class='input-label'>A2 (4-20mA): </span><span class='input-value' id='analog2'>0.000V</span></div>"
"<div><span class='input-label'>A3 (4-20mA): </span><span class='input-value' id='analog3'>0.000V</span></div>"
"</div>"
"<div class='card'>"
"<h3>🔘 Digital Inputs (Buttons)</h3>"
"<div class='digital-row'>"
"<div class='digital-item'><span class='input-label'>P0 (Button 1): </span><span id='digital0' class='digital-off'>OFF</span></div>"
"<div class='digital-item'><span class='input-label'>P1 (Button 2): </span><span id='digital1' class='digital-off'>OFF</span></div>"
"<div class='digital-item'><span class='input-label'>P2 (Button 3): </span><span id='digital2' class='digital-off'>OFF</span></div>"
"<div class='digital-item'><span class='input-label'>P3 (Button 4): </span><span id='digital3' class='digital-off'>OFF</span></div>"
"</div>"
"<p class='info'>💡 Press buttons P0-P3 to cycle brightness: 0% → 30% → 60% → 90% → 0%</p>"
"</div>"
"<div class='setup-link'>"
"<a href='/setup'>⚙️ Wi-Fi Setup</a> | <a href='/settings'>🔧 MQTT & Device</a> | <a href='/automation'>🤖 Automation</a> | <a href='/rs485'>📡 RS485</a>"
"</div>"
"</div>"
"<script>"
"function updateChannel(ch, value) {"
"    document.getElementById('value' + ch).textContent = value + '%';"
"    fetch('/api/set', {"
"        method: 'POST',"
"        headers: { 'Content-Type': 'application/json' },"
"        body: JSON.stringify({ channel: ch, value: parseInt(value) })"
"    }).catch(err => console.log('Error:', err));"
"}"
"function setAll(value) {"
"    for (let i = 0; i < 4; i++) {"
"        document.getElementById('slider' + i).value = value;"
"        document.getElementById('value' + i).textContent = value + '%';"
"    }"
"    fetch('/api/set_all', {"
"        method: 'POST',"
"        headers: { 'Content-Type': 'application/json' },"
"        body: JSON.stringify({ value: parseInt(value) })"
"    }).catch(err => console.log('Error:', err));"
"}"
"function updateStatus() {"
"    fetch('/api/status').then(r => r.json()).then(data => {"
"        for (let i = 0; i < 4; i++) {"
"            document.getElementById('slider' + i).value = data.brightness[i];"
"            document.getElementById('value' + i).textContent = data.brightness[i] + '%';"
"        }"
"        document.getElementById('analog0').textContent = data.analog[0].toFixed(3) + 'V';"
"        document.getElementById('analog1').textContent = data.analog[1].toFixed(3) + 'V';"
"        document.getElementById('analog2').textContent = data.analog[2].toFixed(3) + 'V';"
"        document.getElementById('analog3').textContent = data.analog[3].toFixed(3) + 'V';"
"        for (let i = 0; i < 4; i++) {"
"            const el = document.getElementById('digital' + i);"
"            if (data.digital[i]) {"
"                el.textContent = 'ON';"
"                el.className = 'digital-on';"
"            } else {"
"                el.textContent = 'OFF';"
"                el.className = 'digital-off';"
"            }"
"        }"
"        document.getElementById('ip-address').textContent = data.ip;"
"        document.getElementById('wifi-status').textContent = data.wifi ? 'Connected' : 'Disconnected';"
"        document.getElementById('wifi-status').className = data.wifi ? 'status-online' : 'status';"
"    }).catch(err => console.log('Status error:', err));"
"}"
"setInterval(updateStatus, 500);"
"</script>"
"</body>"
"</html>";

// ============================================
// HTML-СТРАНИЦА НАСТРОЙКИ WIFI
// ============================================
static const char* SETUP_PAGE = 
"<!DOCTYPE html>"
"<html>"
"<head>"
"<meta charset='UTF-8'>"
"<meta name='viewport' content='width=device-width, initial-scale=1.0'>"
"<title>Wi-Fi Setup</title>"
"<style>"
"body { font-family: Arial, sans-serif; margin: 20px; background: #1a1a2e; color: #eee; }"
".container { max-width: 400px; margin: 0 auto; }"
".card { background: #16213e; border-radius: 10px; padding: 20px; margin: 10px 0; box-shadow: 0 4px 6px rgba(0,0,0,0.3); }"
"label { display: block; margin: 10px 0 5px; }"
"input[type='text'], input[type='password'] { width: 100%; padding: 8px; margin: 5px 0 15px; border-radius: 5px; border: none; }"
".btn { background: #4CAF50; color: white; border: none; padding: 10px 20px; border-radius: 5px; cursor: pointer; font-size: 16px; width: 100%; }"
".btn:hover { background: #45a049; }"
"a { color: #4fc3f7; text-decoration: none; }"
"</style>"
"</head>"
"<body>"
"<div class='container'>"
"<h1>⚙️ Wi-Fi Setup</h1>"
"<div class='card'>"
"<form action='/setup' method='POST'>"
"<label>SSID (имя сети):</label>"
"<input type='text' name='ssid' required placeholder='Введите имя Wi-Fi'>"
"<label>Пароль:</label>"
"<input type='password' name='pass' required placeholder='Введите пароль'>"
"<button class='btn' type='submit'>Сохранить и подключиться</button>"
"</form>"
"<p><a href='/'>← Вернуться на главную</a></p>"
"</div>"
"</div>"
"</body>"
"</html>";

// ============================================
// HTML-СТРАНИЦА НАСТРОЕК MQTT + DEVICE
// ============================================
static const char* SETTINGS_PAGE = 
"<!DOCTYPE html>"
"<html>"
"<head>"
"<meta charset='UTF-8'>"
"<meta name='viewport' content='width=device-width, initial-scale=1.0'>"
"<title>MQTT & Device Settings</title>"
"<style>"
"body { font-family: Arial, sans-serif; margin: 20px; background: #1a1a2e; color: #eee; }"
".container { max-width: 420px; margin: 0 auto; }"
".card { background: #16213e; border-radius: 10px; padding: 20px; margin: 10px 0; box-shadow: 0 4px 6px rgba(0,0,0,0.3); }"
"label { display: block; margin: 10px 0 5px; }"
"input[type='text'], input[type='password'], input[type='number'] { width: 100%; padding: 8px; margin: 5px 0 15px; border-radius: 5px; border: none; }"
".btn { background: #4CAF50; color: white; border: none; padding: 10px 20px; border-radius: 5px; cursor: pointer; font-size: 16px; width: 100%; }"
".btn:hover { background: #45a049; }"
"a { color: #4fc3f7; text-decoration: none; }"
"</style>"
"</head>"
"<body>"
"<div class='container'>"
"<h1>🔧 MQTT & Device Settings</h1>"
"<div class='card'>"
"<form action='/settings' method='POST'>"
"<label><input type='checkbox' name='mqtt_enabled' value='1' %s> Включить MQTT</label>"
"<label style='margin-top:15px;'>MQTT Host:</label>"
"<input type='text' name='mqtt_host' value='%s'>"
"<label>MQTT Port:</label>"
"<input type='number' name='mqtt_port' value='%u'>"
"<label>Username:</label>"
"<input type='text' name='mqtt_user' value='%s'>"
"<label>Password:</label>"
"<input type='password' name='mqtt_pass' value='%s'>"
"<label>Название устройства (в HA):</label>"
"<input type='text' name='device_name' value='%s'>"
"<button class='btn' type='submit'>Сохранить и применить</button>"
"</form>"
"<p><a href='/'>← Вернуться на главную</a></p>"
"</div>"
"</div>"
"</body>"
"</html>";

// ============================================
// HTML-СТРАНИЦА АВТОМАТИЗАЦИИ
// ============================================
static const char* AUTOMATION_PAGE = 
"<!DOCTYPE html>"
"<html>"
"<head>"
"<meta charset='UTF-8'>"
"<meta name='viewport' content='width=device-width, initial-scale=1.0'>"
"<title>Automation Settings</title>"
"<style>"
"body { font-family: Arial, sans-serif; margin: 20px; background: #1a1a2e; color: #eee; }"
".container { max-width: 800px; margin: 0 auto; }"
".card { background: #16213e; border-radius: 10px; padding: 20px; margin: 10px 0; box-shadow: 0 4px 6px rgba(0,0,0,0.3); }"
".rule-card { background: #0f3460; border-radius: 8px; padding: 15px; margin: 10px 0; cursor: pointer; }"
".rule-card.expanded { cursor: default; }"
".rule-header { display: flex; justify-content: space-between; align-items: center; }"
".rule-name { font-size: 18px; font-weight: bold; color: #4fc3f7; }"
".rule-summary { color: #aaa; font-size: 14px; margin-top: 5px; }"
".rule-status { font-size: 14px; margin-top: 10px; }"
".status-true { color: #4CAF50; font-weight: bold; }"
".status-false { color: #e94560; font-weight: bold; }"
".rule-form { display: none; margin-top: 15px; }"
".rule-card.expanded .rule-form { display: block; }"
"label { display: block; margin: 10px 0 5px; font-size: 14px; }"
"select, input[type='text'], input[type='number'] { width: 100%; padding: 8px; margin: 5px 0; border-radius: 5px; border: none; background: #1a1a2e; color: #eee; }"
".btn { background: #4CAF50; color: white; border: none; padding: 10px 20px; border-radius: 5px; cursor: pointer; font-size: 14px; margin: 10px 5px 0 0; }"
".btn:hover { background: #45a049; }"
".btn-off { background: #e94560; }"
".btn-add { background: #4fc3f7; color: #1a1a2e; }"
"a { color: #4fc3f7; text-decoration: none; }"
"</style>"
"</head>"
"<body>"
"<div class='container'>"
"<h1>🤖 Автоматизация</h1>"
"<div id='rules-container'></div>"
"<button class='btn btn-add' onclick='addNewRule()'>➕ Добавить правило</button>"
"<p><a href='/'>← Вернуться на главную</a></p>"
"</div>"
"<script>"
"let analogValues = [0,0,0,0];"
""
"async function loadAll() {"
"    const res = await fetch('/api/automation');"
"    const data = await res.json();"
"    analogValues = data.analog || [0,0,0,0];"
""
"    const container = document.getElementById('rules-container');"
"    container.innerHTML = '';"
""
"    if (data.rules.length === 0) {"
"        container.innerHTML = '<p>Пока нет правил. Нажмите «Добавить правило».</p>';"
"        return;"
"    }"
""
"    data.rules.forEach(rule => {"
"        container.appendChild(createRuleCard(rule, true));"
"    });"
"}"
""
"function createRuleCard(rule, collapsed) {"
"    const isNew = (rule.id === -1);"
"    const suffix = isNew ? 'new' : rule.id;"
"    const cardId = isNew ? 'rule-card-new' : 'rule-card-' + rule.id;"
""
"    const card = document.createElement('div');"
"    card.className = 'rule-card' + (collapsed ? '' : ' expanded');"
"    card.id = cardId;"
""
"    const summary = rule.enabled ? 'Вкл.' : 'Выкл.';"
"    const status = rule.condition_met ? 'ВЫПОЛНЕНО' : 'НЕ ВЫПОЛНЕНО';"
"    const output = rule.output_active ? 'АКТИВЕН' : 'ВЫКЛ';"
""
"    card.innerHTML = `"
"        <div class='rule-header' onclick='toggleCard(${isNew ? "\"'new'\"" : rule.id})'>"
"            <span class='rule-name'>${rule.name || 'Без названия'}</span>"
"            <span>${rule.enabled ? '🟢' : '⚪'}</span>"
"        </div>"
"        <div class='rule-summary'>"
"            ${rule.sensor_type == 0 ? 'Движение' : 'Температура'} · Канал A${rule.input_channel + 1} → ch${rule.output_channel + 1}"
"            <br>${summary} · Статус: <span class='${rule.condition_met ? 'status-true' : 'status-false'}'>${status}</span> · Выход: ${output}"
"        </div>"
"        <div class='rule-form'>"
"            <label>Название: <input type='text' id='name-${suffix}' value='${rule.name || ''}'></label>"
"            <label><input type='checkbox' id='en-${suffix}' ${rule.enabled ? 'checked' : ''}> Включено</label>"
"            <label><input type='checkbox' id='rs-${suffix}' ${rule.resume_state ? 'checked' : ''}> Восстанавливать состояние</label>"
"            <label>Тип датчика:"
"                <select id='stype-${suffix}' onchange='updateSensorType(\"${suffix}\")'>"
"                    <option value='0' ${rule.sensor_type == 0 ? 'selected' : ''}>Движение</option>"
"                    <option value='1' ${rule.sensor_type == 1 ? 'selected' : ''}>Температура</option>"
"                </select>"
"            </label>"
"            <label>Вход:"
"                <select id='inp-${suffix}' onchange='updateAnalog(\"${suffix}\")'>"
"                    <option value='0' ${rule.input_channel == 0 ? 'selected' : ''}>A0 (значение: <span id='analog-val-${suffix}-0'>${analogValues[0] ? analogValues[0].toFixed(3) : '0.000'}</span> В)</option>"
"                    <option value='1' ${rule.input_channel == 1 ? 'selected' : ''}>A1 (значение: <span id='analog-val-${suffix}-1'>${analogValues[1] ? analogValues[1].toFixed(3) : '0.000'}</span> В)</option>"
"                    <option value='2' ${rule.input_channel == 2 ? 'selected' : ''}>A2 (значение: <span id='analog-val-${suffix}-2'>${analogValues[2] ? analogValues[2].toFixed(3) : '0.000'}</span> В)</option>"
"                    <option value='3' ${rule.input_channel == 3 ? 'selected' : ''}>A3 (значение: <span id='analog-val-${suffix}-3'>${analogValues[3] ? analogValues[3].toFixed(3) : '0.000'}</span> В)</option>"
"                </select>"
"            </label>"
"            <label>Условие:"
"                <select id='cond-${suffix}'>"
"                    <option value='0' ${rule.condition_type == 0 ? 'selected' : ''}>В диапазоне</option>"
"                    <option value='1' ${rule.condition_type == 1 ? 'selected' : ''}>Больше</option>"
"                    <option value='2' ${rule.condition_type == 2 ? 'selected' : ''}>Меньше</option>"
"                    <option value='3' ${rule.condition_type == 3 ? 'selected' : ''}>Равно</option>"
"                </select>"
"            </label>"
"            <div style='display:flex; gap:10px;'>"
"                <div style='flex:1'>"
"                    <label>Мин./порог: <input type='number' step='0.01' id='min-${suffix}' value='${rule.min_value}'></label>"
"                </div>"
"                <div style='flex:1'>"
"                    <label>Макс.: <input type='number' step='0.01' id='max-${suffix}' value='${rule.max_value}'></label>"
"                </div>"
"            </div>"
"            <label>Гистерезис: <input type='number' step='0.01' id='hys-${suffix}' value='${rule.hysteresis}'></label>"
"            <label>Выходной канал:"
"                <select id='chout-${suffix}'>"
"                    <option value='0' ${rule.output_channel == 0 ? 'selected' : ''}>ch1</option>"
"                    <option value='1' ${rule.output_channel == 1 ? 'selected' : ''}>ch2</option>"
"                    <option value='2' ${rule.output_channel == 2 ? 'selected' : ''}>ch3</option>"
"                    <option value='3' ${rule.output_channel == 3 ? 'selected' : ''}>ch4</option>"
"                </select>"
"            </label>"
"            <label>Действие:"
"                <select id='act-${suffix}'>"
"                    <option value='0' ${rule.action == 0 ? 'selected' : ''}>Включить</option>"
"                    <option value='1' ${rule.action == 1 ? 'selected' : ''}>Выключить</option>"
"                    <option value='2' ${rule.action == 2 ? 'selected' : ''}>Установить яркость</option>"
"                </select>"
"            </label>"
"            <label>Яркость: <input type='number' min='0' max='100' id='br-${suffix}' value='${rule.brightness}'></label>"
"            <label>Задержка выкл. (сек): <input type='number' min='0' id='delay-${suffix}' value='${rule.off_delay}'></label>"
"            <button class='btn' onclick='saveRule(\"${suffix}\")'>Сохранить</button>"
"${isNew ? '' : `            <button class='btn btn-off' onclick='deleteRule(${rule.id})'>Удалить</button>`}"
"        </div>"
"    `;"
"    return card;"
"}"
""
"function addNewRule() {"
"    const container = document.getElementById('rules-container');"
"    const card = createRuleCard({ "
"        id: -1, "
"        name: '', "
"        enabled: false, "
"        resume_state: true, "
"        sensor_type: 0, "
"        input_channel: 0, "
"        condition_type: 0, "
"        min_value: 0, "
"        max_value: 0, "
"        hysteresis: 0, "
"        output_channel: 0, "
"        action: 2, "
"        brightness: 50, "
"        off_delay: 0 "
"    }, false);"
"    container.appendChild(card);"
"    card.scrollIntoView({ behavior: 'smooth' });"
"}"
""
"function saveRule(suffix) {"
"    const isNew = (suffix === 'new');"
"    const actualId = isNew ? -1 : parseInt(suffix);"
""
"    const body = {"
"        id: actualId,"
"        name: document.getElementById('name-' + suffix).value,"
"        enabled: document.getElementById('en-' + suffix).checked,"
"        resume_state: document.getElementById('rs-' + suffix).checked,"
"        sensor_type: parseInt(document.getElementById('stype-' + suffix).value),"
"        input_channel: parseInt(document.getElementById('inp-' + suffix).value),"
"        condition_type: parseInt(document.getElementById('cond-' + suffix).value),"
"        min_value: parseFloat(document.getElementById('min-' + suffix).value),"
"        max_value: parseFloat(document.getElementById('max-' + suffix).value),"
"        hysteresis: parseFloat(document.getElementById('hys-' + suffix).value),"
"        output_channel: parseInt(document.getElementById('chout-' + suffix).value),"
"        action: parseInt(document.getElementById('act-' + suffix).value),"
"        brightness: parseInt(document.getElementById('br-' + suffix).value),"
"        off_delay: parseInt(document.getElementById('delay-' + suffix).value)"
"    };"
""
"    fetch('/api/automation', {"
"        method: 'POST',"
"        headers: { 'Content-Type': 'application/json' },"
"        body: JSON.stringify(body)"
"    }).then(() => loadAll());"
"}"
""
"function deleteRule(id) {"
"    if (!confirm('Удалить правило?')) return;"
"    fetch('/api/automation/delete?id=' + id, { method: 'DELETE' }).then(() => loadAll());"
"}"
""
"function toggleCard(id) {"
"    const cardId = (id === 'new') ? 'rule-card-new' : 'rule-card-' + id;"
"    const card = document.getElementById(cardId);"
"    if (card) card.classList.toggle('expanded');"
"}"
""
"function updateAnalog(suffix) {"
"    const sel = document.getElementById('inp-' + suffix);"
"    const ch = parseInt(sel.value);"
"    for (let i = 0; i < 4; i++) {"
"        const span = document.getElementById('analog-val-' + suffix + '-' + i);"
"        if (span) span.textContent = analogValues[i] ? analogValues[i].toFixed(3) : '0.000';"
"    }"
"}"
""
"function updateSensorType(suffix) {"
"}"
""
"loadAll();"
"setInterval(() => {"
"    fetch('/api/automation').then(r => r.json()).then(data => {"
"        analogValues = data.analog || analogValues;"
"        document.querySelectorAll('.rule-card').forEach(card => {"
"            let suffix = card.id.replace('rule-card-', '');"
"            if (suffix !== 'new') {"
"                const inputSel = document.getElementById('inp-' + suffix);"
"                if (inputSel) {"
"                    const ch = parseInt(inputSel.value);"
"                    const span = document.getElementById('analog-val-' + suffix + '-' + ch);"
"                    if (span) span.textContent = analogValues[ch] ? analogValues[ch].toFixed(3) : '0.000';"
"                }"
"            }"
"        });"
"    });"
"}, 1000);"
"</script>"
"</body>"
"</html>";

// ============================================
// HTML-СТРАНИЦА RS485 (ИСПРАВЛЕННАЯ)
// ============================================
static const char* RS485_PAGE = 
"<!DOCTYPE html>"
"<html>"
"<head>"
"<meta charset='UTF-8'>"
"<meta name='viewport' content='width=device-width, initial-scale=1.0'>"
"<title>RS485 Settings</title>"
"<style>"
"body { font-family: Arial, sans-serif; margin: 20px; background: #1a1a2e; color: #eee; }"
".container { max-width: 420px; margin: 0 auto; }"
".card { background: #16213e; border-radius: 10px; padding: 20px; margin: 10px 0; box-shadow: 0 4px 6px rgba(0,0,0,0.3); }"
"label { display: block; margin: 10px 0 5px; }"
"select, input[type='number'], input[type='text'] { width: 100%; padding: 8px; margin: 5px 0 15px; border-radius: 5px; border: none; background: #1a1a2e; color: #eee; }"
".btn { background: #4CAF50; color: white; border: none; padding: 10px 20px; border-radius: 5px; cursor: pointer; font-size: 16px; width: 100%; margin-top: 5px; }"
".btn:hover { background: #45a049; }"
"a { color: #4fc3f7; text-decoration: none; }"
".info { color: #aaa; font-size: 12px; margin-top: 10px; }"
".stat { display: inline-block; margin-right: 15px; color: #4fc3f7; }"
".result { background: #0f3460; padding: 10px; margin-top: 10px; border-radius: 5px; font-size: 14px; word-break: break-all; }"
"</style>"
"</head>"
"<body>"
"<div class='container'>"
"<h1>📡 RS485 Settings</h1>"
"<div class='card'>"
"<form action='/rs485' method='POST'>"
"<label>Режим:</label>"
"<select name='mode'>"
"<option value='0' %s>Slave (приём команд)</option>"
"<option value='1' %s>Master (опрос датчиков)</option>"
"</select>"
"<label>Скорость (бод):</label>"
"<select name='baud'>"
"<option value='1200' %s>1200</option>"
"<option value='2400' %s>2400</option>"
"<option value='4800' %s>4800</option>"
"<option value='9600' %s>9600</option>"
"<option value='19200' %s>19200</option>"
"<option value='38400' %s>38400</option>"
"<option value='57600' %s>57600</option>"
"<option value='115200' %s>115200</option>"
"</select>"
"<label>Slave Address (для Slave):</label>"
"<input type='number' name='addr' min='1' max='247' value='%u'>"
"<label>Timeout (мс):</label>"
"<input type='number' name='timeout' min='10' max='1000' value='%u'>"
"<button class='btn' type='submit'>Сохранить и применить</button>"
"</form>"
"<p><a href='/'>← Вернуться на главную</a></p>"
"</div>"
"<div class='card'>"
"<h3>📊 Statistics</h3>"
"<p><span class='stat'>Frames: <span id='frames'>0</span></span><span class='stat'>Errors: <span id='errors'>0</span></span></p>"
"<p class='info'>Обновляется каждые 1 сек</p>"
"</div>"
"<div class='card'>"
"<h3>🔧 Modbus Debug</h3>"
"<label>Slave Address:</label>"
"<input type='number' id='dbg-slave' min='1' max='247' value='1'>"
"<label>Register Address:</label>"
"<input type='number' id='dbg-reg' min='0' max='65535' value='0'>"
"<label>Count:</label>"
"<input type='number' id='dbg-count' min='1' max='125' value='1'>"
"<button class='btn' onclick='modbusRead()'>Прочитать</button>"
"<div id='dbg-read-result' class='result'></div>"
"<label style='margin-top:20px;'>Write Value:</label>"
"<input type='number' id='dbg-write-value' min='0' max='65535' value='0'>"
"<button class='btn' onclick='modbusWrite()'>Записать</button>"
"<div id='dbg-write-result' class='result'></div>"
"</div>"
"</div>"
"<script>"
"setInterval(() => {"
"    fetch('/api/rs485/status').then(r => r.json()).then(d => {"
"        document.getElementById('frames').textContent = d.frames;"
"        document.getElementById('errors').textContent = d.errors;"
"    });"
"}, 1000);"
""
"async function modbusRead() {"
"    const slave = parseInt(document.getElementById('dbg-slave').value);"
"    const reg = parseInt(document.getElementById('dbg-reg').value);"
"    const count = parseInt(document.getElementById('dbg-count').value);"
"    const res = await fetch('/api/rs485/read', {"
"        method: 'POST',"
"        headers: { 'Content-Type': 'application/json' },"
"        body: JSON.stringify({ slave, reg, count })"
"    });"
"    const data = await res.json();"
"    if (data.error) {"
"        document.getElementById('dbg-read-result').textContent = 'Error: ' + data.error;"
"    } else {"
"        document.getElementById('dbg-read-result').textContent = 'Values: ' + data.values.join(', ');"
"    }"
"}"
""
"async function modbusWrite() {"
"    const slave = parseInt(document.getElementById('dbg-slave').value);"
"    const reg = parseInt(document.getElementById('dbg-reg').value);"
"    const value = parseInt(document.getElementById('dbg-write-value').value);"
"    const res = await fetch('/api/rs485/write', {"
"        method: 'POST',"
"        headers: { 'Content-Type': 'application/json' },"
"        body: JSON.stringify({ slave, reg, value })"
"    });"
"    const data = await res.json();"
"    if (data.error) {"
"        document.getElementById('dbg-write-result').textContent = 'Error: ' + data.error;"
"    } else {"
"        document.getElementById('dbg-write-result').textContent = 'OK';"
"    }"
"}"
"</script>"
"</body>"
"</html>";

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
    config.max_uri_handlers = 24;   // ЭТАП 2: +3 обработчика /api/buttons (было 18)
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
