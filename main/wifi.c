// ----------------------------------------------------
// REFERENCE: https://developer.espressif.com/blog/getting-started-with-wifi-on-esp-idf/
// ----------------------------------------------------

#include "wifi.h"
#include "events.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include <esp_event.h>
#include <esp_log.h>
#include <esp_wifi.h>
#include <nvs_flash.h>

#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

static const char *TAG = "wifi_handler";

// Maximum number of automatic reconnect attempts after an unexpected disconnect.
#define WIFI_MAX_RETRIES 3

// Protects shared state flags accessed from both the caller task (app_wifi_*)
// and the ESP-IDF default event loop task (wifi_event_cb / ip_event_cb).
static portMUX_TYPE s_wifi_lock = portMUX_INITIALIZER_UNLOCKED;

static esp_netif_t *s_sta_netif = NULL;
static esp_event_handler_instance_t s_ip_event_handler = NULL;
static esp_event_handler_instance_t s_wifi_event_handler = NULL;

// Internal STA connection state machine flags (non-blocking).
static bool s_sta_started             = false; // true after WIFI_EVENT_STA_START
static bool s_is_connected            = false; // true while associated with an AP
static bool s_has_ip                  = false; // true while holding a valid IPv4 lease
static bool s_is_connecting           = false; // true while a connect attempt is in flight
static bool s_auto_reconnect          = false; // true only during active connect (SCREEN_BUSY)
static bool s_reconnect_on_disconnect = false; // true when switching to a different AP
static int  s_retry_count             = 0;

// Target AP credentials saved here so network switching can cleanly apply them
// once the previous connection finishes disconnecting.
static wifi_config_t s_target_cfg;

wifi_network_t *wifi_networks = NULL;
size_t wifi_network_count = 0;

esp_netif_ip_info_t ip_info;

static size_t _count_tokens(const char *str)
{
    if (!str || !*str) {
        return 0;
    }

    size_t count = 1;
    for (const char *p = str; *p; p++) {
        if (*p == ':') {
            count++;
        }
    }
    return count;
}

static esp_err_t _wifi_load_config(void)
{
    size_t ssid_count = _count_tokens(CONFIG_SV_WIFI_SSID);
    size_t psk_count  = _count_tokens(CONFIG_SV_WIFI_PASSWORD);

    if (ssid_count != psk_count) {
        ESP_LOGE(TAG, "SSID count (%u) != password count (%u) in Kconfig",
                 (unsigned)ssid_count, (unsigned)psk_count);
        return ESP_ERR_INVALID_SIZE;
    }

    if (ssid_count == 0) {
        wifi_networks = NULL;
        wifi_network_count = 0;
        return ESP_OK;
    }

    wifi_networks = calloc(ssid_count, sizeof(wifi_network_t));
    if (!wifi_networks) {
        return ESP_ERR_NO_MEM;
    }

    char *ssid_copy = strdup(CONFIG_SV_WIFI_SSID);
    char *psk_copy  = strdup(CONFIG_SV_WIFI_PASSWORD);

    if (!ssid_copy || !psk_copy) {
        free(ssid_copy);
        free(psk_copy);
        free(wifi_networks);
        wifi_networks = NULL;
        return ESP_ERR_NO_MEM;
    }

    char *ssid_saveptr = NULL;
    char *psk_saveptr  = NULL;

    char *ssid_tok = strtok_r(ssid_copy, ":", &ssid_saveptr);
    char *psk_tok  = strtok_r(psk_copy, ":", &psk_saveptr);

    size_t idx = 0;
    while (ssid_tok && psk_tok) {
        wifi_networks[idx].ssid = strdup(ssid_tok);
        wifi_networks[idx].psk  = strdup(psk_tok);
        idx++;

        ssid_tok = strtok_r(NULL, ":", &ssid_saveptr);
        psk_tok  = strtok_r(NULL, ":", &psk_saveptr);
    }

    wifi_network_count = idx;

    free(ssid_copy);
    free(psk_copy);

    return ESP_OK;
}

