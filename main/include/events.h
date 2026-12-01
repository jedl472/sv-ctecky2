/*
 * Jednotná fronta událostí (tlačítka, NFC, Wi-Fi) pro hlavní task.
 */

#pragma once

#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "esp_netif.h"

#include "input.h"
#include "nfc.h"

typedef enum {
    EVT_BUTTON,
    EVT_NFC_TAG,
    EVT_WIFI_IP_UPDATED,
} app_event_type_t;

typedef struct {
    app_event_type_t type;
    union {
        button_event_t btn;
        nfc_event_t    nfc;
        struct {
            esp_netif_ip_info_t info;
            bool connected;
        } wifi;
    } data;
} app_event_t;

void events_setup(void);

bool events_post(const app_event_t *event);
bool events_receive(app_event_t *event, TickType_t timeout_ticks);
