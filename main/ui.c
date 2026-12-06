#include "ui.h"

#include <stdio.h>
#include <string.h>
#include <esp_timer.h>

#include "api.h"
#include "wifi.h"

typedef enum {
    MENU_ACT_SUBMENU,
    MENU_ACT_SCREEN,
    MENU_ACT_CMD,
} menu_action_t;

typedef struct {
    const char   *label;
    menu_action_t action;
    uint8_t       target;
    bool          close_on_ok;
} menu_item_t;

static const menu_item_t k_menu_main[] = {
    { "Vratit posledni akci", MENU_ACT_CMD,     UI_CMD_RETURN_LAST, true  },
    { "System",               MENU_ACT_SUBMENU, MENU_SYSTEM,        false },
};

static const menu_item_t k_menu_system[] = {
    { "System info",     MENU_ACT_SCREEN,  SCREEN_SYS_INFO,        false },
    { "Connect wifi",    MENU_ACT_SUBMENU, MENU_WIFI,              false },
    { "Disconnect wifi", MENU_ACT_CMD,     UI_CMD_DISCONNECT_WIFI, true  },
    { "Reboot",          MENU_ACT_CMD,     UI_CMD_REBOOT,          true  },
};

#define ARRAY_LEN(arr) (sizeof(arr) / sizeof((arr)[0]))
#define UI_ERROR_LOCKOUT_US (300LL * 1000LL) // 300 ms guard against accidental dismiss

static void clear_busy(ui_state_t *ui) {
    ui->busy.kind        = UI_BUSY_NONE;
    ui->busy.cancellable = false;
    ui->busy.req_id      = 0;
}

static void menu_push(ui_state_t *ui, ui_menu_id_t menu_id) {
    if (ui->menu_depth >= UI_MENU_MAX_DEPTH) {
        return;
    }
    ui->menu_stack[ui->menu_depth] = (ui_menu_frame_t){
        .id     = menu_id,
        .cursor = 0,
        .scroll = 0,
    };
    ui->menu_depth++;
    ui->screen = SCREEN_MENU;
    ui->dirty  = true;
}

static void menu_pop(ui_state_t *ui) {
    if (ui->menu_depth > 0) {
        ui->menu_depth--;
    }
    if (ui->menu_depth == 0) {
        ui->screen = SCREEN_IDLE;
    }
    ui->dirty = true;
}

const char *ui_menu_title(ui_menu_id_t menu_id) {
    switch (menu_id) {
        case MENU_MAIN:   return "MENU";
        case MENU_SYSTEM: return "SYSTEM";
        case MENU_WIFI:   return "WIFI";
    }
    return "MENU";
}

size_t ui_menu_item_count(ui_menu_id_t menu_id) {
    switch (menu_id) {
        case MENU_MAIN:   return ARRAY_LEN(k_menu_main);
        case MENU_SYSTEM: return ARRAY_LEN(k_menu_system);
        case MENU_WIFI:   return wifi_network_count;
    }
    return 0;
}

const char *ui_menu_item_label(ui_menu_id_t menu_id, size_t index) {
    switch (menu_id) {
        case MENU_MAIN:
            return (index < ARRAY_LEN(k_menu_main)) ? k_menu_main[index].label : "";
        case MENU_SYSTEM:
            return (index < ARRAY_LEN(k_menu_system)) ? k_menu_system[index].label : "";
        case MENU_WIFI:
            if (wifi_networks != NULL && index < wifi_network_count && wifi_networks[index].ssid != NULL) {
                return wifi_networks[index].ssid;
            }
            return "";
    }
    return "";
}

bool ui_menu_item_is_submenu(ui_menu_id_t menu_id, size_t index) {
    switch (menu_id) {
        case MENU_MAIN:
            return (index < ARRAY_LEN(k_menu_main)) && (k_menu_main[index].action == MENU_ACT_SUBMENU);
        case MENU_SYSTEM:
            return (index < ARRAY_LEN(k_menu_system)) && (k_menu_system[index].action == MENU_ACT_SUBMENU);
        case MENU_WIFI:
            return false;
    }
    return false;
}

void ui_init(ui_state_t *ui, ui_screen_t initial_screen) {
    memset(ui, 0, sizeof(*ui));
    ui->screen = initial_screen;
    ui->dirty  = true;

    snprintf(ui->request.team_name, sizeof(ui->request.team_name), "Tym");
    snprintf(ui->request.balance,   sizeof(ui->request.balance),   "---");
    ui->request.task_count = 0;

    snprintf(ui->sys_info.ip_str, sizeof(ui->sys_info.ip_str), "0.0.0.0");
    snprintf(ui->sys_info.gw_str, sizeof(ui->sys_info.gw_str), "0.0.0.0");

    ui->error.return_to = initial_screen;
}