static void _wifi_free_config(void)
{
    if (wifi_networks != NULL) {
        for (size_t i = 0; i < wifi_network_count; i++) {
            free(wifi_networks[i].ssid);
            free(wifi_networks[i].psk);
        }
        free(wifi_networks);
        wifi_networks = NULL;
    }
    wifi_network_count = 0;
}

// Helper to notify the main application loop that Wi-Fi is down.
static void post_wifi_disconnected(uint8_t reason, bool will_retry)
{
    app_event_t ev = {
        .type = EVT_WIFI_DISCONNECTED,
        .data.wifi_disconnected = {
            .reason     = reason,
            .will_retry = will_retry,
        },
    };
    events_post(&ev);
}

// Handles TCP/IP layer events (DHCP lease acquired or lost).
// Runs in the ESP-IDF default event loop task.
static void ip_event_cb(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_base;

    switch (event_id) {
        case IP_EVENT_STA_GOT_IP: {
            ip_event_got_ip_t *event_ip = (ip_event_got_ip_t *)event_data;
            ESP_LOGI(TAG, "Got IP: " IPSTR, IP2STR(&event_ip->ip_info.ip));

            portENTER_CRITICAL(&s_wifi_lock);
            ip_info = event_ip->ip_info;
            s_has_ip = true;
            // Connection succeeded; disable automatic background reconnects
            // so future drops are handled explicitly without background retries.
            s_auto_reconnect = false;
            s_retry_count = 0;
            portEXIT_CRITICAL(&s_wifi_lock);

            // Only emit EVT_WIFI_CONNECTED once we have a usable IP address.
            app_event_t ev = {
                .type = EVT_WIFI_CONNECTED,
                .data.wifi_connected = {
                    .ip_info = event_ip->ip_info,
                },
            };
            events_post(&ev);
            break;
        }

        case IP_EVENT_STA_LOST_IP:
            ESP_LOGW(TAG, "Lost IP address");
            portENTER_CRITICAL(&s_wifi_lock);
            s_has_ip = false;
            memset(&ip_info, 0, sizeof(ip_info));
            bool will_retry = s_auto_reconnect;
            portEXIT_CRITICAL(&s_wifi_lock);

            post_wifi_disconnected(0, will_retry);
            break;

        default:
            break;
    }
}

// Handles Wi-Fi driver lifecycle and link-layer events.
// Runs in the ESP-IDF default event loop task.
static void wifi_event_cb(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_base;

    switch (event_id) {
        case WIFI_EVENT_STA_START: {
            ESP_LOGI(TAG, "Wi-Fi STA started");

            // If app_wifi_connect() was called before STA finished starting,
            // kick off the pending connection right now.
            bool should_connect = false;
            wifi_config_t cfg;

            portENTER_CRITICAL(&s_wifi_lock);
            s_sta_started = true;
            if (s_auto_reconnect && !s_is_connecting && !s_is_connected) {
                cfg = s_target_cfg;
                s_is_connecting = true;
                should_connect = true;
            }
            portEXIT_CRITICAL(&s_wifi_lock);

            if (should_connect) {
                esp_wifi_set_config(WIFI_IF_STA, &cfg);
                esp_wifi_connect();
            }
            break;
        }

        case WIFI_EVENT_STA_STOP:
            ESP_LOGI(TAG, "Wi-Fi STA stopped");
            portENTER_CRITICAL(&s_wifi_lock);
            s_sta_started = false;
            s_is_connected = false;
            s_has_ip = false;
            s_is_connecting = false;
            s_reconnect_on_disconnect = false;
            memset(&ip_info, 0, sizeof(ip_info));
            portEXIT_CRITICAL(&s_wifi_lock);
            break;

        case WIFI_EVENT_STA_CONNECTED:
            ESP_LOGI(TAG, "Wi-Fi associated with AP (waiting for IP...)");
            portENTER_CRITICAL(&s_wifi_lock);
            s_is_connected = true;
            s_is_connecting = false;
            portEXIT_CRITICAL(&s_wifi_lock);
            break;

        case WIFI_EVENT_STA_DISCONNECTED: {
            wifi_event_sta_disconnected_t *disc = (wifi_event_sta_disconnected_t *)event_data;
            uint8_t reason = (disc != NULL) ? disc->reason : 0;

            bool switch_ap = false;
            bool do_retry  = false;
            int  attempt   = 0;
            wifi_config_t cfg;

            portENTER_CRITICAL(&s_wifi_lock);
            s_is_connected  = false;
            s_has_ip        = false;
            s_is_connecting = false;
            memset(&ip_info, 0, sizeof(ip_info));

            if (s_reconnect_on_disconnect) {
                // We intentionally disconnected in order to switch to a new AP.
                s_reconnect_on_disconnect = false;
                s_is_connecting = true;
                cfg = s_target_cfg;
                switch_ap = true;
            } else if (s_auto_reconnect && s_retry_count < WIFI_MAX_RETRIES) {
                // Unexpected drop (or failed attempt): retry up to WIFI_MAX_RETRIES.
                s_retry_count++;
                attempt = s_retry_count;
                s_is_connecting = true;
                do_retry = true;
            } else {
                // Manual disconnect or retries exhausted: stop trying.
                s_auto_reconnect = false;
            }
            portEXIT_CRITICAL(&s_wifi_lock);

            if (switch_ap) {
                ESP_LOGI(TAG, "Disconnected from previous AP; connecting to %s", cfg.sta.ssid);
                esp_wifi_set_config(WIFI_IF_STA, &cfg);
                esp_wifi_connect();
            } else if (do_retry) {
                ESP_LOGW(TAG, "Wi-Fi disconnected (reason=%u), retrying (%d/%d)...",
                         reason, attempt, WIFI_MAX_RETRIES);
                post_wifi_disconnected(reason, true);
                esp_wifi_connect();
            } else {
                ESP_LOGW(TAG, "Wi-Fi disconnected (reason=%u)", reason);
                post_wifi_disconnected(reason, false);
            }
            break;
        }

        default:
            break;
    }
}

