#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "jp_font.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Physical SH1106 panel dimensions */
#define OLED_GFX_WIDTH   128
#define OLED_GFX_HEIGHT  64
#define OLED_GFX_FB_SIZE 1024

typedef enum {
    OLED_ROT_0   = 0, /* 128x64 landscape (default) */
    OLED_ROT_90  = 1, /* 64x128 portrait (90 deg CW) */
    OLED_ROT_180 = 2, /* 128x64 landscape (upside down) */
    OLED_ROT_270 = 3, /* 64x128 portrait (270 deg CW / 90 deg CCW) */
} oled_rotation_t;

/**
 * @brief Set logical display rotation (0/90/180/270 degrees CW).
 */
void oled_gfx_set_rotation(oled_rotation_t rot);

/**
 * @brief Get current logical display rotation.
 */
oled_rotation_t oled_gfx_get_rotation(void);

/**
 * @brief Logical drawing width (128 for 0/180, 64 for 90/270).
 */
int oled_gfx_width(void);

/**
 * @brief Logical drawing height (64 for 0/180, 128 for 90/270).
 */
int oled_gfx_height(void);

/**
 * @brief Clear the 128x64 monochrome framebuffer (all pixels off).
 */
void oled_gfx_clear(void);

/**
 * @brief Get read-only pointer to the 1024-byte page-oriented framebuffer.
 */
const uint8_t *oled_gfx_get_fb(void);

/**
 * @brief Set or clear a single pixel in logical coordinates (bounds-checked & rotated).
 */
void oled_gfx_set_pixel(int x, int y, bool on);

/**
 * @brief Draw a horizontal line of length w starting at logical (x, y).
 */
void oled_gfx_hline(int x, int y, int w, bool on);

/**
 * @brief Draw a vertical line of length h starting at logical (x, y).
 */
void oled_gfx_vline(int x, int y, int h, bool on);

/**
 * @brief Draw a 1px rectangle outline.
 */
void oled_gfx_rect(int x, int y, int w, int h, bool on);

/**
 * @brief Draw a filled rectangle.
 */
void oled_gfx_fill_rect(int x, int y, int w, int h, bool on);

/**
 * @brief Draw a horizontal progress bar (0..100%).
 */
void oled_gfx_progress_bar(int x, int y, int w, int h, int percent_0_100);

/* Basic UI icons (all fit cleanly in ~9x9..11x9 px) */
void oled_gfx_draw_icon_play(int x, int y, bool on);
void oled_gfx_draw_icon_pause(int x, int y, bool on);
void oled_gfx_draw_icon_stop(int x, int y, bool on);
void oled_gfx_draw_icon_speaker(int x, int y, bool muted, bool on);
void oled_gfx_draw_icon_wifi(int x, int y, int rssi, bool connected, bool on);

/**
 * @brief Measure UTF-8 string width in pixels using font (or 5x7 ASCII fallback if font == NULL).
 */
int oled_gfx_measure_text(const jp_font_t *font, const char *utf8);

/**
 * @brief Draw UTF-8 string at (x, y) using font (or 5x7 ASCII fallback if font == NULL).
 * @return Total horizontal advance in pixels.
 */
int oled_gfx_draw_text(int x, int y, const jp_font_t *font, const char *utf8, bool on);

/**
 * @brief Draw UTF-8 string at (x, y) clipped horizontally to [clip_x, clip_x + clip_w).
 * @return Total horizontal advance in pixels.
 */
int oled_gfx_draw_text_clipped(int x, int y, int clip_x, int clip_w,
                               const jp_font_t *font, const char *utf8, bool on);

/**
 * @brief Draw UTF-8 string inside [x, x + max_w) with smooth horizontal marquee scrolling
 *        when the string is wider than max_w.
 */
void oled_gfx_draw_text_marquee(int x, int y, int max_w, const jp_font_t *font,
                                const char *utf8, int scroll_px, bool on);

#ifdef __cplusplus
}
#endif
