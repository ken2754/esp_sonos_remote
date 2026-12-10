#include "oled_gfx.h"

#include <string.h>

static uint8_t s_fb[OLED_GFX_FB_SIZE];
static oled_rotation_t s_rotation = OLED_ROT_0;

/* Compact 5x7 ASCII font (0x20..0x7E), 5 columns per glyph, bit0 = top row */
static const uint8_t s_font5x7[95][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, /* ' ' */
    {0x00, 0x00, 0x5F, 0x00, 0x00}, /* '!' */
    {0x00, 0x07, 0x00, 0x07, 0x00}, /* '"' */
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, /* '#' */
    {0x24, 0x2A, 0x7F, 0x2A, 0x12}, /* '$' */
    {0x23, 0x13, 0x08, 0x64, 0x62}, /* '%' */
    {0x36, 0x49, 0x55, 0x22, 0x50}, /* '&' */
    {0x00, 0x05, 0x03, 0x00, 0x00}, /* ''' */
    {0x00, 0x1C, 0x22, 0x41, 0x00}, /* '(' */
    {0x00, 0x41, 0x22, 0x1C, 0x00}, /* ')' */
    {0x14, 0x08, 0x3E, 0x08, 0x14}, /* '*' */
    {0x08, 0x08, 0x3E, 0x08, 0x08}, /* '+' */
    {0x00, 0x50, 0x30, 0x00, 0x00}, /* ',' */
    {0x08, 0x08, 0x08, 0x08, 0x08}, /* '-' */
    {0x00, 0x60, 0x60, 0x00, 0x00}, /* '.' */
    {0x20, 0x10, 0x08, 0x04, 0x02}, /* '/' */
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, /* '0' */
    {0x00, 0x42, 0x7F, 0x40, 0x00}, /* '1' */
    {0x42, 0x61, 0x51, 0x49, 0x46}, /* '2' */
    {0x21, 0x41, 0x45, 0x4B, 0x31}, /* '3' */
    {0x18, 0x14, 0x12, 0x7F, 0x10}, /* '4' */
    {0x27, 0x45, 0x45, 0x45, 0x39}, /* '5' */
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, /* '6' */
    {0x01, 0x71, 0x09, 0x05, 0x03}, /* '7' */
    {0x36, 0x49, 0x49, 0x49, 0x36}, /* '8' */
    {0x06, 0x49, 0x49, 0x29, 0x1E}, /* '9' */
    {0x00, 0x36, 0x36, 0x00, 0x00}, /* ':' */
    {0x00, 0x56, 0x36, 0x00, 0x00}, /* ';' */
    {0x08, 0x14, 0x22, 0x41, 0x00}, /* '<' */
    {0x14, 0x14, 0x14, 0x14, 0x14}, /* '=' */
    {0x00, 0x41, 0x22, 0x14, 0x08}, /* '>' */
    {0x02, 0x01, 0x51, 0x09, 0x06}, /* '?' */
    {0x32, 0x49, 0x79, 0x41, 0x3E}, /* '@' */
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, /* 'A' */
    {0x7F, 0x49, 0x49, 0x49, 0x36}, /* 'B' */
    {0x3E, 0x41, 0x41, 0x41, 0x22}, /* 'C' */
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, /* 'D' */
    {0x7F, 0x49, 0x49, 0x49, 0x41}, /* 'E' */
    {0x7F, 0x09, 0x09, 0x09, 0x01}, /* 'F' */
    {0x3E, 0x41, 0x49, 0x49, 0x7A}, /* 'G' */
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, /* 'H' */
    {0x00, 0x41, 0x7F, 0x41, 0x00}, /* 'I' */
    {0x20, 0x40, 0x41, 0x3F, 0x01}, /* 'J' */
    {0x7F, 0x08, 0x14, 0x22, 0x41}, /* 'K' */
    {0x7F, 0x40, 0x40, 0x40, 0x40}, /* 'L' */
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, /* 'M' */
    {0x7F, 0x04, 0x08, 0x10, 0x7F}, /* 'N' */
    {0x3E, 0x41, 0x41, 0x41, 0x3E}, /* 'O' */
    {0x7F, 0x09, 0x09, 0x09, 0x06}, /* 'P' */
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, /* 'Q' */
    {0x7F, 0x09, 0x19, 0x29, 0x46}, /* 'R' */
    {0x46, 0x49, 0x49, 0x49, 0x31}, /* 'S' */
    {0x01, 0x01, 0x7F, 0x01, 0x01}, /* 'T' */
    {0x3F, 0x40, 0x40, 0x40, 0x3F}, /* 'U' */
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, /* 'V' */
    {0x3F, 0x40, 0x38, 0x40, 0x3F}, /* 'W' */
    {0x63, 0x14, 0x08, 0x14, 0x63}, /* 'X' */
    {0x07, 0x08, 0x70, 0x08, 0x07}, /* 'Y' */
    {0x61, 0x51, 0x49, 0x45, 0x43}, /* 'Z' */
    {0x00, 0x7F, 0x41, 0x41, 0x00}, /* '[' */
    {0x02, 0x04, 0x08, 0x10, 0x20}, /* '\' */
    {0x00, 0x41, 0x41, 0x7F, 0x00}, /* ']' */
    {0x04, 0x02, 0x01, 0x02, 0x04}, /* '^' */
    {0x40, 0x40, 0x40, 0x40, 0x40}, /* '_' */
    {0x00, 0x01, 0x02, 0x04, 0x00}, /* '`' */
    {0x20, 0x54, 0x54, 0x54, 0x78}, /* 'a' */
    {0x7F, 0x48, 0x44, 0x44, 0x38}, /* 'b' */
    {0x38, 0x44, 0x44, 0x44, 0x20}, /* 'c' */
    {0x38, 0x44, 0x44, 0x48, 0x7F}, /* 'd' */
    {0x38, 0x54, 0x54, 0x54, 0x18}, /* 'e' */
    {0x08, 0x7E, 0x09, 0x01, 0x02}, /* 'f' */
    {0x0C, 0x52, 0x52, 0x52, 0x3E}, /* 'g' */
    {0x7F, 0x08, 0x04, 0x04, 0x78}, /* 'h' */
    {0x00, 0x44, 0x7D, 0x40, 0x00}, /* 'i' */
    {0x20, 0x40, 0x44, 0x3D, 0x00}, /* 'j' */
    {0x7F, 0x10, 0x28, 0x44, 0x00}, /* 'k' */
    {0x00, 0x41, 0x7F, 0x40, 0x00}, /* 'l' */
    {0x7C, 0x04, 0x18, 0x04, 0x78}, /* 'm' */
    {0x7C, 0x08, 0x04, 0x04, 0x78}, /* 'n' */
    {0x38, 0x44, 0x44, 0x44, 0x38}, /* 'o' */
    {0x7C, 0x14, 0x14, 0x14, 0x08}, /* 'p' */
    {0x08, 0x14, 0x14, 0x18, 0x7C}, /* 'q' */
    {0x7C, 0x08, 0x04, 0x04, 0x08}, /* 'r' */
    {0x48, 0x54, 0x54, 0x54, 0x20}, /* 's' */
    {0x04, 0x3F, 0x44, 0x40, 0x20}, /* 't' */
    {0x3C, 0x40, 0x40, 0x20, 0x7C}, /* 'u' */
    {0x1C, 0x20, 0x40, 0x20, 0x1C}, /* 'v' */
    {0x3C, 0x40, 0x30, 0x40, 0x3C}, /* 'w' */
    {0x44, 0x28, 0x10, 0x28, 0x44}, /* 'x' */
    {0x0C, 0x50, 0x50, 0x50, 0x3C}, /* 'y' */
    {0x44, 0x64, 0x54, 0x4C, 0x44}, /* 'z' */
    {0x00, 0x08, 0x36, 0x41, 0x00}, /* '{' */
    {0x00, 0x00, 0x7F, 0x00, 0x00}, /* '|' */
    {0x00, 0x41, 0x36, 0x08, 0x00}, /* '}' */
    {0x08, 0x04, 0x08, 0x10, 0x08}, /* '~' */
};

