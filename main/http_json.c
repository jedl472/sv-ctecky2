#include "http_json.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_log.h>

#include "sdkconfig.h"

static const char *TAG = "http_json";

#define HTTP_TIMEOUT_MS 3000
#define HTTP_URL_MAX    192

typedef struct {
    char  *buf;
    size_t size;
    size_t len;
    bool   truncated;
} http_rx_ctx_t;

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

    http_rx_ctx_t rx = {
        .buf       = resp_buf,
        .size      = resp_buf_size,
        .len       = 0,
        .truncated = false,
    };

    esp_http_client_config_t cfg = {
        .url               = url,
        .method            = HTTP_METHOD_GET,
        .timeout_ms        = HTTP_TIMEOUT_MS,
        .event_handler     = http_event_cb,
        .user_data         = &rx,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        ESP_LOGE(TAG, "Failed to initialize HTTP client");
        result.err = ESP_FAIL;
        return result;
    }

    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Accept", "application/json");

    if (json_body != NULL) {
        // esp_http_client_set_post_field attaches a request body and Content-Length even on GET requests.
        esp_http_client_set_post_field(client, json_body, (int)strlen(json_body));
    }

    ESP_LOGI(TAG, "GET %s", url);
    esp_err_t err = esp_http_client_perform(client);

    result.err = err;
    if (err == ESP_OK) {
        result.status_code = esp_http_client_get_status_code(client);
        result.body_len    = rx.len;
        if (rx.truncated) {
            ESP_LOGW(TAG, "Response truncated to %u bytes", (unsigned)rx.len);
        }
        ESP_LOGI(TAG, "HTTP %d (%u bytes)", result.status_code, (unsigned)result.body_len);
    } else {
        ESP_LOGE(TAG, "HTTP GET failed: %s", esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);
    return result;
}

static bool parse_server_host_port(const char *url, char *host_out, size_t host_size, uint16_t *port_out)
{
    if (url == NULL || host_out == NULL || host_size == 0 || port_out == NULL) {
        return false;
    }

    uint16_t port = 80;
    const char *p = url;
    if (strncmp(p, "https://", 8) == 0) {
        port = 443;
        p += 8;
    } else if (strncmp(p, "http://", 7) == 0) {
        p += 7;
    }

    // Skip optional userinfo@ before any path/query delimiter.
    const char *at = strchr(p, '@');
    const char *slash = strchr(p, '/');
    if (at != NULL && (slash == NULL || at < slash)) {
        p = at + 1;
    }

    const char *host_end = p;
    while (*host_end != '\0' && *host_end != ':' && *host_end != '/' &&
           *host_end != '?' && *host_end != '#') {
        host_end++;
    }

    size_t host_len = (size_t)(host_end - p);
    if (host_len == 0 || host_len >= host_size) {
        return false;
    }
    memcpy(host_out, p, host_len);
    host_out[host_len] = '\0';

    if (*host_end == ':') {
        char *endptr = NULL;
        unsigned long parsed = strtoul(host_end + 1, &endptr, 10);
        if (endptr == host_end + 1 || parsed == 0 || parsed > 65535UL ||
            (*endptr != '\0' && *endptr != '/' && *endptr != '?' && *endptr != '#')) {
            return false;
        }
        port = (uint16_t)parsed;
    }

    *port_out = port;
    return true;
}

