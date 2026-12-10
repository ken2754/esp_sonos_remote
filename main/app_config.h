#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_CONFIG_SSID_MAX_LEN  33
#define APP_CONFIG_PASS_MAX_LEN  65
#define APP_CONFIG_ROOM_MAX_LEN  64
#define APP_CONFIG_AC_IP_MAX_LEN 16

/**
 * @brief Initialize NVS flash and configuration storage.
 */
esp_err_t app_config_init(void);

/**
 * @brief Read Wi-Fi credentials from NVS, falling back to Kconfig defaults.
 */
esp_err_t app_config_get_wifi(char *ssid, size_t ssid_len, char *password, size_t pass_len);

/**
 * @brief Save Wi-Fi credentials to NVS.
 */
esp_err_t app_config_set_wifi(const char *ssid, const char *password);

/**
 * @brief Check whether a non-empty Wi-Fi SSID is configured (NVS or Kconfig).
 */
bool app_config_has_wifi_creds(void);

/**
 * @brief Read the last selected Sonos room name from NVS.
 * @return ESP_OK if found, ESP_ERR_NOT_FOUND if no room has been saved yet.
 */
esp_err_t app_config_get_last_room(char *room_name, size_t max_len);

/**
 * @brief Save the last selected Sonos room name to NVS.
 */
esp_err_t app_config_set_last_room(const char *room_name);

/**
 * @brief Read the default Sonos room name from NVS (aliases last_room).
 * @return ESP_OK if found, ESP_ERR_NOT_FOUND if unset.
 */
esp_err_t app_config_get_default_room(char *buf, size_t max_len);

/**
 * @brief Save the default Sonos room name to NVS (empty string clears it).
 */
esp_err_t app_config_set_default_room(const char *name);

/**
 * @brief Get volume step per encoder detent (NVS override or Kconfig default).
 */
int app_config_get_vol_step(void);

/**
 * @brief Save volume step per encoder detent to NVS (clamped to 1..10).
 */
esp_err_t app_config_set_vol_step(int step);

/**
 * @brief Get OLED auto-sleep timeout in seconds (NVS override or Kconfig default).
 *        0 disables auto-sleep.
 */
int app_config_get_sleep_sec(void);

/**
 * @brief Save OLED auto-sleep timeout in seconds to NVS (clamped to 0..600, 0 = disabled).
 */
esp_err_t app_config_set_sleep_sec(int sec);

/**
 * @brief Get persisted volume control mode (true = group volume, false = room volume).
 */
bool app_config_get_group_vol_mode(void);

/**
 * @brief Save volume control mode (true = group volume, false = room volume).
 */
esp_err_t app_config_set_group_vol_mode(bool group_vol);

/**
 * @brief Get persisted OLED display rotation (0=0°, 1=90°, 2=180°, 3=270°). Default 0.
 */
int app_config_get_rotation(void);

/**
 * @brief Save OLED display rotation to NVS (0..3).
 */
esp_err_t app_config_set_rotation(int rot);

/**
 * @brief Read ECHONET Lite AC IPv4 address from NVS ("app_cfg"/"ac_ip").
 * @return ESP_OK if found, ESP_ERR_NOT_FOUND if unset.
 */
esp_err_t app_config_get_ac_ip(char *buf, size_t max_len);

/**
 * @brief Save ECHONET Lite AC IPv4 address to NVS ("app_cfg"/"ac_ip").
 *        Empty string clears the key.
 */
esp_err_t app_config_set_ac_ip(const char *ip);

/**
 * @brief Get active OLED brightness level (1..4: 1=Ultra Low, 2=Low, 3=Medium, 4=Max). Default 4.
 */
int app_config_get_active_brightness(void);

/**
 * @brief Save active OLED brightness level to NVS (clamped 1..4).
 */
esp_err_t app_config_set_active_brightness(int level);

/**
 * @brief Get playback-sleep OLED brightness level (0..4: 0=Off, 1=Ultra Low..4=Max). Default 2.
 */
int app_config_get_play_brightness(void);

/**
 * @brief Save playback-sleep OLED brightness level to NVS (clamped 0..4).
 */
esp_err_t app_config_set_play_brightness(int level);

#ifdef __cplusplus
}
#endif