void ui_set_screen(ui_state_t *ui, ui_screen_t screen) {
    if (ui->screen != screen) {
        ui->screen = screen;
        ui->dirty  = true;
    }
}

void ui_show_toast(ui_state_t *ui, const char *msg, uint32_t timeout_ms) {
    snprintf(ui->toast.text, sizeof(ui->toast.text), "%s", (msg != NULL) ? msg : "");
    ui->toast.active     = true;
    ui->toast.expires_us = (timeout_ms == 0) ? 0 : (esp_timer_get_time() + (int64_t)timeout_ms * 1000LL);
    ui->dirty            = true;
}

void ui_show_busy(ui_state_t *ui, ui_busy_kind_t kind, const char *title,
                  const char *message, bool cancellable, uint32_t req_id) {
    ui->toast.active     = false;
    ui->busy.kind        = kind;
    ui->busy.cancellable = cancellable;
    ui->busy.req_id      = req_id;
    snprintf(ui->busy.title,   sizeof(ui->busy.title),   "%s", (title   != NULL && title[0] != '\0') ? title   : "CEKEJTE");
    snprintf(ui->busy.message, sizeof(ui->busy.message), "%s", (message != NULL) ? message : "");

    ui->screen = SCREEN_BUSY;
    ui->dirty  = true;
}

void ui_show_error(ui_state_t *ui, const char *title, const char *message, const char *detail) {
    ui->toast.active = false;

    if (ui->screen == SCREEN_BUSY) {
        clear_busy(ui);
        ui->error.return_to = SCREEN_IDLE;
    } else if (ui->screen != SCREEN_ERROR) {
        ui->error.return_to = ui->screen;
    } else if (ui->error.return_to == SCREEN_ERROR) {
        ui->error.return_to = SCREEN_IDLE;
    }

    const char *safe_title = (title != NULL && title[0] != '\0') ? title : "CHYBA";
    snprintf(ui->error.title,   sizeof(ui->error.title),   "%s", safe_title);
    snprintf(ui->error.message, sizeof(ui->error.message), "%s", (message != NULL) ? message : "");
    snprintf(ui->error.detail,  sizeof(ui->error.detail),  "%s", (detail  != NULL) ? detail  : "");
    ui->error.shown_us = esp_timer_get_time();

    ui->screen = SCREEN_ERROR;
    ui->dirty  = true;
}

static ui_cmd_t handle_menu_button(ui_state_t *ui, button_id_t btn) {
    ui_cmd_t cmd = { .type = UI_CMD_NONE, .index = 0 };

    if (ui->menu_depth == 0) {
        ui->screen = SCREEN_IDLE;
        ui->dirty  = true;
        return cmd;
    }

    ui_menu_frame_t *frame = &ui->menu_stack[ui->menu_depth - 1];
    size_t count = ui_menu_item_count(frame->id);

    switch (btn) {
        case BTN_ESC:
            menu_pop(ui);
            break;

        case BTN_UP:
            if (frame->cursor > 0) {
                frame->cursor--;
                if (frame->cursor < frame->scroll) {
                    frame->scroll = frame->cursor;
                }
                ui->dirty = true;
            }
            break;

        case BTN_DOWN:
            if (count > 0 && (size_t)frame->cursor + 1 < count) {
                frame->cursor++;
                if (frame->cursor >= frame->scroll + UI_MENU_VISIBLE_ROWS) {
                    frame->scroll = frame->cursor - UI_MENU_VISIBLE_ROWS + 1;
                }
                ui->dirty = true;
            }
            break;

        case BTN_ENT:
            if (count == 0 || frame->cursor >= count) {
                break;
            }

            if (frame->id == MENU_WIFI) {
                cmd.type       = UI_CMD_CONNECT_WIFI;
                cmd.index      = frame->cursor;
                ui->menu_depth = 0;
                ui->screen     = SCREEN_IDLE;
                ui->dirty      = true;
                break;
            }

            const menu_item_t *items = (frame->id == MENU_MAIN) ? k_menu_main : k_menu_system;
            const menu_item_t *item  = &items[frame->cursor];

            switch (item->action) {
                case MENU_ACT_SUBMENU:
                    menu_push(ui, (ui_menu_id_t)item->target);
                    break;
                case MENU_ACT_SCREEN:
                    ui_set_screen(ui, (ui_screen_t)item->target);
                    break;
                case MENU_ACT_CMD:
                    cmd.type = (ui_cmd_type_t)item->target;
                    if (item->close_on_ok) {
                        ui->menu_depth = 0;
                        ui->screen     = SCREEN_IDLE;
                        ui->dirty      = true;
                    }
                    break;
            }
            break;

        default:
            break;
    }

    return cmd;
}

