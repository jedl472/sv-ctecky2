#include "events.h"

#include <esp_log.h>
#include "freertos/queue.h"

static const char *TAG = "events";

#define APP_EVENT_QUEUE_LEN 16

static QueueHandle_t s_event_queue = NULL;

void events_setup(void) {
    s_event_queue = xQueueCreate(APP_EVENT_QUEUE_LEN, sizeof(app_event_t));
    ESP_LOGI(TAG, "event queue setup finished");
}

bool events_post(const app_event_t *event) {
    if (s_event_queue == NULL || event == NULL) {
        return false;
    }
    return xQueueSend(s_event_queue, event, 0) == pdTRUE;
}

bool events_receive(app_event_t *event, TickType_t timeout_ticks) {
    if (s_event_queue == NULL || event == NULL) {
        return false;
    }
    return xQueueReceive(s_event_queue, event, timeout_ticks) == pdTRUE;
}
