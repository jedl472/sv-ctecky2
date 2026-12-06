/*
 * Non-blocking REST API client for Strela-Vlna endpoints.
 * Requests are queued to a background FreeRTOS task and results are posted
 * back to the main event loop as EVT_API_RESULT.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define API_TEAM_RFID_MAX_LEN 32

typedef enum {
    API_OP_TEAM_NAME,    // GET team_info_name        (device_id, device_key, team_rfid) -> team_name
    API_OP_TEAM_BALANCE, // GET team_info_balance     (device_id, device_key, team_rfid) -> team_balance
    API_OP_BUY,          // GET team_action_buy       (device_id, device_key, team_rfid, ulohy_A/B/C) -> success
    API_OP_RETURN_LAST,  // GET team_action_return_last (device_id, device_key) -> success
    API_OP_CHECK_SERVER, // Non-blocking TCP reachability check for CONFIG_SV_SERVER
} api_op_t;

typedef enum {
    API_OK = 0,
    API_ERR_NO_WIFI,     // Wi-Fi is not connected
    API_ERR_HTTP,        // Transport error or timeout
    API_ERR_HTTP_STATUS, // Server returned non-2xx HTTP status
    API_ERR_JSON,        // Response could not be parsed
} api_status_t;

// Flat, fixed-size result copied inside app_event_t (no heap cleanup needed by receiver).
typedef struct {
    uint32_t     req_id;      // Matches the ID returned when queueing the request
    api_op_t     op;
    api_status_t status;
    int          http_code;
    int32_t      balance;     // Parsed integer balance (valid for API_OP_TEAM_BALANCE)
    bool         success;     // Parsed boolean result (valid for API_OP_BUY, API_OP_RETURN_LAST)
    char         value[40];   // Team name (UTF-8) or formatted balance string for UI
    char         message[32]; // Short status/error text suitable for a UI toast
} api_result_t;

// Creates the request queue and starts the background API worker task.
void api_setup(void);

// Default timeout (ms) for server reachability check (includes HTTPS TLS handshake).
#define API_SERVER_CHECK_TIMEOUT_MS 4000

// Synchronously checks whether Wi-Fi is up and CONFIG_SV_SERVER accepts TCP connections.
bool api_is_server_running(int timeout_ms);

// Ad-hoc macro for checking whether the remote server is currently reachable.
#define API_IS_SERVER_RUNNING() api_is_server_running(API_SERVER_CHECK_TIMEOUT_MS)

// Non-blocking request helpers. Return a non-zero req_id on success, or 0 on failure/full queue.
uint32_t api_get_team_name(const char *team_rfid);
uint32_t api_get_team_balance(const char *team_rfid);
uint32_t api_buy(const char *team_rfid, uint8_t ulohy_a, uint8_t ulohy_b, uint8_t ulohy_c);
uint32_t api_return_last_action(void);
uint32_t api_check_server(void);
