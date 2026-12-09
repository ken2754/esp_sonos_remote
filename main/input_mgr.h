#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    INPUT_EVT_ROTATE_CW = 0,
    INPUT_EVT_ROTATE_CCW,
    INPUT_EVT_PSH_SHORT,
    INPUT_EVT_PSH_LONG,
    INPUT_EVT_CON_SHORT,
    INPUT_EVT_CON_LONG,
    INPUT_EVT_BAK_SHORT,
    INPUT_EVT_BAK_LONG,
} input_event_t;

typedef struct {
    int gpio_tra;
    int gpio_trb;
    int gpio_psh;
    int gpio_con;
    int gpio_bak;
    int counts_per_detent; /**< Quadrature counts per detent (0 = default 4) */
} input_mgr_config_t;

/**
 * @brief Initialize EC11 rotary encoder (PCNT) and 3 buttons (PSH/CON/BAK).
 */
esp_err_t input_mgr_init(const input_mgr_config_t *cfg);

/**
 * @brief Return the FreeRTOS queue handle receiving input_event_t items.
 */
QueueHandle_t input_mgr_get_queue(void);

/**
 * @brief Receive the next input event from the queue.
 */
bool input_mgr_receive(input_event_t *out_evt, TickType_t ticks_to_wait);

#ifdef __cplusplus
}
#endif
