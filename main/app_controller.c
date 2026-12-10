#include "app_controller.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "app_config.h"
#include "input_mgr.h"
#include "oled_gfx.h"
#include "sh1106.h"
#include "sonos_soap.h"
#include "sonos_types.h"
#include "ui_renderer.h"
#include "wifi_mgr.h"
#include "wifi_portal.h"

static const char *TAG = "app_ctrl";

#define MAX_SONOS_ROOMS         16
#define MAX_SONOS_FAVORITES     32
#define CMD_QUEUE_LEN           12
#define UI_LOOP_TICK_MS         20
#define MARQUEE_TICK_MS         100
#define MARQUEE_STEP_PX         2
#define VOL_DEBOUNCE_MS         120
#define VOL_POLL_HOLDOFF_MS     1200
#define SONOS_POLL_INTERVAL_MS  2500
#define SONOS_REDISCOVER_MS     10000
#define INFO_REFRESH_MS         1000
#define WIFI_AUTO_PORTAL_MS     20000

typedef enum {
    SONOS_CMD_DISCOVER = 0,
    SONOS_CMD_POLL_NOW,
    SONOS_CMD_SET_VOLUME,
    SONOS_CMD_SET_MUTE,
    SONOS_CMD_PLAY,
    SONOS_CMD_PAUSE,
    SONOS_CMD_NEXT,
    SONOS_CMD_PREVIOUS,
    SONOS_CMD_LOAD_FAVORITES,
    SONOS_CMD_PLAY_FAVORITE,
} sonos_cmd_type_t;

typedef struct {
    sonos_cmd_type_t type;
    sonos_room_t room;
    bool group_vol;
    int value;               /* volume 0..100 or mute 0/1 */
    sonos_favorite_t *fav;   /* heap-allocated copy for SONOS_CMD_PLAY_FAVORITE */
} sonos_cmd_t;

typedef struct {
    sonos_room_t rooms[MAX_SONOS_ROOMS];
    int room_count;
    int selected_room_idx;
    sonos_now_playing_t now_playing;
    bool group_vol_mode;
    bool discovering;
    bool has_poll_data;
    int64_t vol_optimistic_ms;
    bool scroll_reset;
    bool ui_dirty;

    /* Heap-allocated Sonos Favorites (FV:2) */
    sonos_favorite_t *favorites;
    int favorite_count;
    bool favs_loading;
    bool favs_error;
} shared_state_t;

static SemaphoreHandle_t s_mutex = NULL;
static QueueHandle_t s_cmd_queue = NULL;
static shared_state_t s_state;

/* UI-task-only state */
static app_screen_t s_screen = SCREEN_HOME;
static app_screen_t s_rooms_return_screen = SCREEN_HOME;
static app_screen_t s_favs_return_screen = SCREEN_HOME;
static int s_menu_cursor = 0;
static int s_rooms_cursor = 0;
static int s_favs_cursor = 0;
static int s_scroll_px = 0;
static int s_rotation = 0;
static bool s_display_on = true;
static int s_vol_step = 2;
static int s_sleep_sec = 45;
static bool s_vol_dirty = false;
static int s_pending_vol = 0;
static int64_t s_vol_last_change_ms = 0;
static int64_t s_last_activity_ms = 0;

static inline int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static int clamp_int(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int compare_favorites_asc(const void *a, const void *b)
{
    const sonos_favorite_t *fa = (const sonos_favorite_t *)a;
    const sonos_favorite_t *fb = (const sonos_favorite_t *)b;
    const unsigned char *pa = (const unsigned char *)fa->title;
    const unsigned char *pb = (const unsigned char *)fb->title;

    while (*pa && *pb) {
        int ca = (*pa < 0x80) ? tolower(*pa) : (int)*pa;
        int cb = (*pb < 0x80) ? tolower(*pb) : (int)*pb;
        if (ca != cb) {
            return ca - cb;
        }
        pa++;
        pb++;
    }
    if (*pa != *pb) {
        return (int)*pa - (int)*pb;
    }
    return strcmp(fa->title, fb->title);
}

static ui_play_state_t map_play_state(sonos_transport_state_t st)
{
    switch (st) {
    case SONOS_STATE_PLAYING:       return UI_PLAY_PLAYING;
    case SONOS_STATE_PAUSED:        return UI_PLAY_PAUSED;
    case SONOS_STATE_TRANSITIONING: return UI_PLAY_TRANSITIONING;
    case SONOS_STATE_STOPPED:
    default:                        return UI_PLAY_STOPPED;
    }
}

static void enqueue_cmd(const sonos_cmd_t *cmd)
{
    if (s_cmd_queue == NULL || cmd == NULL) {
        if (cmd != NULL && cmd->fav != NULL) {
            free(cmd->fav);
        }
        return;
    }
    if (xQueueSend(s_cmd_queue, cmd, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Sonos cmd queue full, dropping cmd %d", (int)cmd->type);
        if (cmd->fav != NULL) {
            free(cmd->fav);
        }
    }
}

static void enqueue_simple_cmd(sonos_cmd_type_t type)
{
    sonos_cmd_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = type;

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_state.selected_room_idx >= 0 && s_state.selected_room_idx < s_state.room_count) {
        cmd.room = s_state.rooms[s_state.selected_room_idx];
    }
    cmd.group_vol = s_state.group_vol_mode;
    xSemaphoreGive(s_mutex);

    enqueue_cmd(&cmd);
}

static void enter_portal_screen(void)
{
    s_screen = SCREEN_PORTAL;
    if (!s_display_on) {
        (void)sh1106_set_power(true);
        s_display_on = true;
    }
    if (!wifi_portal_is_active()) {
        esp_err_t err = wifi_portal_start();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "wifi_portal_start failed: %s", esp_err_to_name(err));
        }
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.ui_dirty = true;
    xSemaphoreGive(s_mutex);
}

