/*
 * Jednotná fronta událostí (tlačítka, NFC, Wi-Fi) pro hlavní task.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "esp_netif.h"

#include "input.h"
#include "nfc.h"
#include "api.h"

typedef enum {
    EVT_BUTTON,
    EVT_NFC_TAG,
    EVT_WIFI_CONNECTED,     // STA connected and received an IPv4 address
    EVT_WIFI_DISCONNECTED,  // STA disconnected from AP or failed to connect
    EVT_API_RESULT,         // Async REST API request finished
} app_event_type_t;

typedef struct {
    app_event_type_t type;
    union {
        button_event_t btn;
        nfc_event_t    nfc;
        struct {
            esp_netif_ip_info_t ip_info;
        } wifi_connected;
        struct {
            uint8_t reason;     // ESP-IDF wifi_err_reason_t (0 if manual/lost IP)
            bool    will_retry; // true if wifi.c is automatically retrying
        } wifi_disconnected;
        api_result_t api;
    } data;
} app_event_t;

void events_setup(void);

bool events_post(const app_event_t *event);
bool events_receive(app_event_t *event, TickType_t timeout_ticks);
