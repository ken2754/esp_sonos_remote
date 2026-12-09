#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Single glyph metadata in a 1bpp packed bitmap font (EPDF v1).
 *
 * Glyph bitmaps are MSB-first, row-major, ((width + 7) / 8) bytes per row,
 * where bit=1 represents a foreground pixel and bit=0 is transparent.
 */
typedef struct {
    uint32_t codepoint;
    uint8_t width;
    uint8_t height;
    int8_t x_offset;
    int8_t y_offset;
    uint8_t x_advance;
} jp_glyph_t;

typedef struct {
    uint8_t line_height;
    uint8_t ascent;
    uint8_t descent;
    uint32_t glyph_count;
    const void *ext_font;   /* Internal mmap'd font slot pointer */
} jp_font_t;

/**
 * @brief Memory-map the 'fonts' flash partition and register embedded Japanese fonts.
 *
 * Returns ESP_OK if loaded, or an error code (e.g. ESP_ERR_NOT_FOUND /
 * ESP_ERR_INVALID_STATE) if the partition is missing or not flashed with EPDF v1.
 * Callers can safely fall back to the built-in 5x7 ASCII font when unavailable.
 */
esp_err_t jp_font_init(void);

/**
 * @brief Returns true if at least one EPDF v1 font is loaded and ready.
 */
bool jp_font_is_ready(void);

/**
 * @brief Retrieve a registered Japanese font by name (e.g. "jp_12_reg", "jp_14_reg").
 * @return Pointer to jp_font_t or NULL if not found / not initialized.
 */
const jp_font_t *jp_font_get(const char *name);

/**
 * @brief Look up a glyph in a loaded Japanese font using binary search.
 *
 * Falls back to '?' if the requested codepoint is not present.
 * Sets *out_bitmap to NULL for whitespace glyphs (width == 0 || height == 0).
 */
bool jp_font_find_glyph(const jp_font_t *font, uint32_t codepoint,
                        jp_glyph_t *out_glyph, const uint8_t **out_bitmap);

#ifdef __cplusplus
}
#endif