/* -------------------------------------------------------------------------
 * Sonos Worker & Background Polling Task
 * ------------------------------------------------------------------------- */

static void worker_do_discover(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.discovering = true;
    s_state.ui_dirty = true;
    xSemaphoreGive(s_mutex);

    static sonos_room_t found[MAX_SONOS_ROOMS];
    int count = 0;
    esp_err_t err = sonos_discover_rooms(found, MAX_SONOS_ROOMS, &count);

    char last_room[APP_CONFIG_ROOM_MAX_LEN] = {0};
    bool has_last = (app_config_get_last_room(last_room, sizeof(last_room)) == ESP_OK && last_room[0] != '\0');

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.discovering = false;
    if (err == ESP_OK && count > 0) {
        if (count > MAX_SONOS_ROOMS) {
            count = MAX_SONOS_ROOMS;
        }
        memcpy(s_state.rooms, found, (size_t)count * sizeof(sonos_room_t));
        s_state.room_count = count;

        int chosen = 0;
        if (has_last) {
            for (int i = 0; i < count; i++) {
                if (strcmp(s_state.rooms[i].room_name, last_room) == 0) {
                    chosen = i;
                    break;
                }
            }
        }
        s_state.selected_room_idx = chosen;
        s_state.scroll_reset = true;
        ESP_LOGI(TAG, "Discovered %d Sonos room(s), selected [%d] %s (%s)",
                 count, chosen, s_state.rooms[chosen].room_name, s_state.rooms[chosen].ip);
    } else {
        ESP_LOGW(TAG, "Sonos discovery found no rooms (%s)", esp_err_to_name(err));
    }
    s_state.ui_dirty = true;
    xSemaphoreGive(s_mutex);
}

static void worker_do_load_favorites(const sonos_room_t *room)
{
    const char *target_ip = (room->coordinator_ip[0] != '\0') ? room->coordinator_ip : room->ip;
    if (target_ip[0] == '\0') {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_state.favs_loading = false;
        s_state.favs_error = true;
        s_state.ui_dirty = true;
        xSemaphoreGive(s_mutex);
        return;
    }

    sonos_favorite_t *buf = calloc(MAX_SONOS_FAVORITES, sizeof(sonos_favorite_t));
    if (buf == NULL) {
        ESP_LOGE(TAG, "Failed to allocate favorites buffer");
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_state.favs_loading = false;
        s_state.favs_error = true;
        s_state.ui_dirty = true;
        xSemaphoreGive(s_mutex);
        return;
    }

    int count = 0;
    esp_err_t err = sonos_get_favorites(target_ip, buf, MAX_SONOS_FAVORITES, &count);

    if (err == ESP_OK && count > 1) {
        if (count > MAX_SONOS_FAVORITES) {
            count = MAX_SONOS_FAVORITES;
        }
        qsort(buf, (size_t)count, sizeof(sonos_favorite_t), compare_favorites_asc);
    }

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.favs_loading = false;
    if (err == ESP_OK) {
        free(s_state.favorites);
        if (count > 0) {
            if (count > MAX_SONOS_FAVORITES) {
                count = MAX_SONOS_FAVORITES;
            }
            s_state.favorites = buf;
            s_state.favorite_count = count;
            buf = NULL; /* ownership transferred */
        } else {
            s_state.favorites = NULL;
            s_state.favorite_count = 0;
        }
        s_state.favs_error = false;
        ESP_LOGI(TAG, "Loaded %d Sonos favorite(s)", s_state.favorite_count);
    } else {
        s_state.favs_error = true;
        ESP_LOGW(TAG, "sonos_get_favorites failed: %s", esp_err_to_name(err));
    }
    s_state.ui_dirty = true;
    xSemaphoreGive(s_mutex);

    free(buf);
}

static void worker_do_poll(void)
{
    sonos_room_t room;
    bool group_vol = false;
    bool have_room = false;

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_state.selected_room_idx >= 0 && s_state.selected_room_idx < s_state.room_count) {
        room = s_state.rooms[s_state.selected_room_idx];
        group_vol = s_state.group_vol_mode;
        have_room = true;
    }
    xSemaphoreGive(s_mutex);

    if (!have_room || !wifi_mgr_is_connected()) {
        return;
    }

    sonos_now_playing_t np;
    memset(&np, 0, sizeof(np));
    esp_err_t err = sonos_get_now_playing(&room, group_vol, &np);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Poll failed for %s: %s", room.room_name, esp_err_to_name(err));
        return;
    }

    int64_t t_ms = now_ms();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool text_changed = (strcmp(s_state.now_playing.title, np.title) != 0) ||
                        (strcmp(s_state.now_playing.artist, np.artist) != 0);

    int saved_vol = s_state.now_playing.volume;
    bool hold_vol = (t_ms - s_state.vol_optimistic_ms) < VOL_POLL_HOLDOFF_MS;

    s_state.now_playing = np;
    if (hold_vol) {
        s_state.now_playing.volume = saved_vol;
    }
    if (text_changed) {
        s_state.scroll_reset = true;
    }
    s_state.has_poll_data = true;
    s_state.ui_dirty = true;
    xSemaphoreGive(s_mutex);
}

