#include "ui_draw.h"

#include <stdio.h>
#include <string.h>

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
    // Full-size hero logo shifted up slightly to leave room for the footer strip.
    u8g2_DrawXBM(u8g2, 0, 0, 128, 64, xbm_strela_vlna_logo);

    u8g2_SetFont(u8g2, u8g2_font_5x8_tf);

    // // Top-left corner: device ID.
    // char id_buf[16];
    // snprintf(id_buf, sizeof(id_buf), "ID: %s", CONFIG_SV_DEVICE_ID);
    // int id_w = (int)u8g2_GetStrWidth(u8g2, id_buf);
    // u8g2_SetDrawColor(u8g2, 0);
    // u8g2_DrawBox(u8g2, 0, 0, id_w + 4, 10);
    // u8g2_SetDrawColor(u8g2, 1);
    // u8g2_DrawStr(u8g2, 2, 8, id_buf);

    // Top-right corner: Wi-Fi status pill (outlined when online, inverted when offline).
    const char *wifi_txt = ui->sys_info.connected ? "WiFi ON" : "WiFi OFF";
    int wifi_w = (int)u8g2_GetStrWidth(u8g2, wifi_txt);
    int pill_w = wifi_w + 6;
    int pill_x = 128 - pill_w - 1;
    u8g2_SetDrawColor(u8g2, 0);
    u8g2_DrawBox(u8g2, pill_x - 1, 0, pill_w + 2, 11);
    u8g2_SetDrawColor(u8g2, 1);
    if (ui->sys_info.connected) {
        u8g2_DrawRFrame(u8g2, pill_x, 0, pill_w, 10, 2);
        u8g2_DrawStr(u8g2, pill_x + 3, 8, wifi_txt);
    } else {
        u8g2_DrawRBox(u8g2, pill_x, 0, pill_w, 10, 2);
        u8g2_SetDrawColor(u8g2, 0);
        u8g2_DrawStr(u8g2, pill_x + 3, 8, wifi_txt);
        u8g2_SetDrawColor(u8g2, 1);
    }

    const char *menu_txt = "ENT:Menu";
    int menu_x = 2;  //128 - 2 - (int)u8g2_GetStrWidth(u8g2, menu_txt);
    u8g2_DrawStr(u8g2, menu_x, 62, menu_txt);
}

static void draw_truncated_str(u8g2_t *u8g2, int x, int y, int max_w, const char *str) {
    if (max_w <= 0 || str == NULL) {
        return;
    }
    if ((int)u8g2_GetUTF8Width(u8g2, str) <= max_w) {
        u8g2_DrawUTF8(u8g2, x, y, str);
        return;
    }

    char buf[48];
    size_t src_len = strlcpy(buf, str, sizeof(buf) - 2);
    size_t len = strlen(buf);

    // Only strip a trailing partial UTF-8 sequence if strlcpy truncated the input.
    if (src_len >= sizeof(buf) - 2) {
        while (len > 0 && ((uint8_t)buf[len - 1] & 0xC0) == 0x80) {
            len--;
        }
        if (len > 0 && ((uint8_t)buf[len - 1] & 0x80) != 0) {
            len--;
        }
    }

    while (len > 0) {
        // Step back one full UTF-8 codepoint.
        len--;
        while (len > 0 && ((uint8_t)buf[len] & 0xC0) == 0x80) {
            len--;
        }
        buf[len]     = '.';
        buf[len + 1] = '.';
        buf[len + 2] = '\0';
        if ((int)u8g2_GetUTF8Width(u8g2, buf) <= max_w) {
            u8g2_DrawUTF8(u8g2, x, y, buf);
            return;
        }
    }
}

