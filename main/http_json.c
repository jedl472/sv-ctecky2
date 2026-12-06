#include "http_json.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_log.h>

#include "sdkconfig.h"

static const char *TAG = "http_json";

#define HTTP_TIMEOUT_MS 5000
#define HTTP_URL_MAX    192

typedef struct {
    char  *buf;
    size_t size;
    size_t len;
    bool   truncated;
} http_rx_ctx_t;

// Persistent HTTP/TLS client owned exclusively by api_task.
static esp_http_client_handle_t s_client = NULL;
static http_rx_ctx_t s_rx = {0};

// Collects incoming HTTP response chunks into the caller's fixed buffer.
static esp_err_t http_event_cb(esp_http_client_event_t *evt)
{
    if (evt->event_id != HTTP_EVENT_ON_DATA || evt->user_data == NULL) {
        return ESP_OK;
    }

    http_rx_ctx_t *rx = (http_rx_ctx_t *)evt->user_data;
    if (rx->buf == NULL || rx->size == 0 || evt->data_len <= 0) {
        return ESP_OK;
    }

    // Reserve 1 byte for the trailing '\0'.
    size_t remaining = (rx->size - 1) - rx->len;
    size_t to_copy   = (size_t)evt->data_len;

    if (to_copy > remaining) {
        to_copy = remaining;
        rx->truncated = true;
    }

    if (to_copy > 0) {
        memcpy(rx->buf + rx->len, evt->data, to_copy);
        rx->len += to_copy;
        rx->buf[rx->len] = '\0';
    }

    return ESP_OK;
}

// Safely joins CONFIG_SV_SERVER and endpoint with exactly one '/'.
static bool build_url(char *out, size_t out_size, const char *endpoint)
{
    const char *base = CONFIG_SV_SERVER;
    size_t base_len  = strlen(base);

    while (base_len > 0 && base[base_len - 1] == '/') {
        base_len--;
    }

    while (endpoint[0] == '.' && endpoint[1] == '/') {
        endpoint += 2;
    }

    while (*endpoint == '/') {
        endpoint++;
    }

    int n = snprintf(out, out_size, "%.*s/%s", (int)base_len, base, endpoint);
    return (n > 0 && (size_t)n < out_size);
}

void http_json_close(void)
{
    if (s_client != NULL) {
        esp_http_client_cleanup(s_client);
        s_client = NULL;
    }
}

static bool ensure_client(const char *url, int timeout_ms)
{
    int effective_timeout = (timeout_ms > 0) ? timeout_ms : HTTP_TIMEOUT_MS;

    if (s_client == NULL) {
        esp_http_client_config_t cfg = {
            .url               = url,
            .method            = HTTP_METHOD_GET,
            .timeout_ms        = effective_timeout,
            .event_handler     = http_event_cb,
            .user_data         = &s_rx,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .keep_alive_enable = true,
        };

        s_client = esp_http_client_init(&cfg);
        if (s_client == NULL) {
            ESP_LOGE(TAG, "Failed to initialize HTTP client");
            return false;
        }

        esp_http_client_set_header(s_client, "Content-Type", "application/json");
        esp_http_client_set_header(s_client, "Accept", "application/json");
        esp_http_client_set_header(s_client, "Connection", "keep-alive");
    } else {
        if (esp_http_client_set_url(s_client, url) != ESP_OK) {
            ESP_LOGE(TAG, "Failed to update client URL: %s", url);
            http_json_close();
            return false;
        }
        esp_http_client_set_timeout_ms(s_client, effective_timeout);
    }

    return true;
}

static esp_err_t perform_get(const char *url, const char *json_body,
                             char *resp_buf, size_t resp_buf_size)
{
    if (resp_buf != NULL && resp_buf_size > 0) {
        resp_buf[0] = '\0';
    }

    s_rx = (http_rx_ctx_t){
        .buf       = resp_buf,
        .size      = resp_buf_size,
        .len       = 0,
        .truncated = false,
    };

    if (!ensure_client(url, HTTP_TIMEOUT_MS)) {
        return ESP_FAIL;
    }

    esp_http_client_set_method(s_client, HTTP_METHOD_GET);
    if (json_body != NULL) {
        // esp_http_client_set_post_field attaches a request body and Content-Length even on GET requests.
        esp_http_client_set_post_field(s_client, json_body, (int)strlen(json_body));
    } else {
        esp_http_client_set_post_field(s_client, NULL, 0);
    }

    return esp_http_client_perform(s_client);
}

http_json_resp_t http_json_get(const char *endpoint,
                               const char *json_body,
                               char *resp_buf,
                               size_t resp_buf_size)
{
    http_json_resp_t result = {
        .err         = ESP_ERR_INVALID_ARG,
        .status_code = 0,
        .body_len    = 0,
    };

    if (resp_buf != NULL && resp_buf_size > 0) {
        resp_buf[0] = '\0';
    }

    if (endpoint == NULL) {
        return result;
    }

    char url[HTTP_URL_MAX];
    if (!build_url(url, sizeof(url), endpoint)) {
        ESP_LOGE(TAG, "URL too long for endpoint: %s", endpoint);
        result.err = ESP_ERR_INVALID_SIZE;
        return result;
    }

    bool reused = (s_client != NULL);
    ESP_LOGI(TAG, "GET %s%s", url, reused ? " (keep-alive)" : "");

    esp_err_t err = perform_get(url, json_body, resp_buf, resp_buf_size);

    // If the server closed an idle keep-alive socket, reconnect once cleanly.
    if (err != ESP_OK && reused) {
        ESP_LOGW(TAG, "Keep-alive request failed (%s), reconnecting...", esp_err_to_name(err));
        http_json_close();
        err = perform_get(url, json_body, resp_buf, resp_buf_size);
    }

    result.err = err;
    if (err == ESP_OK) {
        result.status_code = esp_http_client_get_status_code(s_client);
        result.body_len    = s_rx.len;
        if (s_rx.truncated) {
            ESP_LOGW(TAG, "Response truncated to %u bytes", (unsigned)s_rx.len);
        }
        ESP_LOGI(TAG, "HTTP %d (%u bytes)", result.status_code, (unsigned)result.body_len);
    } else {
        ESP_LOGE(TAG, "HTTP GET failed: %s", esp_err_to_name(err));
        http_json_close();
    }

    return result;
}

bool http_json_server_reachable(int timeout_ms)
{
    // Always open a fresh persistent connection after Wi-Fi connect.
    http_json_close();

    s_rx = (http_rx_ctx_t){0};

    if (!ensure_client(CONFIG_SV_SERVER, timeout_ms)) {
        return false;
    }

    esp_http_client_set_method(s_client, HTTP_METHOD_HEAD);
    esp_http_client_set_post_field(s_client, NULL, 0);

    ESP_LOGI(TAG, "Probing server (HEAD %s)", CONFIG_SV_SERVER);
    esp_err_t err = esp_http_client_perform(s_client);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Server %s unreachable: %s", CONFIG_SV_SERVER, esp_err_to_name(err));
        http_json_close();
        return false;
    }

    int status = esp_http_client_get_status_code(s_client);
    ESP_LOGI(TAG, "Server reachable (HTTP %d, persistent connection open)", status);
    return true;
}
