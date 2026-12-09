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
 * @brief Render the boot / connecting screen and flush to SH1106.
 */
esp_err_t ui_render_boot(const char *status_line);

/**
 * @brief Render the Now Playing screen and flush to SH1106.
 *
 * Layout (128x64):
 *   y=0..13 : Room name + Wi-Fi signal icon, divider at y=14
 *   y=17..32: Play/Pause/Stop icon + scrolling track title (14px)
 *   y=35..48: Artist name (12px, scrolling if long)
 *   y=52..63: Speaker/mute icon + volume progress bar + numeric % or MUTE
 */
esp_err_t ui_render_now_playing(const ui_now_playing_t *state, int scroll_px);

/**
 * @brief Render a scrollable list menu (4 visible rows with inverted cursor highlight).
 */
esp_err_t ui_render_menu(const char *title, const char *const *items, int count, int selected_idx);

/**
 * @brief Render a simple multi-line info screen (up to 4 lines below title bar).
 */
esp_err_t ui_render_info(const char *title, const char *const *lines, int count);

#ifdef __cplusplus
}
#endif