static void draw_request(u8g2_t *u8g2, const ui_state_t *ui) {
    // Compact inverted header: team name on the left, balance right-aligned.
    u8g2_DrawBox(u8g2, 0, 0, 128, 14);
    u8g2_SetDrawColor(u8g2, 0);
    u8g2_SetFont(u8g2, u8g2_font_6x12_te);

    int bal_w = (int)u8g2_GetUTF8Width(u8g2, ui->request.balance);
    int bal_x = 128 - 3 - bal_w;
    if (bal_x < 40) {
        bal_x = 40;
    }
    u8g2_DrawUTF8(u8g2, bal_x, 11, ui->request.balance);
    draw_truncated_str(u8g2, 3, 11, bal_x - 3 - 4, ui->request.team_name);
    u8g2_SetDrawColor(u8g2, 1);

    // Count queued items per category (A / B / C).
    uint8_t counts[3] = { 0, 0, 0 };
    for (uint8_t i = 0; i < ui->request.task_count; i++) {
        if (ui->request.tasks[i] == 'A') {
            counts[0]++;
        } else if (ui->request.tasks[i] == 'B') {
            counts[1]++;
        } else if (ui->request.tasks[i] == 'C') {
            counts[2]++;
        }
    }

    // 3-segment counts bar: A:x | B:y | C:z
    const int bar_x = 4;
    const int bar_y = 16;
    const int bar_w = 120;
    const int bar_h = 14;
    const int seg_w = 40;

    u8g2_DrawRFrame(u8g2, bar_x, bar_y, bar_w, bar_h, 2);
    u8g2_DrawVLine(u8g2, bar_x + seg_w, bar_y, bar_h);
    u8g2_DrawVLine(u8g2, bar_x + seg_w * 2, bar_y, bar_h);

    u8g2_SetFont(u8g2, u8g2_font_6x10_tf);
    static const char labels[3] = { 'A', 'B', 'C' };
    for (int i = 0; i < 3; i++) {
        u8g2_SetDrawColor(u8g2, 1);
        if (counts[i] > 0) {
            int fill_w = (i == 2) ? (seg_w - 2) : (seg_w - 1);
            u8g2_DrawBox(u8g2, bar_x + i * seg_w + 1, bar_y + 1, fill_w, bar_h - 2);
            u8g2_SetDrawColor(u8g2, 0);
        }
        char cell[8];
        snprintf(cell, sizeof(cell), "%c:%u", labels[i], (unsigned)counts[i]);
        int cw = (int)u8g2_GetStrWidth(u8g2, cell);
        int cx = bar_x + i * seg_w + (seg_w - cw) / 2;
        u8g2_DrawStr(u8g2, cx, bar_y + 10, cell);
    }

    // Keep dividers visible when two adjacent segments are both highlighted.
    u8g2_SetDrawColor(u8g2, 0);
    if (counts[0] > 0 && counts[1] > 0) {
        u8g2_DrawVLine(u8g2, bar_x + seg_w, bar_y + 2, bar_h - 4);
    }
    if (counts[1] > 0 && counts[2] > 0) {
        u8g2_DrawVLine(u8g2, bar_x + seg_w * 2, bar_y + 2, bar_h - 4);
    }
    u8g2_SetDrawColor(u8g2, 1);

    // Ordered buffer box showing the queued sequence (tail-scrolled if needed).
    const int buf_x = 4;
    const int buf_y = 33;
    const int buf_w = 120;
    const int buf_h = 18;
    u8g2_DrawRFrame(u8g2, buf_x, buf_y, buf_w, buf_h, 2);

    if (ui->request.task_count == 0) {
        u8g2_SetFont(u8g2, u8g2_font_5x8_tf);
        const char *empty = "Vyberte ulohy";
        int ex = (128 - (int)u8g2_GetStrWidth(u8g2, empty)) / 2;
        u8g2_DrawStr(u8g2, ex, buf_y + 12, empty);
    } else {
        u8g2_SetFont(u8g2, u8g2_font_6x10_tf);
        char seq[UI_BUY_BUF_MAX * 2 + 4];
        const int max_w = buf_w - 8;

        // Build full space-separated sequence, then trim from the left if it overflows.
        size_t pos = 0;
        for (uint8_t i = 0; i < ui->request.task_count && pos + 2 < sizeof(seq); i++) {
            if (i > 0) {
                seq[pos++] = ' ';
            }
            seq[pos++] = ui->request.tasks[i];
        }
        seq[pos] = '\0';

        if ((int)u8g2_GetStrWidth(u8g2, seq) <= max_w) {
            int sx = (128 - (int)u8g2_GetStrWidth(u8g2, seq)) / 2;
            u8g2_DrawStr(u8g2, sx, buf_y + 12, seq);
        } else {
            // Show ".." followed by as many trailing items as fit.
            const char *tail = seq;
            char disp[UI_BUY_BUF_MAX * 2 + 4] = "";
            while (*tail != '\0') {
                snprintf(disp, sizeof(disp), "..%.33s", tail);
                if ((int)u8g2_GetStrWidth(u8g2, disp) <= max_w) {
                    break;
                }
                tail++;
                if (*tail == ' ') {
                    tail++;
                }
            }
            int sx = buf_x + 4;
            u8g2_DrawStr(u8g2, sx, buf_y + 12, disp);
        }
    }

    // Footer hints.
    u8g2_SetFont(u8g2, u8g2_font_5x8_tf);
    if (ui->request.task_count == 0) {
        const char *add_txt = "LEFT:A UP:B RIGHT:C";
        int ax = (128 - (int)u8g2_GetStrWidth(u8g2, add_txt)) / 2;
        u8g2_DrawStr(u8g2, ax, 62, add_txt);
    } else {
        u8g2_DrawStr(u8g2, 2, 62, "ESC:Zrus");
        const char *del_txt = "DOWN:Smaz";
        int dx = 128 - 2 - (int)u8g2_GetStrWidth(u8g2, del_txt);
        u8g2_DrawStr(u8g2, dx, 62, del_txt);
    }
}