static void sonos_worker_task(void *arg)
{
    (void)arg;
    int64_t last_poll_ms = 0;
    int64_t last_discover_ms = 0;
    bool initial_discover_done = false;

    while (1) {
        bool wifi_up = wifi_mgr_is_connected();

        /* Auto-discover once Wi-Fi connects (or retry periodically if 0 rooms) */
        if (wifi_up && !wifi_portal_is_active()) {
            int count = 0;
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            count = s_state.room_count;
            xSemaphoreGive(s_mutex);

            int64_t t_ms = now_ms();
            if (!initial_discover_done || (count == 0 && (t_ms - last_discover_ms) >= SONOS_REDISCOVER_MS)) {
                initial_discover_done = true;
                last_discover_ms = t_ms;
                worker_do_discover();
                worker_do_poll();
                last_poll_ms = now_ms();
            }
        }

        sonos_cmd_t cmd;
        bool need_poll = false;
        if (xQueueReceive(s_cmd_queue, &cmd, pdMS_TO_TICKS(200)) == pdTRUE) {
            if (!wifi_mgr_is_connected()) {
                ESP_LOGW(TAG, "Ignoring Sonos cmd %d while Wi-Fi offline", (int)cmd.type);
                if (cmd.type == SONOS_CMD_LOAD_FAVORITES) {
                    xSemaphoreTake(s_mutex, portMAX_DELAY);
                    s_state.favs_loading = false;
                    s_state.favs_error = true;
                    s_state.ui_dirty = true;
                    xSemaphoreGive(s_mutex);
                }
                free(cmd.fav);
                continue;
            }

            switch (cmd.type) {
            case SONOS_CMD_DISCOVER:
                last_discover_ms = now_ms();
                worker_do_discover();
                need_poll = true;
                break;

            case SONOS_CMD_POLL_NOW:
                need_poll = true;
                break;

            case SONOS_CMD_SET_VOLUME:
                if (cmd.room.ip[0] != '\0') {
                    esp_err_t err = sonos_set_volume(&cmd.room, cmd.group_vol, cmd.value);
                    if (err != ESP_OK) {
                        ESP_LOGW(TAG, "sonos_set_volume(%d) failed: %s", cmd.value, esp_err_to_name(err));
                    }
                }
                break;

            case SONOS_CMD_SET_MUTE:
                if (cmd.room.ip[0] != '\0') {
                    esp_err_t err = sonos_set_mute(&cmd.room, cmd.group_vol, cmd.value != 0);
                    if (err != ESP_OK) {
                        ESP_LOGW(TAG, "sonos_set_mute(%d) failed: %s", cmd.value, esp_err_to_name(err));
                    }
                    need_poll = true;
                }
                break;

            case SONOS_CMD_PLAY:
                if (cmd.room.coordinator_ip[0] != '\0') {
                    (void)sonos_play(cmd.room.coordinator_ip);
                    vTaskDelay(pdMS_TO_TICKS(100));
                    need_poll = true;
                }
                break;

            case SONOS_CMD_PAUSE:
                if (cmd.room.coordinator_ip[0] != '\0') {
                    (void)sonos_pause(cmd.room.coordinator_ip);
                    vTaskDelay(pdMS_TO_TICKS(100));
                    need_poll = true;
                }
                break;

            case SONOS_CMD_NEXT:
                if (cmd.room.coordinator_ip[0] != '\0') {
                    (void)sonos_next(cmd.room.coordinator_ip);
                    vTaskDelay(pdMS_TO_TICKS(200));
                    need_poll = true;
                }
                break;

            case SONOS_CMD_PREVIOUS:
                if (cmd.room.coordinator_ip[0] != '\0') {
                    (void)sonos_previous(cmd.room.coordinator_ip);
                    vTaskDelay(pdMS_TO_TICKS(200));
                    need_poll = true;
                }
                break;

            case SONOS_CMD_LOAD_FAVORITES:
                worker_do_load_favorites(&cmd.room);
                break;

            case SONOS_CMD_PLAY_FAVORITE:
                if (cmd.fav != NULL && cmd.room.coordinator_ip[0] != '\0') {
                    esp_err_t err = sonos_play_favorite(&cmd.room, cmd.fav);
                    if (err != ESP_OK) {
                        ESP_LOGW(TAG, "sonos_play_favorite('%s') failed: %s",
                                 cmd.fav->title, esp_err_to_name(err));
                    }
                    vTaskDelay(pdMS_TO_TICKS(300));
                    need_poll = true;
                }
                break;
            }

            free(cmd.fav);
        }

        int64_t t_ms = now_ms();
        if (wifi_mgr_is_connected() && !wifi_portal_is_active() &&
            (need_poll || (t_ms - last_poll_ms) >= SONOS_POLL_INTERVAL_MS)) {
            worker_do_poll();
            last_poll_ms = now_ms();
        }
    }
}

/* -------------------------------------------------------------------------
 * UI Input Handlers
 * ------------------------------------------------------------------------- */