bool http_json_server_reachable(int timeout_ms)
{
    if (timeout_ms <= 0) {
        timeout_ms = 1000;
    }

    char host[128];
    uint16_t port = 0;
    if (!parse_server_host_port(CONFIG_SV_SERVER, host, sizeof(host), &port)) {
        ESP_LOGW(TAG, "Invalid CONFIG_SV_SERVER URL: %s", CONFIG_SV_SERVER);
        return false;
    }

    ESP_LOGI(TAG, "Checking server reachability: url=%s (host=%s, port=%u, timeout=%dms)",
             CONFIG_SV_SERVER, host, (unsigned)port, timeout_ms);

    struct sockaddr_in dest = {
        .sin_family = AF_INET,
        .sin_port   = htons(port),
    };

    if (inet_pton(AF_INET, host, &dest.sin_addr) != 1) {
        struct addrinfo hints = {
            .ai_family   = AF_INET,
            .ai_socktype = SOCK_STREAM,
        };
        struct addrinfo *res = NULL;
        int gai_err = getaddrinfo(host, NULL, &hints, &res);
        if (gai_err != 0 || res == NULL) {
            ESP_LOGW(TAG, "DNS lookup failed for %s (url=%s): gai_err=%d", host, CONFIG_SV_SERVER, gai_err);
            if (res != NULL) {
                freeaddrinfo(res);
            }
            return false;
        }
        dest.sin_addr = ((const struct sockaddr_in *)res->ai_addr)->sin_addr;
        freeaddrinfo(res);
    }

    char ip_str[INET_ADDRSTRLEN] = "unknown";
    inet_ntop(AF_INET, &dest.sin_addr, ip_str, sizeof(ip_str));
    ESP_LOGI(TAG, "Testing TCP connection to %s:%u (host=%s)", ip_str, (unsigned)port, host);

    int sock = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (sock < 0) {
        ESP_LOGW(TAG, "socket() failed: errno %d (%s)", errno, strerror(errno));
        return false;
    }

    int flags = fcntl(sock, F_GETFL, 0);
    if (flags < 0 || fcntl(sock, F_SETFL, flags | O_NONBLOCK) < 0) {
        ESP_LOGW(TAG, "fcntl(O_NONBLOCK) failed: errno %d (%s)", errno, strerror(errno));
        close(sock);
        return false;
    }

    bool reachable = false;
    int rc = connect(sock, (const struct sockaddr *)&dest, sizeof(dest));
    if (rc == 0) {
        reachable = true;
    } else if (errno == EINPROGRESS) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(sock, &wfds);

        struct timeval tv = {
            .tv_sec  = timeout_ms / 1000,
            .tv_usec = (suseconds_t)((timeout_ms % 1000) * 1000),
        };

        int sel = select(sock + 1, NULL, &wfds, NULL, &tv);
        if (sel == 0) {
            ESP_LOGW(TAG, "TCP connect to %s:%u (url=%s) timed out after %d ms",
                     ip_str, (unsigned)port, CONFIG_SV_SERVER, timeout_ms);
        } else if (sel < 0) {
            ESP_LOGW(TAG, "select() failed for %s:%u (url=%s): errno %d (%s)",
                     ip_str, (unsigned)port, CONFIG_SV_SERVER, errno, strerror(errno));
        } else if (FD_ISSET(sock, &wfds)) {
            int so_err = 0;
            socklen_t so_len = sizeof(so_err);
            if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &so_err, &so_len) == 0) {
                if (so_err == 0) {
                    reachable = true;
                } else {
                    ESP_LOGW(TAG, "TCP connect to %s:%u (url=%s) failed: so_err=%d (%s)",
                             ip_str, (unsigned)port, CONFIG_SV_SERVER, so_err, strerror(so_err));
                }
            } else {
                ESP_LOGW(TAG, "getsockopt(SO_ERROR) failed for %s:%u (url=%s): errno %d (%s)",
                         ip_str, (unsigned)port, CONFIG_SV_SERVER, errno, strerror(errno));
            }
        }
    } else {
        ESP_LOGW(TAG, "connect() failed immediately for %s:%u (url=%s): errno %d (%s)",
                 ip_str, (unsigned)port, CONFIG_SV_SERVER, errno, strerror(errno));
    }

    if (reachable) {
        ESP_LOGI(TAG, "Server %s (%s:%u) is reachable", CONFIG_SV_SERVER, ip_str, (unsigned)port);
    } else {
        ESP_LOGW(TAG, "Server %s (%s:%u) unreachable", CONFIG_SV_SERVER, ip_str, (unsigned)port);
    }

    close(sock);
    return reachable;
}
