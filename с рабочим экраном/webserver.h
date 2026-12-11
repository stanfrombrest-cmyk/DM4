#ifndef WEBSERVER_H
#define WEBSERVER_H

#include <stdbool.h>
#include "mcp4728.h"

// Callback для управления диммером
typedef struct {
    float brightness[4];
    bool  button_state[4];
    float analog_inputs[4];
    bool  wifi_connected;
    char  ip_address[16];
} dm4_status_t;

void webserver_start(void);
void webserver_update_status(dm4_status_t *status);
bool webserver_is_running(void);

#endif