static void handle_home_input(input_event_t evt, int64_t t_ms)
{
    switch (evt) {
    case INPUT_EVT_ROTATE_CW:
    case INPUT_EVT_ROTATE_CCW: {
        int delta = (evt == INPUT_EVT_ROTATE_CW) ? s_vol_step : -s_vol_step;
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        if (s_state.selected_room_idx >= 0 && s_state.selected_room_idx < s_state.room_count) {
            int new_vol = clamp_int(s_state.now_playing.volume + delta, 0, 100);
            s_state.now_playing.volume = new_vol;
            s_state.vol_optimistic_ms = t_ms;
            s_state.ui_dirty = true;
            s_pending_vol = new_vol;
            s_vol_dirty = true;
            s_vol_last_change_ms = t_ms;
        }
        xSemaphoreGive(s_mutex);
        break;
    }

    case INPUT_EVT_PSH_SHORT: {
        sonos_cmd_t cmd;
        memset(&cmd, 0, sizeof(cmd));
        bool valid = false;

        xSemaphoreTake(s_mutex, portMAX_DELAY);
        if (s_state.selected_room_idx >= 0 && s_state.selected_room_idx < s_state.room_count) {
            cmd.room = s_state.rooms[s_state.selected_room_idx];
            cmd.group_vol = s_state.group_vol_mode;
            if (s_state.now_playing.state == SONOS_STATE_PLAYING) {
                cmd.type = SONOS_CMD_PAUSE;
                s_state.now_playing.state = SONOS_STATE_PAUSED;
            } else {
                cmd.type = SONOS_CMD_PLAY;
                s_state.now_playing.state = SONOS_STATE_PLAYING;
            }
            s_state.ui_dirty = true;
            valid = true;
        }
        xSemaphoreGive(s_mutex);

        if (valid) {
            enqueue_cmd(&cmd);
        }
        break;
    }

    case INPUT_EVT_PSH_LONG: {
        sonos_cmd_t cmd;
        memset(&cmd, 0, sizeof(cmd));
        bool valid = false;

        xSemaphoreTake(s_mutex, portMAX_DELAY);
        if (s_state.selected_room_idx >= 0 && s_state.selected_room_idx < s_state.room_count) {
            bool new_mute = !s_state.now_playing.muted;
            s_state.now_playing.muted = new_mute;
            s_state.ui_dirty = true;
            cmd.type = SONOS_CMD_SET_MUTE;
            cmd.room = s_state.rooms[s_state.selected_room_idx];
            cmd.group_vol = s_state.group_vol_mode;
            cmd.value = new_mute ? 1 : 0;
            valid = true;
        }
        xSemaphoreGive(s_mutex);

        if (valid) {
            enqueue_cmd(&cmd);
        }
        break;
    }

    case INPUT_EVT_CON_SHORT:
        enqueue_simple_cmd(SONOS_CMD_NEXT);
        break;

    case INPUT_EVT_BAK_SHORT:
        enqueue_simple_cmd(SONOS_CMD_PREVIOUS);
        break;

    case INPUT_EVT_CON_LONG:
        s_screen = SCREEN_MENU;
        s_menu_cursor = 0;
        s_scroll_px = 0;
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_state.ui_dirty = true;
        xSemaphoreGive(s_mutex);
        break;

    case INPUT_EVT_BAK_LONG:
        s_favs_return_screen = SCREEN_HOME;
        s_favs_cursor = 0;
        s_scroll_px = 0;
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_state.favs_loading = true;
        s_state.favs_error = false;
        s_state.ui_dirty = true;
        xSemaphoreGive(s_mutex);
        s_screen = SCREEN_FAVORITES;
        enqueue_simple_cmd(SONOS_CMD_LOAD_FAVORITES);
        break;
    }
}

static void handle_menu_input(input_event_t evt)
{
    const int menu_count = 7;

    switch (evt) {
    case INPUT_EVT_ROTATE_CW:
        s_menu_cursor = clamp_int(s_menu_cursor + 1, 0, menu_count - 1);
        s_scroll_px = 0;
        break;
    case INPUT_EVT_ROTATE_CCW:
        s_menu_cursor = clamp_int(s_menu_cursor - 1, 0, menu_count - 1);
        s_scroll_px = 0;
        break;
    case INPUT_EVT_CON_SHORT:
    case INPUT_EVT_PSH_SHORT:
        if (s_menu_cursor == 0) {
            /* Favorites (FV:2) */
            s_favs_return_screen = SCREEN_MENU;
            s_favs_cursor = 0;
            s_scroll_px = 0;
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_state.favs_loading = true;
            s_state.favs_error = false;
            xSemaphoreGive(s_mutex);
            s_screen = SCREEN_FAVORITES;
            enqueue_simple_cmd(SONOS_CMD_LOAD_FAVORITES);
        } else if (s_menu_cursor == 1) {
            /* Rooms */
            s_rooms_return_screen = SCREEN_MENU;
            s_scroll_px = 0;
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_rooms_cursor = (s_state.selected_room_idx >= 0) ? s_state.selected_room_idx : 0;
            xSemaphoreGive(s_mutex);
            s_screen = SCREEN_ROOMS;
        } else if (s_menu_cursor == 2) {
            /* Display Rotation: cycle 0 -> 90 -> 180 -> 270 -> 0 */
            s_rotation = (s_rotation + 1) & 3;
            oled_gfx_set_rotation((oled_rotation_t)s_rotation);
            (void)app_config_set_rotation(s_rotation);
            s_scroll_px = 0;
            ESP_LOGI(TAG, "Display rotation set to %d deg", s_rotation * 90);
        } else if (s_menu_cursor == 3) {
            /* Toggle Volume Mode (Group / Solo) */
            bool new_mode = false;
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_state.group_vol_mode = !s_state.group_vol_mode;
            new_mode = s_state.group_vol_mode;
            xSemaphoreGive(s_mutex);
            (void)app_config_set_group_vol_mode(new_mode);
            s_scroll_px = 0;
            enqueue_simple_cmd(SONOS_CMD_POLL_NOW);
        } else if (s_menu_cursor == 4) {
            /* Rescan Sonos */
            enqueue_simple_cmd(SONOS_CMD_DISCOVER);
            s_screen = SCREEN_HOME;
            s_scroll_px = 0;
        } else if (s_menu_cursor == 5) {
            /* Wi-Fi Setup (SoftAP Web Portal) */
            enter_portal_screen();
            return;
        } else if (s_menu_cursor == 6) {
            /* System Info */
            s_screen = SCREEN_INFO;
        }
        break;
    case INPUT_EVT_BAK_SHORT:
    case INPUT_EVT_BAK_LONG:
        s_screen = SCREEN_HOME;
        s_scroll_px = 0;
        break;
    default:
        return;
    }

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.ui_dirty = true;
    xSemaphoreGive(s_mutex);
}