void oled_gfx_set_rotation(oled_rotation_t rot)
{
    s_rotation = (oled_rotation_t)((unsigned)rot & 3U);
}

oled_rotation_t oled_gfx_get_rotation(void)
{
    return s_rotation;
}

int oled_gfx_width(void)
{
    return (s_rotation == OLED_ROT_90 || s_rotation == OLED_ROT_270)
               ? OLED_GFX_HEIGHT
               : OLED_GFX_WIDTH;
}

int oled_gfx_height(void)
{
    return (s_rotation == OLED_ROT_90 || s_rotation == OLED_ROT_270)
               ? OLED_GFX_WIDTH
               : OLED_GFX_HEIGHT;
}

void oled_gfx_clear(void)
{
    memset(s_fb, 0, sizeof(s_fb));
}

const uint8_t *oled_gfx_get_fb(void)
{
    return s_fb;
}

void oled_gfx_set_pixel(int lx, int ly, bool on)
{
    int lw = oled_gfx_width();
    int lh = oled_gfx_height();
    if (lx < 0 || lx >= lw || ly < 0 || ly >= lh) {
        return;
    }

    int px, py;
    switch (s_rotation) {
    case OLED_ROT_90:
        px = (OLED_GFX_WIDTH - 1) - ly;
        py = lx;
        break;
    case OLED_ROT_180:
        px = (OLED_GFX_WIDTH - 1) - lx;
        py = (OLED_GFX_HEIGHT - 1) - ly;
        break;
    case OLED_ROT_270:
        px = ly;
        py = (OLED_GFX_HEIGHT - 1) - lx;
        break;
    case OLED_ROT_0:
    default:
        px = lx;
        py = ly;
        break;
    }

    size_t idx = (size_t)(py >> 3) * OLED_GFX_WIDTH + (size_t)px;
    uint8_t mask = (uint8_t)(1U << (py & 7));
    if (on) {
        s_fb[idx] |= mask;
    } else {
        s_fb[idx] &= (uint8_t)(~mask);
    }
}

