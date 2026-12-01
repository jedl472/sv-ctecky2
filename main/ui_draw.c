#include "ui_draw.h"

#include "sdkconfig.h"
#include "lcd.h"
#include "ui_assets.h"

static void draw_boot(u8g2_t *u8g2) {
    u8g2_SetFont(u8g2, u8g2_font_5x8_tf);
    u8g2_DrawXBM(u8g2, 0, -4, 128, 64, xbm_strela_vlna_logo);
    u8g2_DrawStr(u8g2, 0, 60, "booting...");
}

static void draw_usb_mode(u8g2_t *u8g2) {
    u8g2_SetFont(u8g2, u8g2_font_5x8_tf);
    u8g2_DrawXBM(u8g2, 0, -4, 128, 64, xbm_strela_vlna_logo);
    u8g2_DrawStr(u8g2, 0, 60, "USB mode");
}

static void draw_idle(u8g2_t *u8g2, const ui_state_t *ui) {
    u8g2_SetFont(u8g2, u8g2_font_5x8_tf);
    int y_offset = ui->toast.active ? -4 : 0;
    u8g2_DrawXBM(u8g2, 0, y_offset, 128, 64, xbm_strela_vlna_logo);
}

static void draw_idle_no_wifi(u8g2_t *u8g2, const ui_state_t *ui) {
    u8g2_SetFont(u8g2, u8g2_font_5x8_tf);
    u8g2_DrawXBM(u8g2, 0, -5, 128, 64, xbm_strela_vlna_logo);

    u8g2_DrawBox(u8g2, 0, 53, 128, 11);
    u8g2_SetDrawColor(u8g2, 0);
    u8g2_DrawStr(u8g2, 2, 62, "WIFI NEPRIPOJENA");
    u8g2_SetDrawColor(u8g2, 1);
}

static void draw_request(u8g2_t *u8g2, const ui_state_t *ui) {
    u8g2_SetFont(u8g2, u8g2_font_6x10_tf);
    u8g2_DrawFrame(u8g2, -1, 0, 130, 12);
    u8g2_DrawStr(u8g2, 10, 10, "Nastavte parametry");

    u8g2_SetFont(u8g2, u8g2_font_5x8_tf);
    u8g2_DrawStr(u8g2, 0, 21, "Nazev tymu: ");
    u8g2_DrawStr(u8g2, 64, 21, ui->request.team_name);
    u8g2_DrawStr(u8g2, 0, 30, "Stav uctu: ");
    u8g2_DrawStr(u8g2, 64, 30, ui->request.balance);
    u8g2_DrawStr(u8g2, 0, 37, "-------------------------");
    u8g2_DrawStr(u8g2, 5, 44, "Typ ulohy: ");
    u8g2_DrawStr(u8g2, 64, 44, ui->request.task_type);
    u8g2_DrawStr(u8g2, 5, 54, "Typ akce:  ");

    u8g2_SetDrawColor(u8g2, 0);
    u8g2_DrawBox(u8g2, 64, 47, 64, 10);
    u8g2_SetDrawColor(u8g2, 1);

    u8g2_DrawStr(u8g2, 64, 54, ui->request.action);
}

static void draw_menu(u8g2_t *u8g2, const ui_state_t *ui) {
    if (ui->menu_depth == 0) {
        return;
    }
    
    u8g2_DrawXBM(u8g2, 64, 25, 80, 40, xbm_strela_vlna_logo_small);
    u8g2_SetFont(u8g2, u8g2_font_5x8_tf);
    
    const ui_menu_frame_t *frame = &ui->menu_stack[ui->menu_depth - 1];
    size_t count = ui_menu_item_count(frame->id);

    if (count == 0) {
        u8g2_DrawStr(u8g2, 10, 8, "(prazdne)");
        return;
    }

    for (uint8_t row = 0; row < UI_MENU_VISIBLE_ROWS; row++) {
        size_t idx = frame->scroll + row;
        if (idx >= count) {
            break;
        }
        int y = (10 * row) + 8;
        u8g2_DrawStr(u8g2, 10, y, ui_menu_item_label(frame->id, idx));
        if (idx == frame->cursor) {
            u8g2_DrawStr(u8g2, 0, y, ">");
        }
    }
}

static void draw_sys_info(u8g2_t *u8g2, const ui_state_t *ui) {
    u8g2_SetFont(u8g2, u8g2_font_profont10_tf);

    u8g2_DrawStr(u8g2, 0, 10, "verze: ");
    u8g2_DrawStr(u8g2, 35, 10, CONFIG_SV_SOFTWARE_VERSION);

    u8g2_DrawStr(u8g2, 100, 10, "ID:");
    u8g2_DrawStr(u8g2, 117, 10, CONFIG_SV_DEVICE_ID);

    u8g2_DrawStr(u8g2, 0, 25, "IP:");
    u8g2_DrawStr(u8g2, 0, 35, "GW:");
    u8g2_DrawStr(u8g2, 0, 50, "server:");

    u8g2_DrawStr(u8g2, 20, 25, ui->sys_info.ip_str);
    u8g2_DrawStr(u8g2, 20, 35, ui->sys_info.gw_str);
    u8g2_DrawStr(u8g2, 0, 60, "<server>");
}

static void draw_toast_overlay(u8g2_t *u8g2, const char *text) {
    u8g2_SetFont(u8g2, u8g2_font_5x8_tf);
    u8g2_SetDrawColor(u8g2, 0);
    u8g2_DrawBox(u8g2, 0, 52, 128, 12);
    u8g2_SetDrawColor(u8g2, 1);
    u8g2_DrawStr(u8g2, 0, 60, text);
}

void ui_render(const ui_state_t *ui) {
    u8g2_t *u8g2 = lcd_handle();

    u8g2_ClearBuffer(u8g2);
    u8g2_SetDrawColor(u8g2, 1);

    switch (ui->screen) {
        case SCREEN_BOOT:     draw_boot(u8g2);          break;
        case SCREEN_IDLE:     draw_idle(u8g2, ui);      break;
        case SCREEN_IDLE_NO_WIFI: draw_idle_no_wifi(u8g2, ui);      break;
        case SCREEN_REQUEST:  draw_request(u8g2, ui);   break;
        case SCREEN_MENU:     draw_menu(u8g2, ui);      break;
        case SCREEN_SYS_INFO: draw_sys_info(u8g2, ui);  break;
        case SCREEN_USB_MODE: draw_usb_mode(u8g2);      break;
    }

    if (ui->toast.active) {
        draw_toast_overlay(u8g2, ui->toast.text);
    }

    u8g2_SendBuffer(u8g2);
}