static void handle_rooms_input(input_event_t evt)
{
    int room_count = 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    room_count = s_state.room_count;
    xSemaphoreGive(s_mutex);

    switch (evt) {
    case INPUT_EVT_ROTATE_CW:
        if (room_count > 0) {
            s_rooms_cursor = clamp_int(s_rooms_cursor + 1, 0, room_count - 1);
            s_scroll_px = 0;
        }
        break;
    case INPUT_EVT_ROTATE_CCW:
        if (room_count > 0) {
            s_rooms_cursor = clamp_int(s_rooms_cursor - 1, 0, room_count - 1);
            s_scroll_px = 0;
        }
        break;
    case INPUT_EVT_CON_SHORT:
    case INPUT_EVT_PSH_SHORT:
        if (room_count > 0) {
            char chosen_name[APP_CONFIG_ROOM_MAX_LEN] = {0};
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            int idx = clamp_int(s_rooms_cursor, 0, s_state.room_count - 1);
            s_state.selected_room_idx = idx;
            s_state.scroll_reset = true;
            strncpy(chosen_name, s_state.rooms[idx].room_name, sizeof(chosen_name) - 1);
            xSemaphoreGive(s_mutex);

            (void)app_config_set_last_room(chosen_name);
            enqueue_simple_cmd(SONOS_CMD_POLL_NOW);
            s_screen = SCREEN_HOME;
            s_scroll_px = 0;
        } else {
            /* No rooms yet: trigger rescan */
            enqueue_simple_cmd(SONOS_CMD_DISCOVER);
            s_screen = SCREEN_HOME;
            s_scroll_px = 0;
        }
        break;
    case INPUT_EVT_BAK_SHORT:
    case INPUT_EVT_BAK_LONG:
        s_screen = s_rooms_return_screen;
        s_scroll_px = 0;
        break;
    default:
        return;
    }

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.ui_dirty = true;
    xSemaphoreGive(s_mutex);
}

static void handle_favorites_input(input_event_t evt)
{
    int fav_count = 0;
    bool loading = false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    fav_count = s_state.favorite_count;
    loading = s_state.favs_loading;
    xSemaphoreGive(s_mutex);

    switch (evt) {
    case INPUT_EVT_ROTATE_CW:
        if (!loading && fav_count > 0) {
            s_favs_cursor = clamp_int(s_favs_cursor + 1, 0, fav_count - 1);
            s_scroll_px = 0;
        }
        break;
    case INPUT_EVT_ROTATE_CCW:
        if (!loading && fav_count > 0) {
            s_favs_cursor = clamp_int(s_favs_cursor - 1, 0, fav_count - 1);
            s_scroll_px = 0;
        }
        break;
    case INPUT_EVT_CON_SHORT:
    case INPUT_EVT_PSH_SHORT:
        if (loading) {
            return;
        }
        if (fav_count > 0) {
            sonos_favorite_t *copy = malloc(sizeof(sonos_favorite_t));
            if (copy == NULL) {
                ESP_LOGE(TAG, "OOM copying favorite");
                return;
            }
            sonos_cmd_t cmd;
            memset(&cmd, 0, sizeof(cmd));
            cmd.type = SONOS_CMD_PLAY_FAVORITE;
            cmd.fav = copy;

            bool valid = false;
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            if (s_state.favorites != NULL &&
                s_state.favorite_count > 0 &&
                s_state.selected_room_idx >= 0 &&
                s_state.selected_room_idx < s_state.room_count) {
                int idx = clamp_int(s_favs_cursor, 0, s_state.favorite_count - 1);
                *copy = s_state.favorites[idx];
                cmd.room = s_state.rooms[s_state.selected_room_idx];
                cmd.group_vol = s_state.group_vol_mode;
                valid = true;
            }
            xSemaphoreGive(s_mutex);

            if (valid) {
                enqueue_cmd(&cmd);
                s_screen = SCREEN_HOME;
                s_scroll_px = 0;
            } else {
                free(copy);
            }
        } else {
            /* Retry loading favorites */
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_state.favs_loading = true;
            s_state.favs_error = false;
            xSemaphoreGive(s_mutex);
            enqueue_simple_cmd(SONOS_CMD_LOAD_FAVORITES);
        }
        break;
    case INPUT_EVT_BAK_SHORT:
    case INPUT_EVT_BAK_LONG:
        s_screen = s_favs_return_screen;
        s_scroll_px = 0;
        break;
    default:
        return;
    }

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.ui_dirty = true;
    xSemaphoreGive(s_mutex);
}

