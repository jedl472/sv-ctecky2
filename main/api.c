#include "api.h"
#include "http_json.h"
#include "events.h"
#include "wifi.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cJSON.h>
#include <esp_log.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "api";

#define API_QUEUE_LEN     8
#define API_TASK_STACK    6144
#define API_TASK_PRIO     1
#define API_RESP_BUF_SIZE 512

// JSON field names for outgoing request bodies.
#define API_JSON_DEVICE_ID  "device_id"
#define API_JSON_DEVICE_KEY "device_key"
#define API_JSON_TEAM_RFID  "team_rfid"
#define API_JSON_ULOHY_A    "ulohy_A"
#define API_JSON_ULOHY_B    "ulohy_B"
#define API_JSON_ULOHY_C    "ulohy_C"

// JSON field names expected in server responses.
#define API_RESP_TEAM_NAME    "team_name"
#define API_RESP_TEAM_BALANCE "team_balance"
#define API_RESP_SUCCESS      "success"
#define API_RESP_MESSAGE      "message"

// Endpoint path for each api_op_t, appended to CONFIG_SV_SERVER.
static const char *const k_endpoints[] = {
    [API_OP_TEAM_NAME]    = "team_info_name",
    [API_OP_TEAM_BALANCE] = "team_info_balance",
    [API_OP_BUY]          = "team_action_buy",
    [API_OP_RETURN_LAST]  = "team_action_return_last",
};

typedef struct {
    uint32_t req_id;
    api_op_t op;
    char     team_rfid[API_TEAM_RFID_MAX_LEN];
    uint8_t  ulohy_a;
    uint8_t  ulohy_b;
    uint8_t  ulohy_c;
} api_req_t;

static QueueHandle_t s_req_queue   = NULL;
static uint32_t      s_next_req_id = 1;

// Owned exclusively by api_task (keeps large buffers off the task stack).
static char s_resp_buf[API_RESP_BUF_SIZE];

// Builds the JSON request body for the given operation using cJSON.
// Caller must free() the returned string.
static char *build_request_json(const api_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return NULL;
    }

    // Every endpoint requires the numeric device ID and shared device key.
    cJSON_AddNumberToObject(root, API_JSON_DEVICE_ID, atoi(CONFIG_SV_DEVICE_ID));
    cJSON_AddStringToObject(root, API_JSON_DEVICE_KEY, CONFIG_SV_SECRET_KEY);

    if (req->op != API_OP_RETURN_LAST) {
        cJSON_AddStringToObject(root, API_JSON_TEAM_RFID, req->team_rfid);
    }

    if (req->op == API_OP_BUY) {
        cJSON_AddNumberToObject(root, API_JSON_ULOHY_A, req->ulohy_a);
        cJSON_AddNumberToObject(root, API_JSON_ULOHY_B, req->ulohy_b);
        cJSON_AddNumberToObject(root, API_JSON_ULOHY_C, req->ulohy_c);
    }

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json_str;
}

// Extracts an optional "message" or "error" string from a JSON object into out.
static void extract_json_message(const cJSON *root, char *out, size_t out_size)
{
    if (!cJSON_IsObject(root)) {
        return;
    }

    const cJSON *msg = cJSON_GetObjectItemCaseSensitive(root, API_RESP_MESSAGE);
    if (!cJSON_IsString(msg)) {
        msg = cJSON_GetObjectItemCaseSensitive(root, "error");
    }
    if (cJSON_IsString(msg) && msg->valuestring != NULL) {
        strlcpy(out, msg->valuestring, out_size);
    }
}

// Parses the server response body into api_result_t depending on the endpoint.
static void parse_response(api_result_t *res, const char *body, size_t body_len)
{
    cJSON *root = (body_len > 0) ? cJSON_ParseWithLength(body, body_len) : NULL;

    // Any non-200 HTTP status is treated as a server-side failure.
    if (res->http_code != 200) {
        res->status = API_ERR_HTTP_STATUS;
        extract_json_message(root, res->message, sizeof(res->message));
        if (res->message[0] == '\0') {
            snprintf(res->message, sizeof(res->message), "HTTP %d", res->http_code);
        }
        cJSON_Delete(root);
        return;
    }

    if (!cJSON_IsObject(root)) {
        res->status = API_ERR_JSON;
        strlcpy(res->message, "Invalid JSON response", sizeof(res->message));
        cJSON_Delete(root);
        return;
    }

    res->status = API_OK;
    extract_json_message(root, res->message, sizeof(res->message));

    switch (res->op) {
        case API_OP_TEAM_NAME: {
            const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, API_RESP_TEAM_NAME);
            if (cJSON_IsString(item) && item->valuestring != NULL) {
                strlcpy(res->value, item->valuestring, sizeof(res->value));
            } else {
                res->status = API_ERR_JSON;
                strlcpy(res->message, "Bad team_name JSON", sizeof(res->message));
            }
            break;
        }

        case API_OP_TEAM_BALANCE: {
            const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, API_RESP_TEAM_BALANCE);
            if (cJSON_IsNumber(item)) {
                res->balance = (int32_t)item->valuedouble;
                snprintf(res->value, sizeof(res->value), "%" PRId32, res->balance);
            } else {
                res->status = API_ERR_JSON;
                strlcpy(res->message, "Bad team_balance JSON", sizeof(res->message));
            }
            break;
        }

        case API_OP_BUY:
        case API_OP_RETURN_LAST: {
            const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, API_RESP_SUCCESS);
            if (cJSON_IsBool(item)) {
                res->success = cJSON_IsTrue(item);
            } else {
                res->status = API_ERR_JSON;
                strlcpy(res->message, "Bad success JSON", sizeof(res->message));
            }
            break;
        }

        case API_OP_CHECK_SERVER:
            break;
    }

    cJSON_Delete(root);
}

