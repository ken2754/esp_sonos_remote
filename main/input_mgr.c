#include "input_mgr.h"

#include <string.h>
#include "driver/gpio.h"
#include "driver/pulse_cnt.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"

static const char *TAG = "input_mgr";

#define INPUT_QUEUE_LEN         32
#define INPUT_POLL_PERIOD_MS    10
#define BUTTON_DEBOUNCE_MS      25
#define BUTTON_LONG_PRESS_MS    650
#define PCNT_LIMIT              1000
#define PCNT_GLITCH_NS          5000
#define DEFAULT_COUNTS_PER_DET  4

typedef struct {
    int gpio;
    input_event_t short_evt;
    input_event_t long_evt;
    bool last_raw;
    bool stable_pressed;
    bool long_fired;
    int64_t last_change_ms;
    int64_t press_start_ms;
} button_state_t;

static QueueHandle_t s_queue = NULL;
static pcnt_unit_handle_t s_pcnt_unit = NULL;
static pcnt_channel_handle_t s_pcnt_chan_a = NULL;
static pcnt_channel_handle_t s_pcnt_chan_b = NULL;
static int s_counts_per_detent = DEFAULT_COUNTS_PER_DET;
static button_state_t s_buttons[3];
static TaskHandle_t s_task_handle = NULL;

static inline int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void emit_event(input_event_t evt)
{
    if (s_queue != NULL) {
        if (xQueueSend(s_queue, &evt, 0) != pdTRUE) {
            ESP_LOGW(TAG, "Input queue full, dropping event %d", (int)evt);
        }
    }
}

static void poll_buttons(int64_t t_ms)
{
    for (int i = 0; i < 3; i++) {
        button_state_t *b = &s_buttons[i];
        if (b->gpio < 0) {
            continue;
        }
        bool raw = (gpio_get_level((gpio_num_t)b->gpio) == 0);
        if (raw != b->last_raw) {
            b->last_raw = raw;
            b->last_change_ms = t_ms;
        }

        if ((t_ms - b->last_change_ms) >= BUTTON_DEBOUNCE_MS && raw != b->stable_pressed) {
            b->stable_pressed = raw;
            if (b->stable_pressed) {
                b->press_start_ms = t_ms;
                b->long_fired = false;
            } else {
                if (!b->long_fired) {
                    emit_event(b->short_evt);
                }
            }
        }

        if (b->stable_pressed && !b->long_fired) {
            if ((t_ms - b->press_start_ms) >= BUTTON_LONG_PRESS_MS) {
                b->long_fired = true;
                emit_event(b->long_evt);
            }
        }
    }
}

static void input_poll_task(void *arg)
{
    (void)arg;
    int last_count = 0;
    int accum = 0;

    while (1) {
        if (s_pcnt_unit != NULL) {
            int count = 0;
            if (pcnt_unit_get_count(s_pcnt_unit, &count) == ESP_OK) {
                int delta = count - last_count;
                if (delta < -(PCNT_LIMIT / 2)) {
                    delta += PCNT_LIMIT;
                } else if (delta > (PCNT_LIMIT / 2)) {
                    delta -= PCNT_LIMIT;
                }
                last_count = count;
                accum += delta;

                while (accum >= s_counts_per_detent) {
                    accum -= s_counts_per_detent;
                    emit_event(INPUT_EVT_ROTATE_CW);
                }
                while (accum <= -s_counts_per_detent) {
                    accum += s_counts_per_detent;
                    emit_event(INPUT_EVT_ROTATE_CCW);
                }
            }
        }

        poll_buttons(now_ms());
        vTaskDelay(pdMS_TO_TICKS(INPUT_POLL_PERIOD_MS));
    }
}