static void handle_portal_input(input_event_t evt)
{
    switch (evt) {
    case INPUT_EVT_BAK_SHORT:
    case INPUT_EVT_BAK_LONG:
        wifi_portal_stop();
        s_screen = SCREEN_HOME;
        s_scroll_px = 0;
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_state.ui_dirty = true;
        xSemaphoreGive(s_mutex);
        break;
    default:
        break;
    }
}

static void handle_info_input(input_event_t evt)
{
    switch (evt) {
    case INPUT_EVT_BAK_SHORT:
    case INPUT_EVT_BAK_LONG:
    case INPUT_EVT_CON_SHORT:
    case INPUT_EVT_PSH_SHORT:
        s_screen = SCREEN_MENU;
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_state.ui_dirty = true;
        xSemaphoreGive(s_mutex);
        break;
    default:
        break;
    }
}

/* -------------------------------------------------------------------------
 * UI Rendering
 * ------------------------------------------------------------------------- */

static void render_current_screen(void)
{
    bool wifi_up = wifi_mgr_is_connected();
    int rssi = wifi_mgr_get_rssi();

    if (s_screen == SCREEN_HOME) {
        char room_buf[80] = {0};
        char title_buf[128] = {0};
        char artist_buf[96] = {0};
        ui_now_playing_t ui;
        memset(&ui, 0, sizeof(ui));

        xSemaphoreTake(s_mutex, portMAX_DELAY);
        if (s_state.scroll_reset) {
            s_scroll_px = 0;
            s_state.scroll_reset = false;
        }
        bool discovering = s_state.discovering;
        int room_count = s_state.room_count;
        int idx = s_state.selected_room_idx;

        if (!wifi_up) {
            snprintf(room_buf, sizeof(room_buf), "Wi-Fi Offline");
            snprintf(title_buf, sizeof(title_buf), "Connecting Wi-Fi...");
            snprintf(artist_buf, sizeof(artist_buf), "Hold CON for Menu");
            ui.play_state = UI_PLAY_STOPPED;
            ui.volume = 0;
            ui.muted = false;
            ui.group_volume = s_state.group_vol_mode;
        } else if (discovering && room_count == 0) {
            snprintf(room_buf, sizeof(room_buf), "Sonos");
            snprintf(title_buf, sizeof(title_buf), "Scanning Sonos...");
            artist_buf[0] = '\0';
            ui.play_state = UI_PLAY_STOPPED;
            ui.volume = 0;
            ui.muted = false;
            ui.group_volume = s_state.group_vol_mode;
        } else if (room_count == 0 || idx < 0 || idx >= room_count) {
            snprintf(room_buf, sizeof(room_buf), "No Sonos Found");
            snprintf(title_buf, sizeof(title_buf), "Hold CON for Menu");
            snprintf(artist_buf, sizeof(artist_buf), "or wait for scan");
            ui.play_state = UI_PLAY_STOPPED;
            ui.volume = 0;
            ui.muted = false;
            ui.group_volume = s_state.group_vol_mode;
        } else {
            const sonos_room_t *r = &s_state.rooms[idx];
            if (r->group_member_count > 1) {
                snprintf(room_buf, sizeof(room_buf), "%s +%d", r->room_name, r->group_member_count - 1);
            } else {
                snprintf(room_buf, sizeof(room_buf), "%s", r->room_name);
            }
            if (s_state.now_playing.title[0] != '\0') {
                snprintf(title_buf, sizeof(title_buf), "%s", s_state.now_playing.title);
            } else if (!s_state.has_poll_data) {
                snprintf(title_buf, sizeof(title_buf), "Loading...");
            } else {
                snprintf(title_buf, sizeof(title_buf), "Not Playing");
            }
            snprintf(artist_buf, sizeof(artist_buf), "%s", s_state.now_playing.artist);
            ui.play_state = map_play_state(s_state.now_playing.state);
            ui.volume = s_state.now_playing.volume;
            ui.muted = s_state.now_playing.muted;
            ui.group_volume = s_state.group_vol_mode;
        }
        xSemaphoreGive(s_mutex);

        ui.room_name = room_buf;
        ui.title = title_buf;
        ui.artist = artist_buf;
        ui.wifi_connected = wifi_up;
        ui.wifi_rssi = rssi;

        (void)ui_render_now_playing(&ui, s_scroll_px);
    } else if (s_screen == SCREEN_MENU) {
        bool grp = false;
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        grp = s_state.group_vol_mode;
        xSemaphoreGive(s_mutex);

        char rot_label[24];
        snprintf(rot_label, sizeof(rot_label), "Rotation: %d\xC2\xB0", (s_rotation & 3) * 90);

        const char *items[7] = {
            "Favorites",
            "Rooms",
            rot_label,
            grp ? "Volume Mode: Group" : "Volume Mode: Solo",
            "Rescan Sonos",
            "Wi-Fi Setup",
            "System Info",
        };
        (void)ui_render_menu_scroll("Menu", items, 7, s_menu_cursor, s_scroll_px);
    } else if (s_screen == SCREEN_ROOMS) {
        static char room_labels[MAX_SONOS_ROOMS][80];
        const char *ptrs[MAX_SONOS_ROOMS];
        int count = 0;

        xSemaphoreTake(s_mutex, portMAX_DELAY);
        count = s_state.room_count;
        if (count > MAX_SONOS_ROOMS) {
            count = MAX_SONOS_ROOMS;
        }
        for (int i = 0; i < count; i++) {
            const sonos_room_t *r = &s_state.rooms[i];
            if (r->group_member_count > 1) {
                snprintf(room_labels[i], sizeof(room_labels[i]), "%s (+%d)",
                         r->room_name, r->group_member_count - 1);
            } else {
                snprintf(room_labels[i], sizeof(room_labels[i]), "%s", r->room_name);
            }
            ptrs[i] = room_labels[i];
        }
        xSemaphoreGive(s_mutex);

        if (count == 0) {
            const char *empty_items[1] = { "(No rooms - Rescan)" };
            (void)ui_render_menu_scroll("Rooms", empty_items, 1, 0, s_scroll_px);
        } else {
            s_rooms_cursor = clamp_int(s_rooms_cursor, 0, count - 1);
            (void)ui_render_menu_scroll("Rooms", ptrs, count, s_rooms_cursor, s_scroll_px);
        }
    } else if (s_screen == SCREEN_FAVORITES) {
        static char fav_labels[MAX_SONOS_FAVORITES][96];
        const char *ptrs[MAX_SONOS_FAVORITES];
        int count = 0;
        bool loading = false;
        bool load_err = false;

        xSemaphoreTake(s_mutex, portMAX_DELAY);
        loading = s_state.favs_loading;
        load_err = s_state.favs_error;
        if (!loading && s_state.favorites != NULL && s_state.favorite_count > 0) {
            count = s_state.favorite_count;
            if (count > MAX_SONOS_FAVORITES) {
                count = MAX_SONOS_FAVORITES;
            }
            for (int i = 0; i < count; i++) {
                snprintf(fav_labels[i], sizeof(fav_labels[i]), "%s", s_state.favorites[i].title);
                ptrs[i] = fav_labels[i];
            }
        }
        xSemaphoreGive(s_mutex);

        if (loading) {
            const char *loading_items[1] = { "Loading..." };
            (void)ui_render_menu_scroll("Favorites", loading_items, 1, 0, 0);
        } else if (count == 0) {
            const char *empty_items[1] = { load_err ? "(Load failed - Retry)" : "(No favorites)" };
            (void)ui_render_menu_scroll("Favorites", empty_items, 1, 0, s_scroll_px);
        } else {
            s_favs_cursor = clamp_int(s_favs_cursor, 0, count - 1);
            (void)ui_render_menu_scroll("Favorites", ptrs, count, s_favs_cursor, s_scroll_px);
        }
    } else if (s_screen == SCREEN_PORTAL) {
        char line0[48];
        char line1[48];
        snprintf(line0, sizeof(line0), "AP: %s", wifi_portal_get_ssid());
        snprintf(line1, sizeof(line1), "IP: %s", wifi_portal_get_ip());
        const char *lines[4] = {
            line0,
            line1,
            "Open in browser",
            "BAK to cancel",
        };
        (void)ui_render_info("Wi-Fi Setup", lines, 4);
    } else if (s_screen == SCREEN_INFO) {
        char ip_str[20] = "0.0.0.0";
        (void)wifi_mgr_get_ip_str(ip_str, sizeof(ip_str));

        char room_name[64] = "None";
        char room_ip[20] = "--";
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        if (s_state.selected_room_idx >= 0 && s_state.selected_room_idx < s_state.room_count) {
            snprintf(room_name, sizeof(room_name), "%s", s_state.rooms[s_state.selected_room_idx].room_name);
            snprintf(room_ip, sizeof(room_ip), "%s", s_state.rooms[s_state.selected_room_idx].ip);
        }
        xSemaphoreGive(s_mutex);

        char line0[48];
        char line1[48];
        char line2[80];
        char line3[48];
        snprintf(line0, sizeof(line0), "IP: %s", ip_str);
        if (wifi_up) {
            snprintf(line1, sizeof(line1), "RSSI: %d dBm", rssi);
        } else {
            snprintf(line1, sizeof(line1), "Wi-Fi: Offline");
        }
        snprintf(line2, sizeof(line2), "Room: %s", room_name);
        snprintf(line3, sizeof(line3), "Sonos: %s", room_ip);

        const char *lines[4] = { line0, line1, line2, line3 };
        (void)ui_render_info("System Info", lines, 4);
    }
}