static void handle_api_result(ui_state_t *ui, const api_result_t *res) {
    // Strictly match incoming responses to the currently active busy operation
    // so stale/cancelled responses never corrupt the UI.
    if (ui->screen != SCREEN_BUSY) {
        return;
    }

    switch (res->op) {
        case API_OP_TEAM_NAME:
            if (ui->busy.kind != UI_BUSY_TEAM_LOAD || res->req_id != ui->request.name_req_id) {
                return;
            }
            break;
        case API_OP_TEAM_BALANCE:
            if (ui->busy.kind != UI_BUSY_TEAM_LOAD || res->req_id != ui->request.balance_req_id) {
                return;
            }
            break;
        case API_OP_CHECK_SERVER:
            if (ui->busy.kind != UI_BUSY_SERVER_CHECK || res->req_id != ui->busy.req_id) {
                return;
            }
            break;
        case API_OP_BUY:
            if (ui->busy.kind != UI_BUSY_BUY || res->req_id != ui->busy.req_id) {
                return;
            }
            break;
        case API_OP_RETURN_LAST:
            if (ui->busy.kind != UI_BUSY_RETURN_LAST || res->req_id != ui->busy.req_id) {
                return;
            }
            break;
    }

    if (res->status != API_OK) {
        ui->request.name_req_id    = 0;
        ui->request.balance_req_id = 0;
        if (res->op == API_OP_BUY) {
            ui->request.task_count = 0;
        }

        char detail[24] = "";
        if (res->http_code > 0) {
            snprintf(detail, sizeof(detail), "HTTP %d", res->http_code);
        }

        const char *title = "API ERROR";
        const char *msg   = (res->message[0] != '\0') ? res->message : "Neznama chyba";

        switch (res->status) {
            case API_ERR_NO_WIFI:
                title = "WIFI ERROR";
                msg   = "Neni pripojena wifi";
                break;
            case API_ERR_HTTP:
                title = "SERVER ERROR";
                msg   = (res->op == API_OP_CHECK_SERVER) ? "Server nedostupny" : "Server neodpovida";
                break;
            case API_ERR_HTTP_STATUS:
                title = "SERVER ERROR";
                break;
            case API_ERR_JSON:
                title = "API ERROR";
                msg   = "Neplatna odpoved";
                break;
            case API_OK:
                break;
        }

        ui_show_error(ui, title, msg, detail[0] ? detail : NULL);
        return;
    }

    switch (res->op) {
        case API_OP_CHECK_SERVER:
            clear_busy(ui);
            ui_set_screen(ui, SCREEN_IDLE);
            ui_show_toast(ui, "WiFi pripojena", 2000);
            break;

        case API_OP_TEAM_NAME:
            strlcpy(ui->request.team_name, res->value, sizeof(ui->request.team_name));
            ui->request.name_loaded = true;
            ui->request.name_req_id = 0;
            if (ui->request.name_loaded && ui->request.balance_loaded) {
                clear_busy(ui);
                ui_set_screen(ui, SCREEN_REQUEST);
            }
            break;

        case API_OP_TEAM_BALANCE:
            strlcpy(ui->request.balance, res->value, sizeof(ui->request.balance));
            ui->request.balance_loaded = true;
            ui->request.balance_req_id = 0;
            if (ui->request.name_loaded && ui->request.balance_loaded) {
                clear_busy(ui);
                ui_set_screen(ui, SCREEN_REQUEST);
            }
            break;

        case API_OP_BUY: {
            uint8_t total = ui->request.task_count;
            ui->request.task_count = 0;
            clear_busy(ui);
            if (!res->success) {
                ui_set_screen(ui, SCREEN_IDLE);
                ui_show_error(ui, "NAKUP ZAMITNUT", "Akce se nezdarila",
                              res->message[0] ? res->message : NULL);
            } else {
                ui_set_screen(ui, SCREEN_IDLE);
                if (total > 1) {
                    char toast[24];
                    snprintf(toast, sizeof(toast), "Koupeno (%u)", (unsigned)total);
                    ui_show_toast(ui, toast, 1500);
                } else {
                    ui_show_toast(ui, "Koupeno", 1500);
                }
            }
            break;
        }

        case API_OP_RETURN_LAST:
            clear_busy(ui);
            if (!res->success) {
                ui_set_screen(ui, SCREEN_IDLE);
                ui_show_error(ui, "VRACENI CHYBA", "Nelze vratit akci",
                              res->message[0] ? res->message : NULL);
            } else {
                ui_set_screen(ui, SCREEN_IDLE);
                ui_show_toast(ui, "Akce vracena", 1500);
            }
            break;
    }
}

