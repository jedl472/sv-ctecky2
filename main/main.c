#include <driver/gpio.h>
#include <driver/uart.h>
#include <driver/spi_master.h>
#include <esp_log.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "sdkconfig.h"

#include "events.h"
#include "lcd.h"
#include "ui.h"
#include "ui_draw.h"
#include "input.h"
#include "nfc.h"
#include "wifi.h"
#include "api.h"

static const char *TAG = "main";


void cb_request_return_last(ui_state_t *ui) {
    if (!(ui->sys_info.connected)) {
        ui_show_error(ui, "WIFI ERROR", "Neni pripojena wifi", NULL);
        return;
    }

    uint32_t req_id = api_return_last_action();
    if (req_id == 0) {
        ui_show_error(ui, "API ERROR", "Fronta plna", NULL);
        return;
    }

    ui_show_busy(ui, UI_BUSY_RETURN_LAST, "VRACENI", "Vracim akci...", false, req_id);
}

void cb_request_buy(ui_state_t *ui) {
    if (!(ui->sys_info.connected)) {
        ui_show_error(ui, "WIFI ERROR", "Neni pripojena wifi", NULL);
        return;
    }

    if (ui->request.task_count == 0) {
        return;
    }

    uint8_t count_a = 0;
    uint8_t count_b = 0;
    uint8_t count_c = 0;
    for (uint8_t i = 0; i < ui->request.task_count; i++) {
        if (ui->request.tasks[i] == 'A') {
            count_a++;
        } else if (ui->request.tasks[i] == 'B') {
            count_b++;
        } else if (ui->request.tasks[i] == 'C') {
            count_c++;
        }
    }

    ESP_LOGI(TAG, "invoked buy request: A=%u B=%u C=%u",
             (unsigned)count_a, (unsigned)count_b, (unsigned)count_c);

    uint32_t req_id = api_buy(ui->sys_info.last_rfid, count_a, count_b, count_c);
    if (req_id == 0) {
        ui->request.task_count = 0;
        ui_show_error(ui, "API ERROR", "Fronta plna", NULL);
        return;
    }

    ui_show_busy(ui, UI_BUSY_BUY, "NAKUP", "Odesilam nakup...", false, req_id);
}

void cb_soft_reboot(ui_state_t *ui) {
    ESP_LOGI(TAG, "invoking soft reboot callback");
    ui_set_screen(ui, SCREEN_IDLE);
    ui_show_toast(ui, "rebooting...", 9999);
    ui_render(ui);
    esp_restart();
}

void cb_connect_wifi(ui_state_t *ui, uint8_t index) {
    if (wifi_networks == NULL || index >= wifi_network_count) {
        ui_show_error(ui, "WIFI ERROR", "Neplatna sit", NULL);
        return;
    }

    esp_err_t err = app_wifi_connect(wifi_networks[index].ssid, wifi_networks[index].psk);
    if (err == ESP_OK) {
        ui_show_busy(ui, UI_BUSY_WIFI, "WIFI", "Pripojovani WiFi...", true, 0);
    } else {
        ui_show_error(ui, "WIFI ERROR", "Nelze pripojit", NULL);
    }
}

void cb_disconnect_wifi(ui_state_t *ui) {
    // Clear connected flag before disconnecting so the resulting
    // EVT_WIFI_DISCONNECTED is treated as an intentional disconnect, not an error.
    ui->sys_info.connected = false;
    snprintf(ui->sys_info.ip_str, sizeof(ui->sys_info.ip_str), "0.0.0.0");
    snprintf(ui->sys_info.gw_str, sizeof(ui->sys_info.gw_str), "0.0.0.0");
    ui->dirty = true;

    esp_err_t err = app_wifi_disconnect();
    if (err != ESP_OK) {
        ui_show_toast(ui, "WiFi error", 2000);
    } else if (!ui->toast.active) {
        ui_show_toast(ui, "WiFi odpojena", 1500);
    }
}