/* -------------------------------------------------------------------------
 * UI Controller Task
 * ------------------------------------------------------------------------- */

static void ui_controller_task(void *arg)
{
    (void)arg;
    int64_t boot_ms = now_ms();
    int64_t last_scroll_ms = boot_ms;
    int64_t last_info_ms = boot_ms;
    s_last_activity_ms = boot_ms;
    bool prev_wifi = wifi_mgr_is_connected();
    bool auto_portal_handled = false;

    /* Auto-launch SoftAP setup portal immediately if no Wi-Fi credentials exist */
    if (!app_config_has_wifi_creds()) {
        ESP_LOGI(TAG, "No Wi-Fi credentials configured; launching setup portal");
        auto_portal_handled = true;
        enter_portal_screen();
    }

    /* Initial render */
    render_current_screen();

    while (1) {
        input_event_t evt;
        bool got_evt = input_mgr_receive(&evt, pdMS_TO_TICKS(UI_LOOP_TICK_MS));
        int64_t t_ms = now_ms();

        if (got_evt) {
            s_last_activity_ms = t_ms;
            if (!s_display_on) {
                /* First input on wake turns display back on cleanly */
                (void)sh1106_set_power(true);
                s_display_on = true;
                xSemaphoreTake(s_mutex, portMAX_DELAY);
                s_state.ui_dirty = true;
                xSemaphoreGive(s_mutex);
            } else {
                switch (s_screen) {
                case SCREEN_HOME:      handle_home_input(evt, t_ms); break;
                case SCREEN_MENU:      handle_menu_input(evt); break;
                case SCREEN_ROOMS:     handle_rooms_input(evt); break;
                case SCREEN_FAVORITES: handle_favorites_input(evt); break;
                case SCREEN_PORTAL:    handle_portal_input(evt); break;
                case SCREEN_INFO:      handle_info_input(evt); break;
                }
            }
        }

        /* Volume debounce: dispatch sonos_set_volume 120ms after last rotation */
        if (s_vol_dirty && (t_ms - s_vol_last_change_ms) >= VOL_DEBOUNCE_MS) {
            s_vol_dirty = false;
            sonos_cmd_t cmd;
            memset(&cmd, 0, sizeof(cmd));
            cmd.type = SONOS_CMD_SET_VOLUME;
            cmd.value = s_pending_vol;

            bool valid = false;
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            if (s_state.selected_room_idx >= 0 && s_state.selected_room_idx < s_state.room_count) {
                cmd.room = s_state.rooms[s_state.selected_room_idx];
                cmd.group_vol = s_state.group_vol_mode;
                valid = true;
            }
            xSemaphoreGive(s_mutex);

            if (valid) {
                enqueue_cmd(&cmd);
            }
        }

        /* Detect Wi-Fi connectivity transitions & initial connection timeout */
        bool wifi_now = wifi_mgr_is_connected();
        if (wifi_now) {
            auto_portal_handled = true;
        } else if (!auto_portal_handled && s_screen == SCREEN_HOME &&
                   (t_ms - boot_ms) >= WIFI_AUTO_PORTAL_MS) {
            ESP_LOGW(TAG, "Wi-Fi connection timed out after %ds; launching setup portal",
                     WIFI_AUTO_PORTAL_MS / 1000);
            auto_portal_handled = true;
            enter_portal_screen();
        }

        if (wifi_now != prev_wifi) {
            prev_wifi = wifi_now;
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_state.ui_dirty = true;
            xSemaphoreGive(s_mutex);
        }

        /* OLED auto-sleep (kept awake while SoftAP setup portal is active) */
        if (s_display_on && s_screen != SCREEN_PORTAL && s_sleep_sec > 0 &&
            (t_ms - s_last_activity_ms) >= ((int64_t)s_sleep_sec * 1000)) {
            (void)sh1106_set_power(false);
            s_display_on = false;
        }

        /* Marquee scroll tick (~100ms) on Home and scrollable menu/list screens */
        bool marquee_screen = (s_screen == SCREEN_HOME ||
                               s_screen == SCREEN_MENU ||
                               s_screen == SCREEN_ROOMS ||
                               s_screen == SCREEN_FAVORITES);
        if (s_display_on && marquee_screen && (t_ms - last_scroll_ms) >= MARQUEE_TICK_MS) {
            last_scroll_ms = t_ms;
            s_scroll_px += MARQUEE_STEP_PX;
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_state.ui_dirty = true;
            xSemaphoreGive(s_mutex);
        }

        /* Periodic System Info refresh */
        if (s_display_on && s_screen == SCREEN_INFO && (t_ms - last_info_ms) >= INFO_REFRESH_MS) {
            last_info_ms = t_ms;
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_state.ui_dirty = true;
            xSemaphoreGive(s_mutex);
        }

        /* Flush UI if dirty and display is awake */
        if (s_display_on) {
            bool dirty = false;
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            dirty = s_state.ui_dirty;
            s_state.ui_dirty = false;
            xSemaphoreGive(s_mutex);

            if (dirty) {
                render_current_screen();
            }
        }
    }
}

