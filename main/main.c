#include <stdio.h>
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_config.h"
#include "app_controller.h"
#include "board_pins.h"
#include "input_mgr.h"
#include "jp_font.h"
#include "matter_controller.h"
#include "oled_gfx.h"
#include "sh1106.h"
#include "ui_renderer.h"
#include "wifi_mgr.h"

static const char *TAG = "main";

void app_main(void)
{
    /* 1. Initial power-rail settle delay for USB hub compatibility */
    vTaskDelay(pdMS_TO_TICKS(300));
    ESP_LOGI(TAG, "Starting ESP32-S3 Sonos Remote");

    /* 2. Low-power init first: NVS config, JP font mmap, EC11 + buttons */
    ESP_ERROR_CHECK(app_config_init());

    esp_err_t font_err = jp_font_init();
    if (font_err != ESP_OK) {
        ESP_LOGW(TAG, "JP font pack unavailable (%s); using built-in 5x7 ASCII",
                 esp_err_to_name(font_err));
    }

    input_mgr_config_t in_cfg = {
        .gpio_tra = BOARD_PIN_ENC_TRA,
        .gpio_trb = BOARD_PIN_ENC_TRB,
        .gpio_psh = BOARD_PIN_ENC_PSH,
        .gpio_con = BOARD_PIN_BTN_CON,
        .gpio_bak = BOARD_PIN_BTN_BAK,
        .counts_per_detent = 4,
    };
    ESP_ERROR_CHECK(input_mgr_init(&in_cfg));

    /* 3. Matter Controller & Commissioner BEFORE wifi_mgr_init() and OLED
     *    (BLE + Wi-Fi RF init runs while OLED 8V charge pump is still OFF) */
    esp_err_t matter_err = matter_controller_init();
    if (matter_err != ESP_OK) {
        ESP_LOGE(TAG, "Matter controller init failed: %s", esp_err_to_name(matter_err));
    }

    /* 4. Let BLE/RF init current spike settle */
    vTaskDelay(pdMS_TO_TICKS(300));

    /* 5. Initialize Wi-Fi STA (atop esp_matter's Wi-Fi stack) */
    esp_err_t wifi_err = wifi_mgr_init();
    if (wifi_err == ESP_ERR_NOT_FOUND) {
        ESP_LOGW(TAG, "No Wi-Fi SSID configured; setup portal will auto-start");
    } else if (wifi_err != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi init failed: %s", esp_err_to_name(wifi_err));
    }

    /* 6. Let initial Wi-Fi association current spike settle */
    vTaskDelay(pdMS_TO_TICKS(250));

    /* 7. Initialize SH1106 128x64 I2C OLED last (charge pump starts after RF spikes) */
    int rot = app_config_get_rotation();
    oled_gfx_set_rotation((oled_rotation_t)rot);
    oled_gfx_clear();
    esp_err_t oled_err = sh1106_init(BOARD_PIN_OLED_SDA,
                                     BOARD_PIN_OLED_SCL,
                                     BOARD_OLED_I2C_FREQ_HZ,
                                     BOARD_OLED_I2C_ADDR);
    if (oled_err != ESP_OK) {
        ESP_LOGE(TAG, "SH1106 init failed: %s", esp_err_to_name(oled_err));
    } else {
        int active_bri = app_config_get_active_brightness();
        (void)sh1106_set_brightness_level(active_bri);
        ESP_LOGI(TAG, "OLED initialized (rotation=%d deg, brightness=%d)", (rot & 3) * 90, active_bri);
        (void)ui_render_boot("Starting...");
    }

    /* 8. Start application controller (UI loop + Sonos worker/poll task) */
    ESP_ERROR_CHECK(app_controller_start());
}