static void execute_request(const api_req_t *req)
{
    api_result_t res = {
        .req_id = req->req_id,
        .op     = req->op,
        .status = API_ERR_HTTP,
    };

    if (!app_wifi_is_connected()) {
        http_json_close();
        res.status = API_ERR_NO_WIFI;
        strlcpy(res.message, "WiFi nepripojena", sizeof(res.message));
        goto post_result;
    }

    if (req->op == API_OP_CHECK_SERVER) {
        if (http_json_server_reachable(API_SERVER_CHECK_TIMEOUT_MS)) {
            res.status  = API_OK;
            res.success = true;
        } else {
            res.status = API_ERR_HTTP;
            strlcpy(res.message, "Server nedostupny", sizeof(res.message));
        }
        goto post_result;
    }

    char *body = build_request_json(req);
    if (body == NULL) {
        res.status = API_ERR_JSON;
        strlcpy(res.message, "JSON build failed", sizeof(res.message));
        goto post_result;
    }

    ESP_LOGI(TAG, "TX [%s]: %s", k_endpoints[req->op], body);
    http_json_resp_t http = http_json_get(k_endpoints[req->op], body, s_resp_buf, sizeof(s_resp_buf));
    free(body);

    if (http.err != ESP_OK) {
        res.status = API_ERR_HTTP;
        strlcpy(res.message, "Server nedostupny", sizeof(res.message));
        goto post_result;
    }

    ESP_LOGI(TAG, "RX [%s] HTTP %d: %.*s", k_endpoints[req->op], http.status_code, (int)http.body_len, s_resp_buf);
    res.http_code = http.status_code;
    parse_response(&res, s_resp_buf, http.body_len);

post_result: {
        app_event_t ev = {
            .type     = EVT_API_RESULT,
            .data.api = res,
        };
        events_post(&ev);
    }
}

static void api_task(void *arg)
{
    (void)arg;
    api_req_t req;

    for (;;) {
        if (xQueueReceive(s_req_queue, &req, portMAX_DELAY) == pdTRUE) {
            execute_request(&req);
        }
    }
}

static uint32_t enqueue_request(api_op_t op, const char *team_rfid,
                                uint8_t ulohy_a, uint8_t ulohy_b, uint8_t ulohy_c)
{
    if (s_req_queue == NULL) {
        ESP_LOGE(TAG, "api_setup() has not been called");
        return 0;
    }

    if (op != API_OP_RETURN_LAST && op != API_OP_CHECK_SERVER &&
        (team_rfid == NULL || team_rfid[0] == '\0')) {
        ESP_LOGE(TAG, "Missing team_rfid for op %d", op);
        return 0;
    }

    if (op == API_OP_BUY && ulohy_a == 0 && ulohy_b == 0 && ulohy_c == 0) {
        ESP_LOGE(TAG, "Empty ulohy counts for API_OP_BUY");
        return 0;
    }

    uint32_t id = s_next_req_id++;
    if (s_next_req_id == 0) {
        s_next_req_id = 1; // Reserve 0 as "failed to queue"
    }

    api_req_t req = {
        .req_id  = id,
        .op      = op,
        .ulohy_a = ulohy_a,
        .ulohy_b = ulohy_b,
        .ulohy_c = ulohy_c,
    };
    if (team_rfid != NULL) {
        strlcpy(req.team_rfid, team_rfid, sizeof(req.team_rfid));
    }

    if (xQueueSend(s_req_queue, &req, 0) != pdTRUE) {
        ESP_LOGW(TAG, "API request queue full, dropping op %d", op);
        return 0;
    }

    return id;
}

void api_setup(void)
{
    s_req_queue = xQueueCreate(API_QUEUE_LEN, sizeof(api_req_t));
    xTaskCreate(api_task, "api_task", API_TASK_STACK, NULL, API_TASK_PRIO, NULL);
    ESP_LOGI(TAG, "api worker setup finished");
}

bool api_is_server_running(int timeout_ms)
{
    if (!app_wifi_is_connected()) {
        ESP_LOGW(TAG, "Server check failed: Wi-Fi is not connected (CONFIG_SV_SERVER=%s)", CONFIG_SV_SERVER);
        return false;
    }
    return http_json_server_reachable(timeout_ms);
}

uint32_t api_get_team_name(const char *team_rfid)
{
    return enqueue_request(API_OP_TEAM_NAME, team_rfid, 0, 0, 0);
}

uint32_t api_get_team_balance(const char *team_rfid)
{
    return enqueue_request(API_OP_TEAM_BALANCE, team_rfid, 0, 0, 0);
}

uint32_t api_buy(const char *team_rfid, uint8_t ulohy_a, uint8_t ulohy_b, uint8_t ulohy_c)
{
    return enqueue_request(API_OP_BUY, team_rfid, ulohy_a, ulohy_b, ulohy_c);
}

uint32_t api_return_last_action(void)
{
    return enqueue_request(API_OP_RETURN_LAST, NULL, 0, 0, 0);
}

uint32_t api_check_server(void)
{
    return enqueue_request(API_OP_CHECK_SERVER, NULL, 0, 0, 0);
}