esp_err_t app_controller_start(void)
{
    memset(&s_state, 0, sizeof(s_state));
    s_state.selected_room_idx = -1;
    s_state.group_vol_mode = app_config_get_group_vol_mode();
    s_state.ui_dirty = true;

    s_vol_step = app_config_get_vol_step();
    if (s_vol_step <= 0) {
        s_vol_step = 2;
    }
    s_sleep_sec = app_config_get_sleep_sec();
    if (s_sleep_sec < 0) {
        s_sleep_sec = 0;
    }
    s_rotation = app_config_get_rotation() & 3;
    oled_gfx_set_rotation((oled_rotation_t)s_rotation);

    s_mutex = xSemaphoreCreateMutex();
    if (s_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    s_cmd_queue = xQueueCreate(CMD_QUEUE_LEN, sizeof(sonos_cmd_t));
    if (s_cmd_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreate(sonos_worker_task, "sonos_worker", 8192, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Failed to create sonos_worker task");
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreate(ui_controller_task, "ui_ctrl", 6144, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Failed to create ui_ctrl task");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Controller started (vol_step=%d, sleep_sec=%d, group_vol=%d, rot=%d)",
             s_vol_step, s_sleep_sec, (int)s_state.group_vol_mode, s_rotation * 90);
    return ESP_OK;
}