ui_cmd_t ui_handle_event(ui_state_t *ui, const app_event_t *ev) {
    ui_cmd_t cmd = { .type = UI_CMD_NONE, .index = 0 };

    switch (ev->type) {
        case EVT_WIFI_CONNECTED:
            ui->sys_info.connected = true;
            snprintf(ui->sys_info.ip_str, sizeof(ui->sys_info.ip_str), IPSTR, IP2STR(&ev->data.wifi_connected.ip_info.ip));
            snprintf(ui->sys_info.gw_str, sizeof(ui->sys_info.gw_str), IPSTR, IP2STR(&ev->data.wifi_connected.ip_info.gw));
            ui->dirty = true;

            if (ui->screen == SCREEN_BUSY && ui->busy.kind == UI_BUSY_WIFI) {
                uint32_t req_id = api_check_server();
                if (req_id != 0) {
                    ui_show_busy(ui, UI_BUSY_SERVER_CHECK, "SERVER", "Overuji server...", true, req_id);
                } else {
                    ui_show_error(ui, "API ERROR", "Nelze overit server", NULL);
                }
            } else {
                ui_show_toast(ui, "WiFi pripojena", 2000);
            }
            break;

        case EVT_WIFI_DISCONNECTED: {
            bool was_connected = ui->sys_info.connected;
            ui->sys_info.connected = false;
            snprintf(ui->sys_info.ip_str, sizeof(ui->sys_info.ip_str), "0.0.0.0");
            snprintf(ui->sys_info.gw_str, sizeof(ui->sys_info.gw_str), "0.0.0.0");
            ui->dirty = true;

            if (ui->screen == SCREEN_BUSY) {
                if (ui->busy.kind == UI_BUSY_WIFI) {
                    if (ev->data.wifi_disconnected.will_retry) {
                        snprintf(ui->busy.message, sizeof(ui->busy.message), "Znovu pripojuji...");
                        ui->dirty = true;
                    } else {
                        ui_show_error(ui, "WIFI ERROR", "Pripojeni selhalo", NULL);
                    }
                } else {
                    ui->request.task_count     = 0;
                    ui->request.name_req_id    = 0;
                    ui->request.balance_req_id = 0;
                    ui_show_error(ui, "WIFI ERROR", "WiFi odpojena", NULL);
                }
            } else {
                if (ui->screen == SCREEN_REQUEST) {
                    ui->request.task_count     = 0;
                    ui->request.name_req_id    = 0;
                    ui->request.balance_req_id = 0;
                    ui_set_screen(ui, SCREEN_IDLE);
                }
                if (was_connected && !ev->data.wifi_disconnected.will_retry) {
                    ui_show_error(ui, "WIFI ERROR", "WiFi odpojena", NULL);
                }
            }
            break;
        }

        case EVT_NFC_TAG:
            // Only accept card scans on SCREEN_IDLE so active operations/menus are never interrupted.
            if (ui->screen != SCREEN_IDLE) {
                break;
            }

            if (!(ui->sys_info.connected)) {
                ui_show_error(ui, "WIFI ERROR", "Neni pripojena wifi", NULL);
                break;
            }

            {
                size_t pos = 0;
                ui->sys_info.last_rfid[0] = '\0';
                for (uint8_t i = 0; i < ev->data.nfc.uid_len && pos + 2 < sizeof(ui->sys_info.last_rfid); i++) {
                    pos += (size_t)snprintf(ui->sys_info.last_rfid + pos,
                                            sizeof(ui->sys_info.last_rfid) - pos,
                                            "%02X",
                                            ev->data.nfc.uid[i]);
                }

                strlcpy(ui->request.team_name, "Nacitam...", sizeof(ui->request.team_name));
                strlcpy(ui->request.balance,   "...",        sizeof(ui->request.balance));
                ui->request.task_count     = 0;
                ui->request.name_loaded    = false;
                ui->request.balance_loaded = false;
                ui->request.name_req_id    = api_get_team_name(ui->sys_info.last_rfid);
                ui->request.balance_req_id = api_get_team_balance(ui->sys_info.last_rfid);

                if (ui->request.name_req_id == 0 || ui->request.balance_req_id == 0) {
                    ui->request.name_req_id    = 0;
                    ui->request.balance_req_id = 0;
                    ui_show_error(ui, "API ERROR", "Nelze nacist tym", NULL);
                    break;
                }

                ui_show_busy(ui, UI_BUSY_TEAM_LOAD, "TYM", "Nacitam tym...", true, 0);
            }
            break;

        case EVT_BUTTON:
            if (ev->data.btn.action != ACTION_BTN_PRESS) {
                break;
            }

            switch (ui->screen) {
                case SCREEN_IDLE:
                    if (ev->data.btn.id == BTN_ENT) {
                        menu_push(ui, MENU_MAIN);
                    }
                    break;

                case SCREEN_BUSY:
                    if (ui->busy.cancellable && ev->data.btn.id == BTN_ESC) {
                        if (ui->busy.kind == UI_BUSY_WIFI) {
                            cmd.type = UI_CMD_DISCONNECT_WIFI;
                        }
                        clear_busy(ui);
                        ui->request.name_req_id    = 0;
                        ui->request.balance_req_id = 0;
                        ui_set_screen(ui, SCREEN_IDLE);
                        ui_show_toast(ui, "Zruseno", 1500);
                    }
                    break;

                case SCREEN_MENU:
                    cmd = handle_menu_button(ui, ev->data.btn.id);
                    break;

                case SCREEN_SYS_INFO:
                    if (ev->data.btn.id == BTN_ESC) {
                        ui_set_screen(ui, (ui->menu_depth > 0) ? SCREEN_MENU : SCREEN_IDLE);
                    }
                    break;

                case SCREEN_ERROR:
                    if (esp_timer_get_time() - ui->error.shown_us < UI_ERROR_LOCKOUT_US) {
                        break;
                    }
                    if (ev->data.btn.id == BTN_ESC || ev->data.btn.id == BTN_ENT) {
                        ui_screen_t next = ui->error.return_to;
                        if (next == SCREEN_ERROR || next == SCREEN_BUSY) {
                            next = SCREEN_IDLE;
                        }
                        ui_set_screen(ui, next);
                    }
                    break;

                case SCREEN_REQUEST:
                    switch (ev->data.btn.id) {
                        case BTN_LEFT:
                            if (ui->request.task_count < UI_BUY_BUF_MAX) {
                                ui->request.tasks[ui->request.task_count++] = 'A';
                                ui->dirty = true;
                            }
                            break;
                        case BTN_UP:
                            if (ui->request.task_count < UI_BUY_BUF_MAX) {
                                ui->request.tasks[ui->request.task_count++] = 'B';
                                ui->dirty = true;
                            }
                            break;
                        case BTN_RIGHT:
                            if (ui->request.task_count < UI_BUY_BUF_MAX) {
                                ui->request.tasks[ui->request.task_count++] = 'C';
                                ui->dirty = true;
                            }
                            break;
                        case BTN_DOWN:
                            if (ui->request.task_count > 0) {
                                ui->request.task_count--;
                                ui->dirty = true;
                            }
                            break;
                        case BTN_ENT:
                            if (ui->request.task_count > 0) {
                                cmd.type = UI_CMD_BUY;
                            }
                            break;
                        case BTN_ESC:
                            ui->request.task_count     = 0;
                            ui->request.name_req_id    = 0;
                            ui->request.balance_req_id = 0;
                            ui_set_screen(ui, SCREEN_IDLE);
                            break;
                        default:
                            break;
                    }
                    break;

                default:
                    break;
            }
            break;

        case EVT_API_RESULT:
            handle_api_result(ui, &ev->data.api);
            break;
    }

    return cmd;
}

void ui_check_timers(ui_state_t *ui) {
    if (ui->toast.active && ui->toast.expires_us != 0) {
        if (esp_timer_get_time() >= ui->toast.expires_us) {
            ui->toast.active = false;
            ui->dirty        = true;
        }
    }
}

TickType_t ui_next_timeout_ticks(const ui_state_t *ui) {
    if (!ui->toast.active || ui->toast.expires_us == 0) {
        return portMAX_DELAY;
    }

    int64_t remaining_us = ui->toast.expires_us - esp_timer_get_time();
    if (remaining_us <= 0) {
        return 0;
    }

    TickType_t ticks = pdMS_TO_TICKS((uint32_t)((remaining_us + 999) / 1000));
    return (ticks == 0) ? 1 : ticks;
}