void oled_gfx_hline(int x, int y, int w, bool on)
{
    int lw = oled_gfx_width();
    int lh = oled_gfx_height();
    if (w <= 0 || y < 0 || y >= lh) {
        return;
    }
    int x0 = x < 0 ? 0 : x;
    int x1 = x + w;
    if (x1 > lw) {
        x1 = lw;
    }
    for (int px = x0; px < x1; px++) {
        oled_gfx_set_pixel(px, y, on);
    }
}

void oled_gfx_vline(int x, int y, int h, bool on)
{
    int lw = oled_gfx_width();
    int lh = oled_gfx_height();
    if (h <= 0 || x < 0 || x >= lw) {
        return;
    }
    int y0 = y < 0 ? 0 : y;
    int y1 = y + h;
    if (y1 > lh) {
        y1 = lh;
    }
    for (int py = y0; py < y1; py++) {
        oled_gfx_set_pixel(x, py, on);
    }
}

void oled_gfx_rect(int x, int y, int w, int h, bool on)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    oled_gfx_hline(x, y, w, on);
    if (h > 1) {
        oled_gfx_hline(x, y + h - 1, w, on);
    }
    if (h > 2) {
        oled_gfx_vline(x, y + 1, h - 2, on);
        if (w > 1) {
            oled_gfx_vline(x + w - 1, y + 1, h - 2, on);
        }
    }
}

void oled_gfx_fill_rect(int x, int y, int w, int h, bool on)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    for (int row = 0; row < h; row++) {
        oled_gfx_hline(x, y + row, w, on);
    }
}

void oled_gfx_progress_bar(int x, int y, int w, int h, int percent_0_100)
{
    if (w < 4 || h < 3) {
        return;
    }
    if (percent_0_100 < 0) {
        percent_0_100 = 0;
    } else if (percent_0_100 > 100) {
        percent_0_100 = 100;
    }

    oled_gfx_rect(x, y, w, h, true);
    int inner_w = w - 2;
    int inner_h = h - 2;
    oled_gfx_fill_rect(x + 1, y + 1, inner_w, inner_h, false);

    int fill_w = (inner_w * percent_0_100 + 50) / 100;
    if (fill_w > 0) {
        oled_gfx_fill_rect(x + 1, y + 1, fill_w, inner_h, true);
    }
}

