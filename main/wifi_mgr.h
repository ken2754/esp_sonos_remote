#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize Wi-Fi STA using credentials from app_config and start connecting.
 *        Auto-reconnects on disconnect with exponential backoff.
 * @return ESP_OK on startup, ESP_ERR_NOT_FOUND if no SSID is configured.
 */
esp_err_t wifi_mgr_init(void);

/**
 * @brief Wait until Wi-Fi obtains an IPv4 address or timeout expires.
 * @param timeout_ms Maximum time to wait in milliseconds.
 * @return ESP_OK if connected, ESP_ERR_TIMEOUT otherwise.
 */
esp_err_t wifi_mgr_wait_connected(uint32_t timeout_ms);

/**
 * @brief Check whether Wi-Fi STA is currently connected with a valid IPv4 address.
 */
bool wifi_mgr_is_connected(void);

/**
 * @brief Copy the current IPv4 address string (e.g. "192.168.1.42") into buf.
 *        Writes "0.0.0.0" if not connected.
 */
esp_err_t wifi_mgr_get_ip_str(char *buf, size_t buf_len);

/**
 * @brief Get current AP RSSI in dBm, or -127 if disconnected.
 */
int wifi_mgr_get_rssi(void);

#ifdef __cplusplus
}
#endif
