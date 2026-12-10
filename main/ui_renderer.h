#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UI_PLAY_STOPPED = 0,
    UI_PLAY_PLAYING,
    UI_PLAY_PAUSED,
    UI_PLAY_TRANSITIONING,
} ui_play_state_t;

typedef struct {
    const char *room_name;
    const char *title;
    const char *artist;
    ui_play_state_t play_state;
    int volume;             /* 0..100 */
    bool muted;
    bool group_volume;      /* true when controlling group volume */
    bool wifi_connected;
    int wifi_rssi;          /* dBm, e.g. -90..0 */
} ui_now_playing_t;

/**
 * @brief Render the boot / connecting screen (Landscape 128x64 or Portrait 64x128)
 *        and flush to SH1106.
 */
esp_err_t ui_render_boot(const char *status_line);

/**
 * @brief Render the Now Playing screen (Landscape 128x64 or Portrait 64x128)
 *        and flush to SH1106.
 */
esp_err_t ui_render_now_playing(const ui_now_playing_t *state, int scroll_px);

/**
 * @brief Render minimal dim-mode Now Playing screen (track title and artist only,
 *        hiding all static icons/dividers/bars to minimize OLED burn-in) and flush.
 */
esp_err_t ui_render_now_playing_dim(const ui_now_playing_t *state, int scroll_px);

/**
 * @brief Render a scrollable list menu with horizontal marquee scrolling on the
 *        selected item (4 rows in Landscape 128x64, up to 7 rows in Portrait 64x128).
 */
esp_err_t ui_render_menu_scroll(const char *title, const char *const *items,
                                int count, int selected_idx, int scroll_px);

/**
 * @brief Render a scrollable list menu (wrapper for ui_render_menu_scroll with scroll_px=0).
 */
esp_err_t ui_render_menu(const char *title, const char *const *items, int count, int selected_idx);

/**
 * @brief Render a multi-line info screen (auto-wraps lines in Portrait 64x128).
 */
esp_err_t ui_render_info(const char *title, const char *const *lines, int count);

#ifdef __cplusplus
}
#endif