void oled_gfx_draw_icon_play(int x, int y, bool on)
{
    /* 5x9 right-pointing triangle */
    for (int col = 0; col < 5; col++) {
        int top = col;
        int len = 9 - col * 2;
        if (len > 0) {
            oled_gfx_vline(x + col, y + top, len, on);
        }
    }
}

void oled_gfx_draw_icon_pause(int x, int y, bool on)
{
    /* Two 2x9 bars separated by 2px */
    oled_gfx_fill_rect(x, y, 2, 9, on);
    oled_gfx_fill_rect(x + 4, y, 2, 9, on);
}

void oled_gfx_draw_icon_stop(int x, int y, bool on)
{
    /* 7x7 square centered vertically in 9px */
    oled_gfx_fill_rect(x, y + 1, 7, 7, on);
}

void oled_gfx_draw_icon_speaker(int x, int y, bool muted, bool on)
{
    /* Speaker body (9px tall) */
    oled_gfx_fill_rect(x, y + 3, 2, 3, on);
    oled_gfx_vline(x + 2, y + 2, 5, on);
    oled_gfx_vline(x + 3, y + 1, 7, on);
    oled_gfx_vline(x + 4, y, 9, on);

    if (muted) {
        /* Small 'X' next to speaker */
        for (int i = 0; i < 4; i++) {
            oled_gfx_set_pixel(x + 6 + i, y + 2 + i, on);
            oled_gfx_set_pixel(x + 9 - i, y + 2 + i, on);
        }
    } else {
        /* Sound wave arcs */
        oled_gfx_vline(x + 6, y + 3, 3, on);
        oled_gfx_set_pixel(x + 8, y + 2, on);
        oled_gfx_vline(x + 9, y + 3, 3, on);
        oled_gfx_set_pixel(x + 8, y + 6, on);
    }
}

void oled_gfx_draw_icon_wifi(int x, int y, int rssi, bool connected, bool on)
{
    if (!connected) {
        /* Small 'x' inside 11x9 area */
        for (int i = 0; i < 7; i++) {
            oled_gfx_set_pixel(x + 2 + i, y + 1 + i, on);
            oled_gfx_set_pixel(x + 8 - i, y + 1 + i, on);
        }
        return;
    }

    /* 4 signal bars (2px wide, 1px gap -> 11px total width, 8px tall) */
    int bars = 1;
    if (rssi >= -55) {
        bars = 4;
    } else if (rssi >= -67) {
        bars = 3;
    } else if (rssi >= -78) {
        bars = 2;
    }

    for (int b = 0; b < 4; b++) {
        int bh = (b + 1) * 2;
        int bx = x + b * 3;
        int by = y + (8 - bh);
        if (b < bars) {
            oled_gfx_fill_rect(bx, by, 2, bh, on);
        } else {
            /* Tiny dot at baseline for unfilled bar */
            oled_gfx_hline(bx, y + 7, 2, on);
        }
    }
}