static void handle_ui_cmd(ui_state_t *ui, ui_cmd_t cmd) {
    switch (cmd.type) {
        case UI_CMD_NONE:
            break;
        case UI_CMD_RETURN_LAST:
            cb_request_return_last(ui);
            break;
        case UI_CMD_REBOOT:
            cb_soft_reboot(ui);
            break;
        case UI_CMD_CONNECT_WIFI:
            cb_connect_wifi(ui, cmd.index);
            break;
        case UI_CMD_DISCONNECT_WIFI:
            cb_disconnect_wifi(ui);
            break;
        case UI_CMD_BUY:
            cb_request_buy(ui);
            break;
    }
}


void server_device_task(void *args) {
    (void)args;
    ESP_LOGI(TAG, "boot finished");

    ui_state_t ui;
    ui_init(&ui, SCREEN_IDLE);

    // Automatically connect to the first configured Wi-Fi network on boot
    // using the cancellable SCREEN_BUSY flow.
    if (wifi_network_count > 0 && wifi_networks != NULL) {
        cb_connect_wifi(&ui, 0);
    }

    ui_render(&ui);
    ui.dirty = false;

    app_event_t ev;

    while (true) {
        TickType_t wait = ui_next_timeout_ticks(&ui);

        // Process one event per render cycle so screen transitions (e.g. SCREEN_BUSY,
        // SCREEN_ERROR) are always displayed before handling subsequent queued events.
        if (events_receive(&ev, wait)) {
            ui_cmd_t cmd = ui_handle_event(&ui, &ev);
            handle_ui_cmd(&ui, cmd);
        }

        ui_check_timers(&ui);

        if (ui.dirty) {
            ui_render(&ui);
            ui.dirty = false;
        }
    }
} /* void server_device_task */


#define USB_UART_BUF_SIZE (4096)

void usb_device_task(void *args) {
    (void)args;
    app_event_t ev;

    uint8_t tx_buffer[10];
    uint8_t checksum;

    while (true) {
        if (events_receive(&ev, portMAX_DELAY) && ev.type == EVT_NFC_TAG) {
            //prefix bytes
            tx_buffer[0] = 0xAA;
            tx_buffer[1] = 0x55;

            //xor checksum
            checksum = 0;
            for (int i = 0; i < 7; i++) {
                tx_buffer[2 + i] = ev.data.nfc.uid[i];
                checksum ^= ev.data.nfc.uid[i];
            }

            tx_buffer[9] = checksum;

            uart_write_bytes(UART_NUM_0, tx_buffer, sizeof(tx_buffer));
        }
    }
} /* void usb_device_task */


void app_main(void) {
    events_setup();
    input_setup();
    lcd_setup();

    ui_state_t boot_ui;
    ui_init(&boot_ui, SCREEN_BOOT);
    ui_render(&boot_ui);

    nfc_setup();

    #ifdef CONFIG_SV_SYS_MODE_SERVER
        api_setup();

        ESP_ERROR_CHECK(app_wifi_init());

        xTaskCreate(server_device_task, "server_device_task", 4096, NULL, 2, NULL);

        ESP_LOGI(TAG, "boot into server mode successful");
    #endif /* ifdef CONFIG_SV_SYS_MODE_SERVER */

    #ifdef CONFIG_SV_SYS_MODE_USB
        ui_init(&boot_ui, SCREEN_USB_MODE);
        ui_render(&boot_ui);

        ESP_LOGI(TAG, "boot into USB mode successful");

        uart_config_t uart_config = {
            .baud_rate = 115200,
            .data_bits = UART_DATA_8_BITS,
            .parity    = UART_PARITY_DISABLE,
            .stop_bits = UART_STOP_BITS_1,
            .flow_ctrl = UART_HW_FLOWCTRL_DISABLE
        };

        uart_driver_install(UART_NUM_0, USB_UART_BUF_SIZE * 2, 0, 0, NULL, 0);
        uart_param_config(UART_NUM_0, &uart_config);

        xTaskCreate(usb_device_task, "usb_device_task", 4096, NULL, 2, NULL);
    #endif /* ifdef CONFIG_SV_SYS_MODE_USB */
}
