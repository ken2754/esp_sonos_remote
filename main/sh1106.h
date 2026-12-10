#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SH1106_WIDTH        128
#define SH1106_HEIGHT       64
#define SH1106_PAGES        8
#define SH1106_FB_SIZE      (SH1106_WIDTH * SH1106_PAGES)
#define SH1106_COL_OFFSET   2

/**
 * @brief Initialize the I2C master bus and SH1106 128x64 monochrome OLED.
 *
 * @param sda_gpio    I2C SDA GPIO number
 * @param scl_gpio    I2C SCL GPIO number
 * @param freq_hz     I2C clock frequency in Hz (e.g. 400000)
 * @param i2c_addr    7-bit I2C address (typically 0x3C or 0x3D)
 */
esp_err_t sh1106_init(int sda_gpio, int scl_gpio, uint32_t freq_hz, uint8_t i2c_addr);

/**
 * @brief Flush a 1024-byte page-oriented framebuffer to the SH1106 panel.
 *
 * Applies the SH1106 +2 column offset on every page write.
 */
esp_err_t sh1106_flush(const uint8_t *fb_1024);

/**
 * @brief Turn the OLED display ON (true) or OFF / sleep (false).
 */
esp_err_t sh1106_set_power(bool on);

/**
 * @brief Set the OLED contrast (0x00..0xFF).
 */
esp_err_t sh1106_set_contrast(uint8_t val);

/**
 * @brief Set hardware brightness level (0=OFF, 1=Min, 2=Low, 3=High, 4=Max).
 *
 * Leaves SH1106 pump voltage (0x32), pre-charge (0xD9=0x22), and VCOMH (0xDB=0x35)
 * untouched at init defaults, adjusting contrast (0x81) cleanly with Display ON (0xAF).
 */
esp_err_t sh1106_set_brightness_level(int level);

/**
 * @brief Query whether the OLED display is currently powered on.
 */
bool sh1106_is_powered_on(void);

#ifdef __cplusplus
}
#endif
