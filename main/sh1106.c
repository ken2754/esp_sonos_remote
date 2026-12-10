#include "sh1106.h"

#include <string.h>
#include "driver/i2c_master.h"
#include "esp_log.h"

static const char *TAG = "sh1106";

#define SH1106_I2C_TIMEOUT_MS 100

static i2c_master_bus_handle_t s_i2c_bus = NULL;
static i2c_master_dev_handle_t s_i2c_dev = NULL;
static bool s_powered_on = false;

static esp_err_t sh1106_send_cmds(const uint8_t *cmds, size_t len)
{
    if (!s_i2c_dev) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!cmds || len == 0) {
        return ESP_OK;
    }

    uint8_t buf[32];
    if (len + 1 > sizeof(buf)) {
        return ESP_ERR_INVALID_ARG;
    }
    buf[0] = 0x00; /* Co=0, D/C#=0: command stream */
    memcpy(&buf[1], cmds, len);
    return i2c_master_transmit(s_i2c_dev, buf, len + 1, SH1106_I2C_TIMEOUT_MS);
}

esp_err_t sh1106_init(int sda_gpio, int scl_gpio, uint32_t freq_hz, uint8_t i2c_addr)
{
    if (s_i2c_dev != NULL) {
        return ESP_OK;
    }

    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = scl_gpio,
        .sda_io_num = sda_gpio,
        .glitch_ignore_cnt = 7,
        .flags = {
            .enable_internal_pullup = true,
        },
    };

    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_i2c_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_new_master_bus failed: %s", esp_err_to_name(err));
        return err;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = i2c_addr,
        .scl_speed_hz = freq_hz,
    };

    err = i2c_master_bus_add_device(s_i2c_bus, &dev_cfg, &s_i2c_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_master_bus_add_device failed: %s", esp_err_to_name(err));
        i2c_del_master_bus(s_i2c_bus);
        s_i2c_bus = NULL;
        return err;
    }

    static const uint8_t init_seq[] = {
        0xAE,       /* Display OFF */
        0xD5, 0x80, /* Set display clock divide ratio / oscillator freq */
        0xA8, 0x3F, /* Set multiplex ratio (1 to 64) */
        0xD3, 0x00, /* Set display offset = 0 */
        0x40,       /* Set display start line = 0 */
        0xAD, 0x8B, /* Set DC-DC converter ON */
        0x32,       /* Set pump voltage (8.0V) */
        0xA1,       /* Segment remap: col 127 mapped to SEG0 */
        0xC8,       /* COM output scan direction: remapped (COM63 -> COM0) */
        0xDA, 0x12, /* Set COM pins hardware config (alternative) */
        0x81, 0xCF, /* Set contrast */
        0xD9, 0x22, /* Set pre-charge period */
        0xDB, 0x35, /* Set VCOMH deselect level */
        0xA4,       /* Entire display ON (resume from RAM) */
        0xA6,       /* Normal display (non-inverted) */
    };

    err = sh1106_send_cmds(init_seq, sizeof(init_seq));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SH1106 init sequence failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t blank[SH1106_FB_SIZE];
    memset(blank, 0, sizeof(blank));
    err = sh1106_flush(blank);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SH1106 initial clear failed: %s", esp_err_to_name(err));
        return err;
    }

    err = sh1106_set_power(true);
    if (err != ESP_OK) {
        return err;
    }

    ESP_LOGI(TAG, "SH1106 initialized (SDA=%d, SCL=%d, freq=%luHz, addr=0x%02X)",
             sda_gpio, scl_gpio, (unsigned long)freq_hz, i2c_addr);
    return ESP_OK;
}

esp_err_t sh1106_flush(const uint8_t *fb_1024)
{
    if (!s_i2c_dev) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!fb_1024) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t page_tx[1 + SH1106_WIDTH];
    page_tx[0] = 0x40; /* Co=0, D/C#=1: GDDRAM data stream */

    const uint8_t col_low = (uint8_t)(0x00U | (SH1106_COL_OFFSET & 0x0FU));
    const uint8_t col_high = (uint8_t)(0x10U | ((SH1106_COL_OFFSET >> 4) & 0x0FU));

    for (uint8_t page = 0; page < SH1106_PAGES; page++) {
        uint8_t page_cmds[3] = {
            (uint8_t)(0xB0U | page),
            col_low,
            col_high,
        };
        esp_err_t err = sh1106_send_cmds(page_cmds, sizeof(page_cmds));
        if (err != ESP_OK) {
            return err;
        }

        memcpy(&page_tx[1], &fb_1024[page * SH1106_WIDTH], SH1106_WIDTH);
        err = i2c_master_transmit(s_i2c_dev, page_tx, sizeof(page_tx), SH1106_I2C_TIMEOUT_MS);
        if (err != ESP_OK) {
            return err;
        }
    }

    return ESP_OK;
}

esp_err_t sh1106_set_power(bool on)
{
    uint8_t cmd = on ? 0xAF : 0xAE;
    esp_err_t err = sh1106_send_cmds(&cmd, 1);
    if (err == ESP_OK) {
        s_powered_on = on;
    }
    return err;
}

esp_err_t sh1106_set_contrast(uint8_t val)
{
    uint8_t cmds[2] = { 0x81, val };
    return sh1106_send_cmds(cmds, sizeof(cmds));
}

esp_err_t sh1106_set_brightness_level(int level)
{
    if (!s_i2c_dev) {
        return ESP_ERR_INVALID_STATE;
    }

    if (level < 0) {
        level = 0;
    } else if (level > 4) {
        level = 4;
    }

    if (level == 0) {
        esp_err_t err = sh1106_set_power(false);
        ESP_LOGI(TAG, "Brightness level=0 (OFF) -> %s", esp_err_to_name(err));
        return err;
    }

    static const uint8_t s_contrast[4] = {
        0x00, /* 1: Min */
        0x18, /* 2: Low */
        0x60, /* 3: High */
        0xCF, /* 4: Max */
    };

    uint8_t contrast = s_contrast[level - 1];
    esp_err_t err = sh1106_set_contrast(contrast);
    if (err == ESP_OK) {
        err = sh1106_set_power(true);
    }

    ESP_LOGI(TAG, "Brightness level=%d (contrast=0x%02X) -> %s",
             level, contrast, esp_err_to_name(err));
    return err;
}

bool sh1106_is_powered_on(void)
{
    return s_powered_on;
}
