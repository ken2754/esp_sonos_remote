#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SCREEN_HOME = 0,
    SCREEN_MENU,
    SCREEN_ROOMS,
    SCREEN_FAVORITES,
    SCREEN_PORTAL,
    SCREEN_INFO,
} app_screen_t;

/**
 * @brief Start the application controller (UI/input loop + Sonos worker/poll task).
 */
esp_err_t app_controller_start(void);

#ifdef __cplusplus
}
#endif
