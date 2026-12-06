/*
 * Stavový automat UI (obrazovky, menu stack, časované zprávy).
 * Žádné přímé vykreslování na displej — to řeší čistě ui_draw.c.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "events.h"

#define UI_MENU_MAX_DEPTH    4
#define UI_MENU_VISIBLE_ROWS 4
#define UI_BUY_BUF_MAX       16

typedef enum {
    SCREEN_BOOT,
    SCREEN_IDLE,
    SCREEN_BUSY,
    SCREEN_ERROR,
    SCREEN_REQUEST,
    SCREEN_MENU,
    SCREEN_SYS_INFO,
    SCREEN_USB_MODE,
} ui_screen_t;

typedef enum {
    UI_BUSY_NONE = 0,
    UI_BUSY_WIFI,
    UI_BUSY_SERVER_CHECK,
    UI_BUSY_TEAM_LOAD,
    UI_BUSY_BUY,
    UI_BUSY_RETURN_LAST,
} ui_busy_kind_t;

typedef enum {
    MENU_MAIN,
    MENU_SYSTEM,
    MENU_WIFI,
} ui_menu_id_t;

typedef enum {
    UI_CMD_NONE = 0,
    UI_CMD_RETURN_LAST,
    UI_CMD_REBOOT,
    UI_CMD_CONNECT_WIFI,
    UI_CMD_DISCONNECT_WIFI,
    UI_CMD_BUY,
} ui_cmd_type_t;

typedef struct {
    ui_cmd_type_t type;
    uint8_t       index;
    char          rfid[7];
} ui_cmd_t;

typedef struct {
    ui_menu_id_t id;
    uint8_t      cursor;
    uint8_t      scroll;
} ui_menu_frame_t;

typedef struct {
    bool    active;
    char    text[32];
    int64_t expires_us; // 0 = nezmizí automaticky
} ui_toast_t;

typedef struct {
    ui_screen_t screen;
    bool        dirty;

    ui_toast_t  toast;

    ui_menu_frame_t menu_stack[UI_MENU_MAX_DEPTH];
    uint8_t         menu_depth;

    struct {
        char     team_name[40];
        char     balance[16];
        char     tasks[UI_BUY_BUF_MAX]; // ordered buffer of 'A', 'B', 'C'
        uint8_t  task_count;            // number of queued tasks
        uint32_t name_req_id;           // in-flight team_info_name req_id
        uint32_t balance_req_id;        // in-flight team_info_balance req_id
        bool     name_loaded;
        bool     balance_loaded;
    } request;

    struct {
        ui_busy_kind_t kind;
        char           title[20];
        char           message[32];
        bool           cancellable;
        uint32_t       req_id; // active req_id for SERVER_CHECK / BUY / RETURN_LAST
    } busy;

    struct {
        char ip_str[16];
        char gw_str[16];
        bool connected;
        char last_rfid[API_TEAM_RFID_MAX_LEN];
    } sys_info;

    struct {
        char        title[20];
        char        message[64];
        char        detail[24];
        ui_screen_t return_to;
        int64_t     shown_us;
    } error;
} ui_state_t;

void ui_init(ui_state_t *ui, ui_screen_t initial_screen);
void ui_set_screen(ui_state_t *ui, ui_screen_t screen);
void ui_show_toast(ui_state_t *ui, const char *msg, uint32_t timeout_ms);
void ui_show_busy(ui_state_t *ui, ui_busy_kind_t kind, const char *title,
                  const char *message, bool cancellable, uint32_t req_id);
void ui_show_error(ui_state_t *ui, const char *title, const char *message, const char *detail);

ui_cmd_t ui_handle_event(ui_state_t *ui, const app_event_t *ev);
void ui_check_timers(ui_state_t *ui);
TickType_t ui_next_timeout_ticks(const ui_state_t *ui);

const char *ui_menu_title(ui_menu_id_t menu_id);
size_t ui_menu_item_count(ui_menu_id_t menu_id);
const char *ui_menu_item_label(ui_menu_id_t menu_id, size_t index);
bool ui_menu_item_is_submenu(ui_menu_id_t menu_id, size_t index);