esp_err_t app_wifi_init(void)
{
    // Wi-Fi calibration data and PHY config require NVS to be initialized first.
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    if (ret != ESP_OK) {
        return ret;
    }

    ret = esp_netif_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize TCP/IP network stack");
        return ret;
    }

    ret = esp_event_loop_create_default();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "Failed to create default event loop");
        return ret;
    }

    // Creates the default Wi-Fi STA netif and attaches default STA event handlers.
    s_sta_netif = esp_netif_create_default_wifi_sta();
    if (s_sta_netif == NULL) {
        ESP_LOGE(TAG, "Failed to create default Wi-Fi STA interface");
        return ESP_FAIL;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ret = esp_wifi_init(&cfg);
    if (ret != ESP_OK) {
        return ret;
    }

    // Register our callbacks before starting the Wi-Fi driver so we never miss
    // WIFI_EVENT_STA_START.
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT,
                                                        ESP_EVENT_ANY_ID,
                                                        &wifi_event_cb,
                                                        NULL,
                                                        &s_wifi_event_handler));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT,
                                                        ESP_EVENT_ANY_ID,
                                                        &ip_event_cb,
                                                        NULL,
                                                        &s_ip_event_handler));

    // Keep credentials in RAM (we manage them via Kconfig) and disable modem
    // power-save for lower latency.
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    // Start the Wi-Fi driver once during init; app_wifi_connect() can then be
    // called at any time without restarting the driver.
    ESP_ERROR_CHECK(esp_wifi_start());

    ret = _wifi_load_config();
    if (ret != ESP_OK) {
        return ret;
    }

    ESP_LOGI(TAG, "Number of configured networks: %u", (unsigned)wifi_network_count);
    for (size_t i = 0; i < wifi_network_count; i++) {
        ESP_LOGI(TAG, "Network %u: SSID=%s", (unsigned)i, wifi_networks[i].ssid);
    }

    return ESP_OK;
}

