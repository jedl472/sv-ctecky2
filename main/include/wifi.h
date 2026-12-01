/*
 * Wi-Fi station (STA) management: initialization, non-blocking connect/disconnect,
 * automatic retries, and posting connection events to the app event queue.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "esp_netif.h"

typedef struct {
    char *ssid;
    char *psk;
} wifi_network_t;

extern size_t wifi_network_count;
extern wifi_network_t *wifi_networks;

extern esp_netif_ip_info_t ip_info;

esp_err_t app_wifi_init(void);
esp_err_t app_wifi_connect(const char *wifi_ssid, const char *wifi_password);
esp_err_t app_wifi_disconnect(void);
esp_err_t app_wifi_deinit(void);
bool      app_wifi_is_connected(void);
