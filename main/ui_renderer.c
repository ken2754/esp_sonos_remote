#include "ui_renderer.h"

#include <stdio.h>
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

esp_err_t ui_render_boot(const char *status_line)
{
    const jp_font_t *f14 = font_14();
    const jp_font_t *f12 = font_12();

    oled_gfx_clear();

    const char *header = "Sonos Remote";
    int hw = oled_gfx_measure_text(f14, header);
    int hx = (hw < OLED_GFX_WIDTH) ? ((OLED_GFX_WIDTH - hw) / 2) : 0;
    oled_gfx_draw_text_clipped(hx, 10, 0, OLED_GFX_WIDTH, f14, header, true);

    oled_gfx_hline(12, 29, OLED_GFX_WIDTH - 24, true);

    const char *msg = (status_line && *status_line) ? status_line : "Starting...";
    int mw = oled_gfx_measure_text(f12, msg);
    int mx = (mw < OLED_GFX_WIDTH) ? ((OLED_GFX_WIDTH - mw) / 2) : 0;
    oled_gfx_draw_text_clipped(mx, 38, 0, OLED_GFX_WIDTH, f12, msg, true);

    return sh1106_flush(oled_gfx_get_fb());
}

esp_err_t ui_render_now_playing(const ui_now_playing_t *state, int scroll_px)
{
    if (!state) {
        return ESP_ERR_INVALID_ARG;
    }

    const jp_font_t *f12 = font_12();
    const jp_font_t *f14 = font_14();

    oled_gfx_clear();

    /* Top bar (y=0..13): Room name + Wi-Fi icon */
    const char *room = (state->room_name && *state->room_name) ? state->room_name : "No Room";
    oled_gfx_draw_text_clipped(0, 0, 0, 113, f12, room, true);
    oled_gfx_draw_icon_wifi(116, 2, state->wifi_rssi, state->wifi_connected, true);
    oled_gfx_hline(0, 14, OLED_GFX_WIDTH, true);

    /* Track title row (y=16..29): Play/Pause/Stop icon + scrolling 14px title */
    switch (state->play_state) {
    case UI_PLAY_PLAYING:
        oled_gfx_draw_icon_play(0, 19, true);
        break;
    case UI_PLAY_PAUSED:
        oled_gfx_draw_icon_pause(0, 19, true);
        break;
    case UI_PLAY_TRANSITIONING:
        oled_gfx_draw_icon_play(0, 19, true);
        break;
    case UI_PLAY_STOPPED:
    default:
        oled_gfx_draw_icon_stop(0, 19, true);
        break;
    }

    const char *title = (state->title && *state->title) ? state->title : "---";
    oled_gfx_draw_text_marquee(11, 16, OLED_GFX_WIDTH - 11, f14, title, scroll_px, true);

    /* Artist row (y=34..46): 12x13px artist */
    const char *artist = (state->artist && *state->artist) ? state->artist : "";
    if (*artist) {
        oled_gfx_draw_text_marquee(0, 34, OLED_GFX_WIDTH, f12, artist, scroll_px, true);
    }

    /* Bottom volume bar (y=52..63) */
    oled_gfx_draw_icon_speaker(0, 53, state->muted, true);

    int vol = state->volume;
    if (vol < 0) {
        vol = 0;
    } else if (vol > 100) {
        vol = 100;
    }

    int bar_x = 13;
    int bar_w = 79;
    if (state->group_volume) {
        /* Compact 'G' badge using 5x7 font before volume bar */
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
    /* 4 chars in 5x7 font = 24px wide -> fits cleanly in x=96..127 */
    int vw = oled_gfx_measure_text(NULL, vol_str);
    int vx = OLED_GFX_WIDTH - vw;
    if (vx < bar_x + bar_w + 2) {
        vx = bar_x + bar_w + 2;
    }
    oled_gfx_draw_text_clipped(vx, 54, vx, OLED_GFX_WIDTH - vx, NULL, vol_str, true);

    return sh1106_flush(oled_gfx_get_fb());
}

esp_err_t ui_render_menu(const char *title, const char *const *items, int count, int selected_idx)
{
    const jp_font_t *f12 = font_12();
    const int visible_rows = 4;
    const int row_h = 12;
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
        oled_gfx_draw_text_clipped(OLED_GFX_WIDTH - idx_w, 3,
                                   OLED_GFX_WIDTH - idx_w, idx_w, NULL, idx_buf, true);
    }

    int hdr_max_w = (idx_w > 0) ? (OLED_GFX_WIDTH - idx_w - 4) : OLED_GFX_WIDTH;
    oled_gfx_draw_text_clipped(0, 0, 0, hdr_max_w, f12, hdr, true);
    oled_gfx_hline(0, 14, OLED_GFX_WIDTH, true);

    if (!items || count <= 0) {
        oled_gfx_draw_text_clipped(4, list_y0 + 12, 0, OLED_GFX_WIDTH, f12, "(empty)", true);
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

    int text_y_off = f12 ? 0 : 2;

    for (int row = 0; row < visible_rows && (top_idx + row) < count; row++) {
        int idx = top_idx + row;
        int ry = list_y0 + row * row_h;
        bool is_sel = (idx == selected_idx);

        if (is_sel) {
            oled_gfx_fill_rect(0, ry, OLED_GFX_WIDTH, row_h, true);
        }

        const char *label = (items[idx] && *items[idx]) ? items[idx] : "";
        oled_gfx_draw_text_clipped(3, ry + text_y_off, 2, OLED_GFX_WIDTH - 4, f12, label, !is_sel);
    }

    return sh1106_flush(oled_gfx_get_fb());
}

esp_err_t ui_render_info(const char *title, const char *const *lines, int count)
{
    const jp_font_t *f12 = font_12();
    const int max_lines = 4;
    const int row_h = 12;
    const int list_y0 = 16;

    oled_gfx_clear();

    const char *hdr = (title && *title) ? title : "Info";
    oled_gfx_draw_text_clipped(0, 0, 0, OLED_GFX_WIDTH, f12, hdr, true);
    oled_gfx_hline(0, 14, OLED_GFX_WIDTH, true);

    int text_y_off = f12 ? 0 : 2;
    if (lines && count > 0) {
        for (int i = 0; i < count && i < max_lines; i++) {
            const char *line = (lines[i] && *lines[i]) ? lines[i] : "";
            oled_gfx_draw_text_clipped(0, list_y0 + i * row_h + text_y_off,
                                       0, OLED_GFX_WIDTH, f12, line, true);
        }
    }

    return sh1106_flush(oled_gfx_get_fb());
}