// Starts a non-blocking connection to the given SSID/password.
// Connection results arrive asynchronously as EVT_WIFI_CONNECTED or
// EVT_WIFI_DISCONNECTED on the unified app event queue.
esp_err_t app_wifi_connect(const char *wifi_ssid, const char *wifi_password)
{
    if (wifi_ssid == NULL || wifi_ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    wifi_config_t cfg = {0};
    strlcpy((char *)cfg.sta.ssid, wifi_ssid, sizeof(cfg.sta.ssid));
    if (wifi_password != NULL && wifi_password[0] != '\0') {
        strlcpy((char *)cfg.sta.password, wifi_password, sizeof(cfg.sta.password));
        cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    } else {
        cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;
    }

    bool need_disconnect = false;
    bool connect_now     = false;

    portENTER_CRITICAL(&s_wifi_lock);
    s_target_cfg     = cfg;
    s_auto_reconnect = true;
    s_retry_count    = 0;

    if (!s_sta_started) {
        // STA driver hasn't finished starting yet; WIFI_EVENT_STA_START will
        // pick up s_target_cfg and call esp_wifi_connect() automatically.
        s_reconnect_on_disconnect = false;
    } else if (s_is_connected || s_is_connecting) {
        // Already connected or mid-handshake: disconnect first, then
        // WIFI_EVENT_STA_DISCONNECTED will apply s_target_cfg and reconnect.
        s_reconnect_on_disconnect = true;
        need_disconnect = true;
    } else {
        // Driver is started and idle: connect immediately.
        s_reconnect_on_disconnect = false;
        s_is_connecting = true;
        connect_now = true;
    }
    portEXIT_CRITICAL(&s_wifi_lock);

    ESP_LOGI(TAG, "Connecting to Wi-Fi network: %s", cfg.sta.ssid);

    if (need_disconnect) {
        esp_err_t err = esp_wifi_disconnect();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_wifi_disconnect failed: %s", esp_err_to_name(err));
            portENTER_CRITICAL(&s_wifi_lock);
            s_reconnect_on_disconnect = false;
            s_auto_reconnect = false;
            portEXIT_CRITICAL(&s_wifi_lock);
        }
        return err;
    }

    if (connect_now) {
        esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
        if (err == ESP_OK) {
            err = esp_wifi_connect();
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to start Wi-Fi connect: %s", esp_err_to_name(err));
            portENTER_CRITICAL(&s_wifi_lock);
            s_is_connecting = false;
            s_auto_reconnect = false;
            portEXIT_CRITICAL(&s_wifi_lock);
        }
        return err;
    }

    return ESP_OK;
}

// Cleanly disconnects from the current AP and disables automatic reconnection.
esp_err_t app_wifi_disconnect(void)
{
    bool should_disconnect = false;

    portENTER_CRITICAL(&s_wifi_lock);
    s_auto_reconnect          = false;
    s_reconnect_on_disconnect = false;
    s_retry_count             = 0;
    should_disconnect         = s_sta_started && (s_is_connected || s_is_connecting);
    portEXIT_CRITICAL(&s_wifi_lock);

    if (!should_disconnect) {
        ESP_LOGI(TAG, "Already disconnected");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Disconnecting from Wi-Fi...");
    return esp_wifi_disconnect();
}

bool app_wifi_is_connected(void)
{
    portENTER_CRITICAL(&s_wifi_lock);
    bool connected = s_is_connected && s_has_ip;
    portEXIT_CRITICAL(&s_wifi_lock);
    return connected;
}

esp_err_t app_wifi_deinit(void)
{
    app_wifi_disconnect();

    esp_err_t ret = esp_wifi_stop();
    if (ret == ESP_ERR_WIFI_NOT_INIT) {
        ESP_LOGE(TAG, "Wi-Fi stack not initialized");
        return ret;
    }

    if (s_ip_event_handler != NULL) {
        ESP_ERROR_CHECK(esp_event_handler_instance_unregister(IP_EVENT, ESP_EVENT_ANY_ID, s_ip_event_handler));
        s_ip_event_handler = NULL;
    }
    if (s_wifi_event_handler != NULL) {
        ESP_ERROR_CHECK(esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_wifi_event_handler));
        s_wifi_event_handler = NULL;
    }

    ESP_ERROR_CHECK(esp_wifi_deinit());

    if (s_sta_netif != NULL) {
        esp_netif_destroy_default_wifi(s_sta_netif);
        s_sta_netif = NULL;
    }

    _wifi_free_config();

    return ESP_OK;
}