static void draw_menu(u8g2_t *u8g2, const ui_state_t *ui) {
    if (ui->menu_depth == 0) {
        return;
    }

    const ui_menu_frame_t *frame = &ui->menu_stack[ui->menu_depth - 1];
    size_t count = ui_menu_item_count(frame->id);

    // Slim inverted header bar: menu title on the left, cursor/total on the right.
    u8g2_DrawBox(u8g2, 0, 0, 128, 10);
    u8g2_SetDrawColor(u8g2, 0);
    u8g2_SetFont(u8g2, u8g2_font_5x8_tf);
    u8g2_DrawStr(u8g2, 3, 8, ui_menu_title(frame->id));
    if (count > 0) {
        char counter[16];
        snprintf(counter, sizeof(counter), "%u/%u", (unsigned)(frame->cursor + 1), (unsigned)count);
        int cw = (int)u8g2_GetStrWidth(u8g2, counter);
        u8g2_DrawStr(u8g2, 128 - 3 - cw, 8, counter);
    }
    u8g2_SetDrawColor(u8g2, 1);

    if (count == 0) {
        const char *empty = "(prazdne)";
        int ex = (128 - (int)u8g2_GetStrWidth(u8g2, empty)) / 2;
        u8g2_DrawStr(u8g2, ex, 36, empty);
        return;
    }

    bool has_scroll = (count > UI_MENU_VISIBLE_ROWS);
    int  pill_w     = has_scroll ? 120 : 124;

    for (uint8_t row = 0; row < UI_MENU_VISIBLE_ROWS; row++) {
        size_t idx = frame->scroll + row;
        if (idx >= count) {
            break;
        }

        int  row_y  = 13 + row * 12;
        int  text_y = row_y + 8;
        bool is_sel = (idx == frame->cursor);
        bool is_sub = ui_menu_item_is_submenu(frame->id, idx);

        if (is_sel) {
            u8g2_DrawRBox(u8g2, 2, row_y, pill_w, 11, 2);
            u8g2_SetDrawColor(u8g2, 0);
        } else {
            u8g2_SetDrawColor(u8g2, 1);
        }

        int max_label_w = pill_w - 8 - (is_sub ? 8 : 0);
        draw_truncated_str(u8g2, 6, text_y, max_label_w, ui_menu_item_label(frame->id, idx));
        if (is_sub) {
            u8g2_DrawStr(u8g2, 2 + pill_w - 8, text_y, ">");
        }
    }
    u8g2_SetDrawColor(u8g2, 1);

    // Slim scrollbar on the right edge when the list overflows 4 rows.
    if (has_scroll) {
        const int track_y = 13;
        const int track_h = 47;
        u8g2_DrawVLine(u8g2, 126, track_y, track_h);

        int thumb_h = (int)((track_h * UI_MENU_VISIBLE_ROWS) / count);
        if (thumb_h < 8) {
            thumb_h = 8;
        }
        size_t max_scroll = count - UI_MENU_VISIBLE_ROWS;
        int    thumb_y    = track_y + (int)(((track_h - thumb_h) * frame->scroll) / max_scroll);
        u8g2_DrawBox(u8g2, 125, thumb_y, 2, thumb_h);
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
    draw_truncated_str(u8g2, 0, 60, 128, CONFIG_SV_SERVER);
}

static void draw_wrapped_centered(u8g2_t *u8g2, int y, int line_h, int max_w, int max_lines, const char *text) {
    if (text == NULL || text[0] == '\0' || max_lines <= 0 || max_w <= 0) {
        return;
    }

    const char *p = text;
    for (int line = 0; line < max_lines && *p != '\0'; line++) {
        while (*p == ' ') {
            p++;
        }
        if (*p == '\0') {
            break;
        }

        char buf[64];
        size_t len = 0;
        size_t last_space_len = 0;
        const char *after_last_space = NULL;
        bool overflow = false;

        while (p[len] != '\0' && len < sizeof(buf) - 3) {
            buf[len]     = p[len];
            buf[len + 1] = '\0';

            if ((int)u8g2_GetStrWidth(u8g2, buf) > max_w) {
                overflow = true;
                break;
            }
            if (p[len] == ' ') {
                last_space_len   = len;
                after_last_space = &p[len + 1];
            }
            len++;
        }

        if (overflow) {
            if (line < max_lines - 1 && last_space_len > 0) {
                buf[last_space_len] = '\0';
                p = after_last_space;
            } else {
                buf[len] = '\0';
                p += len;
            }
        } else {
            buf[len] = '\0';
            p += len;
        }

        size_t out_len = strlen(buf);
        while (out_len > 0 && buf[out_len - 1] == ' ') {
            buf[--out_len] = '\0';
        }

        if (line == max_lines - 1) {
            while (*p == ' ') {
                p++;
            }
            if (*p != '\0') {
                while (out_len > 0) {
                    buf[out_len]     = '.';
                    buf[out_len + 1] = '.';
                    buf[out_len + 2] = '\0';
                    if ((int)u8g2_GetStrWidth(u8g2, buf) <= max_w) {
                        break;
                    }
                    out_len--;
                }
            }
        }

        int line_x = (128 - (int)u8g2_GetStrWidth(u8g2, buf)) / 2;
        u8g2_DrawStr(u8g2, line_x, y + line * line_h, buf);
    }
}

static void draw_busy(u8g2_t *u8g2, const ui_state_t *ui) {
    // Inverted header bar with operation title.
    u8g2_DrawBox(u8g2, 0, 0, 128, 13);
    u8g2_SetDrawColor(u8g2, 0);
    u8g2_SetFont(u8g2, u8g2_font_6x10_tf);
    int title_w = (int)u8g2_GetStrWidth(u8g2, ui->busy.title);
    int title_x = (title_w <= 122) ? ((128 - title_w) / 2) : 3;
    draw_truncated_str(u8g2, title_x, 10, 122, ui->busy.title);
    u8g2_SetDrawColor(u8g2, 1);

    // Centered status message.
    u8g2_SetFont(u8g2, u8g2_font_6x10_tf);
    draw_wrapped_centered(u8g2, 32, 11, 120, 2, ui->busy.message);

    // Footer divider and hint.
    u8g2_DrawHLine(u8g2, 16, 52, 96);
    u8g2_SetFont(u8g2, u8g2_font_5x8_tf);
    const char *hint = ui->busy.cancellable ? "ESC: Zrusit" : "Cekejte prosim...";
    int hint_x = (128 - (int)u8g2_GetStrWidth(u8g2, hint)) / 2;
    u8g2_DrawStr(u8g2, hint_x, 62, hint);
}

static void draw_error(u8g2_t *u8g2, const ui_state_t *ui) {
    // Inverted header bar with vector warning triangle and title.
    u8g2_DrawBox(u8g2, 0, 0, 128, 15);
    u8g2_SetDrawColor(u8g2, 0);
    u8g2_DrawTriangle(u8g2, 9, 2, 3, 12, 15, 12);
    u8g2_SetDrawColor(u8g2, 1);
    u8g2_DrawVLine(u8g2, 9, 5, 4);
    u8g2_DrawPixel(u8g2, 9, 10);

    u8g2_SetDrawColor(u8g2, 0);
    u8g2_SetFont(u8g2, u8g2_font_6x10_tf);
    draw_truncated_str(u8g2, 19, 11, 128 - 19 - 3, ui->error.title);
    u8g2_SetDrawColor(u8g2, 1);

    // Auto-wrapped centered message + optional detail line.
    bool has_detail = (ui->error.detail[0] != '\0');
    u8g2_SetFont(u8g2, u8g2_font_6x10_tf);
    draw_wrapped_centered(u8g2, has_detail ? 26 : 30, 11, 120, 2, ui->error.message);

    if (has_detail) {
        u8g2_SetFont(u8g2, u8g2_font_5x8_tf);
        int detail_w = (int)u8g2_GetStrWidth(u8g2, ui->error.detail);
        if (detail_w <= 120) {
            u8g2_DrawStr(u8g2, (128 - detail_w) / 2, 48, ui->error.detail);
        } else {
            draw_truncated_str(u8g2, 4, 48, 120, ui->error.detail);
        }
    }

    // Subtle footer divider and dismiss hint.
    u8g2_DrawHLine(u8g2, 16, 52, 96);
    u8g2_SetFont(u8g2, u8g2_font_5x8_tf);
    const char *hint = "ESC / ENT: OK";
    int hint_x = (128 - (int)u8g2_GetStrWidth(u8g2, hint)) / 2;
    u8g2_DrawStr(u8g2, hint_x, 62, hint);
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
        case SCREEN_BUSY:     draw_busy(u8g2, ui);      break;
        case SCREEN_REQUEST:  draw_request(u8g2, ui);   break;
        case SCREEN_MENU:     draw_menu(u8g2, ui);      break;
        case SCREEN_SYS_INFO: draw_sys_info(u8g2, ui);  break;
        case SCREEN_USB_MODE: draw_usb_mode(u8g2);      break;
        case SCREEN_ERROR:    draw_error(u8g2, ui);     break;
    }

    if (ui->toast.active && ui->screen != SCREEN_ERROR && ui->screen != SCREEN_BUSY) {
        draw_toast_overlay(u8g2, ui->toast.text);
    }

    u8g2_SendBuffer(u8g2);
}
