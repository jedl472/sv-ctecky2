/*
 * Generic HTTP JSON transport helper built on esp_http_client.
 * Intended to be called from the background api_task (synchronous/blocking).
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

typedef struct {
    esp_err_t err;         // ESP_OK if the HTTP round-trip completed
    int       status_code; // HTTP status code (e.g. 200, 400, 403, 500)
    size_t    body_len;    // Bytes written into resp_buf (always '\0'-terminated)
} http_json_resp_t;

// Sends an HTTP GET request with a JSON body to "<CONFIG_SV_SERVER>/<endpoint>".
// Response body is safely copied (and null-terminated) into resp_buf.
http_json_resp_t http_json_get(const char *endpoint,
                               const char *json_body,
                               char *resp_buf,
                               size_t resp_buf_size);

// Synchronously tests whether CONFIG_SV_SERVER accepts TCP connections within timeout_ms.
// Safe to call from small-stack tasks (uses a single non-blocking socket + select).
bool http_json_server_reachable(int timeout_ms);
