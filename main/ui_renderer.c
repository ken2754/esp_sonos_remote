#include "ui_renderer.h"

#include <stdio.h>
#include <string.h>
#include "jp_font.h"
#include "oled_gfx.h"
#include "sh1106.h"

static const jp_font_t *font_12(void)
{
    return jp_font_get("jp_12_reg");
}

static const jp_font_t *font_14(void)
{
    const jp_font_t *f = jp_font_get("jp_14_reg");
    return f ? f : jp_font_get("jp_12_reg");
}

static bool is_portrait(void)
{
    return oled_gfx_width() < oled_gfx_height();
}

static void draw_play_state_icon(int x, int y, ui_play_state_t st, bool on)
{
    switch (st) {
    case UI_PLAY_PLAYING:
    case UI_PLAY_TRANSITIONING:
        oled_gfx_draw_icon_play(x, y, on);
        break;
    case UI_PLAY_PAUSED:
        oled_gfx_draw_icon_pause(x, y, on);
        break;
    case UI_PLAY_STOPPED:
    default:
        oled_gfx_draw_icon_stop(x, y, on);
        break;
    }
}

/* Measure single UTF-8 codepoint advance width */
static int utf8_char_step(const jp_font_t *font, const char *p, size_t *out_bytes)
{
    const uint8_t *s = (const uint8_t *)p;
    uint32_t cp = '?';
    size_t n = 1;

    if (s[0] < 0x80) {
        cp = s[0];
        n = 1;
    } else if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        cp = ((uint32_t)(s[0] & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
        n = 2;
    } else if ((s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        cp = ((uint32_t)(s[0] & 0x0F) << 12) |
             ((uint32_t)(s[1] & 0x3F) << 6) |
             (uint32_t)(s[2] & 0x3F);
        n = 3;
    } else if ((s[0] & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 &&
               (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        cp = ((uint32_t)(s[0] & 0x07) << 18) |
             ((uint32_t)(s[1] & 0x3F) << 12) |
             ((uint32_t)(s[2] & 0x3F) << 6) |
             (uint32_t)(s[3] & 0x3F);
        n = 4;
    }

    if (out_bytes) {
        *out_bytes = n;
    }
    if (font) {
        jp_glyph_t g;
        if (jp_font_find_glyph(font, cp, &g, NULL)) {
            return g.x_advance;
        }
    }
    return 6;
}

/*
 * Draw UTF-8 text wrapped across multiple lines within [x, x + max_w).
 * Returns the number of visual lines consumed.
 */
static int draw_text_wrapped(int x, int y, int max_w, int row_h, int max_rows,
                             const jp_font_t *font, const char *utf8, bool centered)
{
    if (!utf8 || !*utf8 || max_rows <= 0 || max_w <= 0) {
        return 0;
    }

    int rows_used = 0;
    const char *p = utf8;

    while (*p && rows_used < max_rows) {
        /* Skip leading spaces on wrapped continuation lines */
        while (rows_used > 0 && *p == ' ') {
            p++;
        }
        if (!*p) {
            break;
        }

        const char *line_start = p;
        const char *last_break = NULL;
        int acc_w = 0;
        const char *scan = p;

        while (*scan) {
            size_t step_b = 0;
            int cw = utf8_char_step(font, scan, &step_b);
            if (acc_w + cw > max_w && scan > line_start) {
                break;
            }
            acc_w += cw;
            scan += step_b;
            if (scan[-1] == ' ' || scan[-1] == '/' || scan[-1] == '-' || scan[-1] == ':') {
                last_break = scan;
            }
        }

        const char *line_end = scan;
        if (*scan && last_break && last_break > line_start) {
            /* Prefer breaking at a delimiter if it doesn't waste more than half the line */
            line_end = last_break;
        }

        size_t len = (size_t)(line_end - line_start);
        char chunk[96];
        if (len >= sizeof(chunk)) {
            len = sizeof(chunk) - 1;
        }
        memcpy(chunk, line_start, len);
        chunk[len] = '\0';

        /* Trim trailing space */
        while (len > 0 && chunk[len - 1] == ' ') {
            chunk[--len] = '\0';
        }

        int dx = x;
        if (centered) {
            int cw = oled_gfx_measure_text(font, chunk);
            if (cw < max_w) {
                dx = x + (max_w - cw) / 2;
            }
        }
        oled_gfx_draw_text_clipped(dx, y + rows_used * row_h, x, max_w, font, chunk, true);

        rows_used++;
        p = line_end;
    }

    return rows_used;
}

esp_err_t ui_render_boot(const char *status_line)
{
    const jp_font_t *f14 = font_14();
    const jp_font_t *f12 = font_12();
    int w = oled_gfx_width();

    oled_gfx_clear();

    const char *msg = (status_line && *status_line) ? status_line : "Starting...";

    if (is_portrait()) {
        const char *l1 = "Sonos";
        const char *l2 = "Remote";
        int w1 = oled_gfx_measure_text(f14, l1);
        int w2 = oled_gfx_measure_text(f14, l2);
        oled_gfx_draw_text_clipped((w1 < w) ? (w - w1) / 2 : 0, 14, 0, w, f14, l1, true);
        oled_gfx_draw_text_clipped((w2 < w) ? (w - w2) / 2 : 0, 30, 0, w, f14, l2, true);
        oled_gfx_hline(6, 50, w - 12, true);
        draw_text_wrapped(2, 60, w - 4, 14, 4, f12, msg, true);
    } else {
        const char *header = "Sonos Remote";
        int hw = oled_gfx_measure_text(f14, header);
        int hx = (hw < w) ? ((w - hw) / 2) : 0;
        oled_gfx_draw_text_clipped(hx, 10, 0, w, f14, header, true);

        oled_gfx_hline(12, 29, w - 24, true);

        int mw = oled_gfx_measure_text(f12, msg);
        int mx = (mw < w) ? ((w - mw) / 2) : 0;
        oled_gfx_draw_text_clipped(mx, 38, 0, w, f12, msg, true);
    }

    return sh1106_flush(oled_gfx_get_fb());
}

esp_err_t ui_render_now_playing(const ui_now_playing_t *state, int scroll_px)
{
    if (!state) {
        return ESP_ERR_INVALID_ARG;
    }

    const jp_font_t *f12 = font_12();
    const jp_font_t *f14 = font_14();
    int w = oled_gfx_width();

    int vol = state->volume;
    if (vol < 0) {
        vol = 0;
    } else if (vol > 100) {
        vol = 100;
    }

    const char *room = (state->room_name && *state->room_name) ? state->room_name : "No Room";
    const char *title = (state->title && *state->title) ? state->title : "---";
    const char *artist = (state->artist && *state->artist) ? state->artist : "";

    oled_gfx_clear();

    if (is_portrait()) {
        /* Portrait 64x128 */
        /* Top bar (y=0..12): Play/Pause/Stop icon + Wi-Fi icon + divider */
        draw_play_state_icon(2, 2, state->play_state, true);
        oled_gfx_draw_icon_wifi(w - 13, 2, state->wifi_rssi, state->wifi_connected, true);
        oled_gfx_hline(0, 13, w, true);

        /* Room name (y=17..29) */
        oled_gfx_draw_text_marquee(2, 17, w - 4, f12, room, scroll_px, true);

        /* Track title (y=36..49) */
        oled_gfx_draw_text_marquee(2, 36, w - 4, f14, title, scroll_px, true);

        /* Artist (y=56..68) */
        if (*artist) {
            oled_gfx_draw_text_marquee(2, 56, w - 4, f12, artist, scroll_px, true);
        }

        /* Bottom volume section (y=82..127) */
        oled_gfx_hline(0, 82, w, true);

        /* Speaker icon + GRP/SOLO label */
        oled_gfx_draw_icon_speaker(2, 87, state->muted, true);
        const char *mode_lbl = state->group_volume ? "GRP" : "SOLO";
        int mode_w = oled_gfx_measure_text(NULL, mode_lbl);
        oled_gfx_draw_text_clipped(w - 2 - mode_w, 88, 0, w, NULL, mode_lbl, true);

        /* VOL / MUTE + numeric % */
        if (state->muted) {
            int mw = oled_gfx_measure_text(NULL, "MUTE");
            oled_gfx_draw_text_clipped((w - mw) / 2, 101, 0, w, NULL, "MUTE", true);
        } else {
            char pct_str[8];
            snprintf(pct_str, sizeof(pct_str), "%d%%", vol);
            int pw = oled_gfx_measure_text(NULL, pct_str);
            oled_gfx_draw_text_clipped(2, 101, 0, w, NULL, "VOL", true);
            oled_gfx_draw_text_clipped(w - 2 - pw, 101, 0, w, NULL, pct_str, true);
        }

        /* Volume progress bar (w=58, h=8) */
        oled_gfx_progress_bar(3, 114, 58, 8, state->muted ? 0 : vol);

        return sh1106_flush(oled_gfx_get_fb());
    }

    /* Landscape 128x64 */
    /* Top bar (y=0..13): Room name + Wi-Fi icon */
    oled_gfx_draw_text_clipped(0, 0, 0, 113, f12, room, true);
    oled_gfx_draw_icon_wifi(116, 2, state->wifi_rssi, state->wifi_connected, true);
    oled_gfx_hline(0, 14, w, true);

    /* Track title row (y=16..29): Play/Pause/Stop icon + scrolling 14px title */
    draw_play_state_icon(0, 19, state->play_state, true);
    oled_gfx_draw_text_marquee(11, 16, w - 11, f14, title, scroll_px, true);

    /* Artist row (y=34..46): 12x13px artist */
    if (*artist) {
        oled_gfx_draw_text_marquee(0, 34, w, f12, artist, scroll_px, true);
    }

    /* Bottom volume bar (y=52..63) */
    oled_gfx_draw_icon_speaker(0, 53, state->muted, true);

    int bar_x = 13;
    int bar_w = 79;
    if (state->group_volume) {
        oled_gfx_draw_text_clipped(12, 54, 12, 6, NULL, "G", true);
        bar_x = 19;
        bar_w = 73;
    }

    oled_gfx_progress_bar(bar_x, 54, bar_w, 8, state->muted ? 0 : vol);

    char vol_str[8];
    if (state->muted) {
        snprintf(vol_str, sizeof(vol_str), "MUTE");
    } else {
        snprintf(vol_str, sizeof(vol_str), "%3d%%", vol);
    }
    int vw = oled_gfx_measure_text(NULL, vol_str);
    int vx = w - vw;
    if (vx < bar_x + bar_w + 2) {
        vx = bar_x + bar_w + 2;
    }
    oled_gfx_draw_text_clipped(vx, 54, vx, w - vx, NULL, vol_str, true);

    return sh1106_flush(oled_gfx_get_fb());
}

esp_err_t ui_render_now_playing_dim(const ui_now_playing_t *state, int scroll_px)
{
    if (!state) {
        return ESP_ERR_INVALID_ARG;
    }

    const jp_font_t *f12 = font_12();
    const jp_font_t *f14 = font_14();
    const bool portrait = is_portrait();
    const int w = oled_gfx_width();
    const int pad_x = 2;
    const int max_w = w - pad_x * 2;

    const char *title = (state->title && *state->title) ? state->title : "";
    const char *artist = (state->artist && *state->artist) ? state->artist : "";

    oled_gfx_clear();

    if (!*title && !*artist) {
        const char *fallback = "Playing...";
        int fw = oled_gfx_measure_text(f12, fallback);
        int fx = (fw < max_w) ? ((w - fw) / 2) : pad_x;
        int fy = portrait ? 56 : 26;
        oled_gfx_draw_text_clipped(fx, fy, pad_x, max_w, f12, fallback, true);
    } else {
        int title_y = portrait ? 44 : 16;
        int artist_y = portrait ? 66 : 36;
        if (*title) {
            oled_gfx_draw_text_marquee(pad_x, title_y, max_w, f14, title, scroll_px, true);
        }
        if (*artist) {
            oled_gfx_draw_text_marquee(pad_x, artist_y, max_w, f12, artist, scroll_px, true);
        }
    }

    return sh1106_flush(oled_gfx_get_fb());
}

esp_err_t ui_render_menu_scroll(const char *title, const char *const *items,
                                int count, int selected_idx, int scroll_px)
{
    const jp_font_t *f12 = font_12();
    const bool portrait = is_portrait();
    const int w = oled_gfx_width();
    const int visible_rows = portrait ? 7 : 4;
    const int row_h = portrait ? 14 : 12;
    const int list_y0 = 16;

    oled_gfx_clear();

    /* Top bar */
    const char *hdr = (title && *title) ? title : "Menu";
    char idx_buf[32];
    int idx_w = 0;
    if (count > 0) {
        if (selected_idx < 0) {
            selected_idx = 0;
        } else if (selected_idx >= count) {
            selected_idx = count - 1;
        }
        snprintf(idx_buf, sizeof(idx_buf), "%d/%d", selected_idx + 1, count);
        idx_w = oled_gfx_measure_text(NULL, idx_buf);
        if (!portrait || idx_w <= 26) {
            oled_gfx_draw_text_clipped(w - idx_w, 3, w - idx_w, idx_w, NULL, idx_buf, true);
        } else {
            idx_w = 0;
        }
    }

    int hdr_max_w = (idx_w > 0) ? (w - idx_w - 3) : w;
    oled_gfx_draw_text_clipped(0, 0, 0, hdr_max_w, f12, hdr, true);
    oled_gfx_hline(0, 14, w, true);

    if (!items || count <= 0) {
        oled_gfx_draw_text_clipped(4, list_y0 + 12, 0, w, f12, "(empty)", true);
        return sh1106_flush(oled_gfx_get_fb());
    }

    int top_idx = 0;
    if (selected_idx >= visible_rows) {
        top_idx = selected_idx - visible_rows + 1;
    }
    if (top_idx + visible_rows > count) {
        top_idx = count - visible_rows;
        if (top_idx < 0) {
            top_idx = 0;
        }
    }

    int text_y_off = f12 ? (portrait ? 1 : 0) : (portrait ? 3 : 2);
    int pad_x = portrait ? 2 : 3;
    int text_w = w - pad_x * 2;

    for (int row = 0; row < visible_rows && (top_idx + row) < count; row++) {
        int idx = top_idx + row;
        int ry = list_y0 + row * row_h;
        bool is_sel = (idx == selected_idx);

        if (is_sel) {
            oled_gfx_fill_rect(0, ry, w, row_h, true);
        }

        const char *label = (items[idx] && *items[idx]) ? items[idx] : "";
        if (is_sel && scroll_px > 0) {
            oled_gfx_draw_text_marquee(pad_x, ry + text_y_off, text_w, f12, label, scroll_px, false);
        } else {
            oled_gfx_draw_text_clipped(pad_x, ry + text_y_off, pad_x, text_w, f12, label, !is_sel);
        }
    }

    return sh1106_flush(oled_gfx_get_fb());
}

esp_err_t ui_render_menu(const char *title, const char *const *items, int count, int selected_idx)
{
    return ui_render_menu_scroll(title, items, count, selected_idx, 0);
}

esp_err_t ui_render_info(const char *title, const char *const *lines, int count)
{
    const jp_font_t *f12 = font_12();
    const bool portrait = is_portrait();
    const int w = oled_gfx_width();
    const int list_y0 = 16;

    oled_gfx_clear();

    const char *hdr = (title && *title) ? title : "Info";
    oled_gfx_draw_text_clipped(0, 0, 0, w, f12, hdr, true);
    oled_gfx_hline(0, 14, w, true);

    if (lines && count > 0) {
        if (portrait) {
            /* Portrait 64x128: up to 8 wrapped lines at 14px row height */
            const int row_h = 14;
            const int max_rows = (oled_gfx_height() - list_y0) / row_h;
            int cur_row = 0;
            for (int i = 0; i < count && cur_row < max_rows; i++) {
                const char *line = (lines[i] && *lines[i]) ? lines[i] : "";
                if (!*line) {
                    cur_row++;
                    continue;
                }
                cur_row += draw_text_wrapped(2, list_y0 + cur_row * row_h, w - 4,
                                             row_h, max_rows - cur_row, f12, line, false);
            }
        } else {
            /* Landscape 128x64: up to 4 lines */
            const int max_lines = 4;
            const int row_h = 12;
            int text_y_off = f12 ? 0 : 2;
            for (int i = 0; i < count && i < max_lines; i++) {
                const char *line = (lines[i] && *lines[i]) ? lines[i] : "";
                oled_gfx_draw_text_clipped(0, list_y0 + i * row_h + text_y_off,
                                           0, w, f12, line, true);
            }
        }
    }

    return sh1106_flush(oled_gfx_get_fb());
}
