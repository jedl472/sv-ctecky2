#include "input.h"
#include "events.h"

#include <stdbool.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <driver/gpio.h>
#include "freertos/task.h"

static const char *TAG = "input";

#define BTN_POLL_PERIOD_US (10 * 1000) // 10 ms
#define BTN_DEBOUNCE_COUNT 3           // 30 ms stabilního stavu

static const gpio_num_t k_button_pins[BTN_COUNT] = {
    GPIO_NUM_27,
    GPIO_NUM_26,
    GPIO_NUM_14,
    GPIO_NUM_33,
    GPIO_NUM_32,
    GPIO_NUM_25
};

typedef struct {
    bool    pressed; // stabilní (debouncovaný) stav: true = stisknuto
    uint8_t count;   // počet po sobě jdoucích vzorků s opačným stavem
} btn_debounce_t;

static btn_debounce_t s_btns[BTN_COUNT];
static esp_timer_handle_t s_poll_timer = NULL;

static void btn_poll_cb(void *arg) {
    (void)arg;
    uint32_t now = xTaskGetTickCount();

    for (int i = 0; i < BTN_COUNT; i++) {
        bool raw_pressed = (gpio_get_level(k_button_pins[i]) == 0); // active-low (pull-up)

        if (raw_pressed == s_btns[i].pressed) {
            s_btns[i].count = 0;
            continue;
        }

        s_btns[i].count++;
        if (s_btns[i].count >= BTN_DEBOUNCE_COUNT) {
            s_btns[i].pressed = raw_pressed;
            s_btns[i].count   = 0;

            ESP_LOGI(TAG, "btn %d %s", i, raw_pressed ? "pressed" : "released");

            app_event_t app_ev = {
                .type = EVT_BUTTON,
                .data.btn = {
                    .id     = (button_id_t)i,
                    .action = raw_pressed ? ACTION_BTN_PRESS : ACTION_BTN_RELEASE,
                    .time   = now,
                },
            };
            events_post(&app_ev);
        }
    }
}

void input_setup(void) {
    uint64_t pin_mask = 0;
    for (int i = 0; i < BTN_COUNT; i++) {
        pin_mask |= (1ULL << k_button_pins[i]);
    }

    gpio_config_t io_conf = {
        .pin_bit_mask = pin_mask,
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&io_conf));

    for (int i = 0; i < BTN_COUNT; i++) {
        s_btns[i].pressed = (gpio_get_level(k_button_pins[i]) == 0);
        s_btns[i].count   = 0;
    }

    const esp_timer_create_args_t timer_args = {
        .callback = btn_poll_cb,
        .arg      = NULL,
        .name     = "btn_poll",
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &s_poll_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(s_poll_timer, BTN_POLL_PERIOD_US));

    ESP_LOGI(TAG, "input polling setup finished");
}