/* Decode one UTF-8 codepoint and advance *p. */
static uint32_t utf8_next(const char **p)
{
    const uint8_t *s = (const uint8_t *)(*p);
    if (!s || *s == 0) {
        return 0;
    }

    uint8_t c0 = s[0];
    if (c0 < 0x80) {
        *p += 1;
        return c0;
    } else if ((c0 & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(c0 & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
        *p += 2;
        return cp;
    } else if ((c0 & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(c0 & 0x0F) << 12) |
                      ((uint32_t)(s[1] & 0x3F) << 6) |
                      (uint32_t)(s[2] & 0x3F);
        *p += 3;
        return cp;
    } else if ((c0 & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 &&
               (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(c0 & 0x07) << 18) |
                      ((uint32_t)(s[1] & 0x3F) << 12) |
                      ((uint32_t)(s[2] & 0x3F) << 6) |
                      (uint32_t)(s[3] & 0x3F);
        *p += 4;
        return cp;
    }

    /* Invalid UTF-8 byte */
    *p += 1;
    return '?';
}

static void draw_5x7_glyph_clipped(int x, int y, int clip_x0, int clip_x1, uint32_t cp, bool on)
{
    uint8_t ch = (cp >= 0x20 && cp <= 0x7E) ? (uint8_t)cp : (uint8_t)'?';
    const uint8_t *cols = s_font5x7[ch - 0x20];

    for (int cx = 0; cx < 5; cx++) {
        int px = x + cx;
        if (px < clip_x0 || px >= clip_x1) {
            continue;
        }
        uint8_t bits = cols[cx];
        for (int cy = 0; cy < 7; cy++) {
            if (bits & (1U << cy)) {
                oled_gfx_set_pixel(px, y + cy, on);
            }
        }
    }
}

int oled_gfx_measure_text(const jp_font_t *font, const char *utf8)
{
    if (!utf8 || !*utf8) {
        return 0;
    }

    int width = 0;
    const char *p = utf8;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        if (cp == 0) {
            break;
        }
        if (font) {
            jp_glyph_t g;
            if (jp_font_find_glyph(font, cp, &g, NULL)) {
                width += g.x_advance;
                continue;
            }
        }
        width += 6; /* 5x7 fallback advance */
    }
    return width;
}

int oled_gfx_draw_text_clipped(int x, int y, int clip_x, int clip_w,
                               const jp_font_t *font, const char *utf8, bool on)
{
    if (!utf8 || !*utf8 || clip_w <= 0) {
        return 0;
    }

    int lw = oled_gfx_width();
    int lh = oled_gfx_height();

    int clip_x0 = clip_x < 0 ? 0 : clip_x;
    int clip_x1 = clip_x + clip_w;
    if (clip_x1 > lw) {
        clip_x1 = lw;
    }
    if (clip_x0 >= clip_x1) {
        return 0;
    }

    int cursor_x = x;
    const char *p = utf8;

    while (*p) {
        uint32_t cp = utf8_next(&p);
        if (cp == 0) {
            break;
        }

        if (font) {
            jp_glyph_t g;
            const uint8_t *bmp = NULL;
            if (jp_font_find_glyph(font, cp, &g, &bmp)) {
                if (bmp && g.width > 0 && g.height > 0) {
                    int gx = cursor_x + g.x_offset;
                    int gy = y + g.y_offset;
                    size_t row_bytes = ((size_t)g.width + 7U) / 8U;

                    if (gx + g.width > clip_x0 && gx < clip_x1) {
                        for (int py = 0; py < g.height; py++) {
                            int dy = gy + py;
                            if (dy < 0 || dy >= lh) {
                                continue;
                            }
                            const uint8_t *row = bmp + (size_t)py * row_bytes;
                            for (int px = 0; px < g.width; px++) {
                                int dx = gx + px;
                                if (dx < clip_x0 || dx >= clip_x1) {
                                    continue;
                                }
                                if (row[px >> 3] & (0x80U >> (px & 7))) {
                                    oled_gfx_set_pixel(dx, dy, on);
                                }
                            }
                        }
                    }
                }
                cursor_x += g.x_advance;
                continue;
            }
        }

        /* 5x7 ASCII fallback */
        if (cursor_x + 5 > clip_x0 && cursor_x < clip_x1) {
            draw_5x7_glyph_clipped(cursor_x, y, clip_x0, clip_x1, cp, on);
        }
        cursor_x += 6;
    }

    return cursor_x - x;
}

int oled_gfx_draw_text(int x, int y, const jp_font_t *font, const char *utf8, bool on)
{
    return oled_gfx_draw_text_clipped(x, y, 0, oled_gfx_width(), font, utf8, on);
}

void oled_gfx_draw_text_marquee(int x, int y, int max_w, const jp_font_t *font,
                                const char *utf8, int scroll_px, bool on)
{
    if (!utf8 || !*utf8 || max_w <= 0) {
        return;
    }

    int text_w = oled_gfx_measure_text(font, utf8);
    if (text_w <= max_w) {
        oled_gfx_draw_text_clipped(x, y, x, max_w, font, utf8, on);
        return;
    }

    const int gap = 24;
    int cycle = text_w + gap;
    int offset = (scroll_px > 0) ? (scroll_px % cycle) : 0;

    oled_gfx_draw_text_clipped(x - offset, y, x, max_w, font, utf8, on);
    if (x - offset + cycle < x + max_w) {
        oled_gfx_draw_text_clipped(x - offset + cycle, y, x, max_w, font, utf8, on);
    }
}