static esp_err_t init_encoder(int gpio_tra, int gpio_trb)
{
    pcnt_unit_config_t unit_cfg = {
        .high_limit = PCNT_LIMIT,
        .low_limit = -PCNT_LIMIT,
    };
    esp_err_t err = pcnt_new_unit(&unit_cfg, &s_pcnt_unit);
    if (err != ESP_OK) {
        return err;
    }

    pcnt_glitch_filter_config_t filter_cfg = {
        .max_glitch_ns = PCNT_GLITCH_NS,
    };
    err = pcnt_unit_set_glitch_filter(s_pcnt_unit, &filter_cfg);
    if (err != ESP_OK) {
        return err;
    }

    pcnt_chan_config_t chan_a_cfg = {
        .edge_gpio_num = gpio_tra,
        .level_gpio_num = gpio_trb,
    };
    err = pcnt_new_channel(s_pcnt_unit, &chan_a_cfg, &s_pcnt_chan_a);
    if (err != ESP_OK) {
        return err;
    }

    pcnt_chan_config_t chan_b_cfg = {
        .edge_gpio_num = gpio_trb,
        .level_gpio_num = gpio_tra,
    };
    err = pcnt_new_channel(s_pcnt_unit, &chan_b_cfg, &s_pcnt_chan_b);
    if (err != ESP_OK) {
        return err;
    }

    /* Full quadrature (x4) decoding */
    err = pcnt_channel_set_edge_action(s_pcnt_chan_a,
                                       PCNT_CHANNEL_EDGE_ACTION_DECREASE,
                                       PCNT_CHANNEL_EDGE_ACTION_INCREASE);
    if (err != ESP_OK) {
        return err;
    }
    err = pcnt_channel_set_level_action(s_pcnt_chan_a,
                                        PCNT_CHANNEL_LEVEL_ACTION_KEEP,
                                        PCNT_CHANNEL_LEVEL_ACTION_INVERSE);
    if (err != ESP_OK) {
        return err;
    }

    err = pcnt_channel_set_edge_action(s_pcnt_chan_b,
                                       PCNT_CHANNEL_EDGE_ACTION_INCREASE,
                                       PCNT_CHANNEL_EDGE_ACTION_DECREASE);
    if (err != ESP_OK) {
        return err;
    }
    err = pcnt_channel_set_level_action(s_pcnt_chan_b,
                                        PCNT_CHANNEL_LEVEL_ACTION_KEEP,
                                        PCNT_CHANNEL_LEVEL_ACTION_INVERSE);
    if (err != ESP_OK) {
        return err;
    }

    /* Enable internal pull-ups for EC11 mechanical contacts */
    gpio_pullup_en((gpio_num_t)gpio_tra);
    gpio_pulldown_dis((gpio_num_t)gpio_tra);
    gpio_pullup_en((gpio_num_t)gpio_trb);
    gpio_pulldown_dis((gpio_num_t)gpio_trb);

    err = pcnt_unit_enable(s_pcnt_unit);
    if (err != ESP_OK) {
        return err;
    }
    err = pcnt_unit_clear_count(s_pcnt_unit);
    if (err != ESP_OK) {
        return err;
    }
    return pcnt_unit_start(s_pcnt_unit);
}

static esp_err_t init_buttons(int gpio_psh, int gpio_con, int gpio_bak)
{
    uint64_t pin_mask = 0;
    int gpios[3] = { gpio_psh, gpio_con, gpio_bak };
    input_event_t short_evts[3] = { INPUT_EVT_PSH_SHORT, INPUT_EVT_CON_SHORT, INPUT_EVT_BAK_SHORT };
    input_event_t long_evts[3]  = { INPUT_EVT_PSH_LONG,  INPUT_EVT_CON_LONG,  INPUT_EVT_BAK_LONG  };

    int64_t t_ms = now_ms();
    memset(s_buttons, 0, sizeof(s_buttons));

    for (int i = 0; i < 3; i++) {
        s_buttons[i].gpio = gpios[i];
        s_buttons[i].short_evt = short_evts[i];
        s_buttons[i].long_evt = long_evts[i];
        s_buttons[i].last_change_ms = t_ms;
        if (gpios[i] >= 0) {
            pin_mask |= (1ULL << gpios[i]);
        }
    }

    if (pin_mask != 0) {
        gpio_config_t io_cfg = {
            .pin_bit_mask = pin_mask,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        esp_err_t err = gpio_config(&io_cfg);
        if (err != ESP_OK) {
            return err;
        }
    }

    for (int i = 0; i < 3; i++) {
        if (s_buttons[i].gpio >= 0) {
            bool pressed = (gpio_get_level((gpio_num_t)s_buttons[i].gpio) == 0);
            s_buttons[i].last_raw = pressed;
            s_buttons[i].stable_pressed = pressed;
            s_buttons[i].long_fired = pressed;
        }
    }

    return ESP_OK;
}

esp_err_t input_mgr_init(const input_mgr_config_t *cfg)
{
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_task_handle != NULL) {
        return ESP_OK;
    }

    s_counts_per_detent = (cfg->counts_per_detent > 0) ? cfg->counts_per_detent : DEFAULT_COUNTS_PER_DET;

    s_queue = xQueueCreate(INPUT_QUEUE_LEN, sizeof(input_event_t));
    if (s_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = init_encoder(cfg->gpio_tra, cfg->gpio_trb);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to init PCNT encoder: %s", esp_err_to_name(err));
        return err;
    }

    err = init_buttons(cfg->gpio_psh, cfg->gpio_con, cfg->gpio_bak);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to init buttons: %s", esp_err_to_name(err));
        return err;
    }

    BaseType_t ok = xTaskCreate(input_poll_task, "input_mgr", 3072, NULL, 6, &s_task_handle);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "Failed to create input_mgr task");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Initialized (TRA=%d TRB=%d PSH=%d CON=%d BAK=%d)",
             cfg->gpio_tra, cfg->gpio_trb, cfg->gpio_psh, cfg->gpio_con, cfg->gpio_bak);
    return ESP_OK;
}

QueueHandle_t input_mgr_get_queue(void)
{
    return s_queue;
}

bool input_mgr_receive(input_event_t *out_evt, TickType_t ticks_to_wait)
{
    if (s_queue == NULL || out_evt == NULL) {
        return false;
    }
    return xQueueReceive(s_queue, out_evt, ticks_to_wait) == pdTRUE;
}
