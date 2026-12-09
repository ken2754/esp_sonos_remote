#include "jp_font.h"

#include <string.h>
#include "esp_log.h"
#include "esp_partition.h"

static const char *TAG = "jp_font";

#define MAX_JP_FONTS 8

typedef struct __attribute__((packed)) {
    char magic[4];
    uint16_t version;
    uint16_t font_count;
} epdf_header_t;

typedef struct __attribute__((packed)) {
    char name[16];
    uint8_t line_height;
    uint8_t ascent;
    uint8_t descent;
    uint8_t reserved;
    uint32_t glyph_count;
    uint32_t glyphs_offset;
    uint32_t bitmap_offset;
    uint32_t bitmap_size;
} epdf_entry_t;

typedef struct __attribute__((packed)) {
    uint32_t codepoint;
    uint32_t bitmap_offset;
    uint8_t width;
    uint8_t height;
    int8_t x_offset;
    int8_t y_offset;
    uint8_t x_advance;
    uint8_t reserved[3];
} epdf_glyph_t;

typedef struct {
    char name[16];
    uint32_t glyph_count;
    uint32_t bitmap_size;
    const epdf_glyph_t *glyphs;
    const uint8_t *bitmap;
    jp_font_t font;
} jp_font_slot_t;

static const uint8_t *s_mmap_base = NULL;
static size_t s_mmap_size = 0;
static esp_partition_mmap_handle_t s_mmap_handle = 0;
static jp_font_slot_t s_slots[MAX_JP_FONTS];
static size_t s_slot_count = 0;

esp_err_t jp_font_init(void)
{
    if (s_mmap_base != NULL && s_slot_count > 0) {
        return ESP_OK;
    }

    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, 0x40, "fonts");
    if (!part) {
        ESP_LOGW(TAG, "Partition 'fonts' not found; using ASCII fallback");
        return ESP_ERR_NOT_FOUND;
    }

    if (s_mmap_base == NULL) {
        const void *ptr = NULL;
        esp_err_t err = esp_partition_mmap(part, 0, part->size,
                                           ESP_PARTITION_MMAP_DATA, &ptr, &s_mmap_handle);
        if (err != ESP_OK || !ptr) {
            ESP_LOGE(TAG, "esp_partition_mmap failed: %s", esp_err_to_name(err));
            return err != ESP_OK ? err : ESP_FAIL;
        }
        s_mmap_base = (const uint8_t *)ptr;
        s_mmap_size = part->size;
    }

    if (s_mmap_size < sizeof(epdf_header_t)) {
        ESP_LOGE(TAG, "Fonts partition too small");
        return ESP_ERR_INVALID_SIZE;
    }

    const epdf_header_t *hdr = (const epdf_header_t *)s_mmap_base;
    if (memcmp(hdr->magic, "EPDF", 4) != 0 || hdr->version != 1) {
        ESP_LOGW(TAG, "Invalid EPDF header (magic=%.4s, ver=%u); flash jp_fonts.bin",
                 hdr->magic, (unsigned)hdr->version);
        return ESP_ERR_INVALID_STATE;
    }

    uint16_t count = hdr->font_count;
    if (count > MAX_JP_FONTS) {
        count = MAX_JP_FONTS;
    }

    size_t entries_end = sizeof(epdf_header_t) + (size_t)count * sizeof(epdf_entry_t);
    if (entries_end > s_mmap_size) {
        ESP_LOGE(TAG, "Corrupt EPDF entry table");
        return ESP_ERR_INVALID_SIZE;
    }

    const epdf_entry_t *entries = (const epdf_entry_t *)(s_mmap_base + sizeof(epdf_header_t));
    s_slot_count = 0;

    for (uint16_t i = 0; i < count; i++) {
        const epdf_entry_t *e = &entries[i];
        size_t g_bytes = (size_t)e->glyph_count * sizeof(epdf_glyph_t);
        if ((size_t)e->glyphs_offset + g_bytes > s_mmap_size ||
            (size_t)e->bitmap_offset + (size_t)e->bitmap_size > s_mmap_size) {
            ESP_LOGE(TAG, "Font '%.*s' out of partition bounds", 16, e->name);
            continue;
        }

        jp_font_slot_t *slot = &s_slots[s_slot_count];
        memset(slot, 0, sizeof(*slot));
        memcpy(slot->name, e->name, 15);
        slot->name[15] = '\0';
        slot->glyph_count = e->glyph_count;
        slot->bitmap_size = e->bitmap_size;
        slot->glyphs = (const epdf_glyph_t *)(s_mmap_base + e->glyphs_offset);
        slot->bitmap = s_mmap_base + e->bitmap_offset;

        slot->font.line_height = e->line_height;
        slot->font.ascent = e->ascent;
        slot->font.descent = e->descent;
        slot->font.glyph_count = e->glyph_count;
        slot->font.ext_font = slot;

        ESP_LOGI(TAG, "Loaded JP font '%s': %lu glyphs, %lu bitmap bytes",
                 slot->name, (unsigned long)slot->glyph_count, (unsigned long)slot->bitmap_size);
        s_slot_count++;
    }

    return (s_slot_count > 0) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

bool jp_font_is_ready(void)
{
    return s_slot_count > 0;
}

const jp_font_t *jp_font_get(const char *name)
{
    if (!name) {
        return NULL;
    }
    for (size_t i = 0; i < s_slot_count; i++) {
        if (strcmp(s_slots[i].name, name) == 0) {
            return &s_slots[i].font;
        }
    }
    return NULL;
}

static const epdf_glyph_t *bsearch_glyph(const jp_font_slot_t *slot, uint32_t cp)
{
    if (!slot || !slot->glyphs || slot->glyph_count == 0) {
        return NULL;
    }
    uint32_t lo = 0;
    uint32_t hi = slot->glyph_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        uint32_t mcp = slot->glyphs[mid].codepoint;
        if (mcp == cp) {
            return &slot->glyphs[mid];
        } else if (mcp < cp) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return NULL;
}

bool jp_font_find_glyph(const jp_font_t *font, uint32_t codepoint,
                        jp_glyph_t *out_glyph, const uint8_t **out_bitmap)
{
    if (!font || !font->ext_font) {
        return false;
    }
    const jp_font_slot_t *slot = (const jp_font_slot_t *)font->ext_font;

    const epdf_glyph_t *g = bsearch_glyph(slot, codepoint);
    if (!g && codepoint != '?') {
        g = bsearch_glyph(slot, '?');
    }
    if (!g) {
        return false;
    }

    if (out_glyph) {
        out_glyph->codepoint = g->codepoint;
        out_glyph->width = g->width;
        out_glyph->height = g->height;
        out_glyph->x_offset = g->x_offset;
        out_glyph->y_offset = g->y_offset;
        out_glyph->x_advance = g->x_advance;
    }
    if (out_bitmap) {
        if (g->width > 0 && g->height > 0) {
            size_t row_bytes = ((size_t)g->width + 7U) / 8U;
            size_t need = row_bytes * (size_t)g->height;
            if ((size_t)g->bitmap_offset + need <= (size_t)slot->bitmap_size) {
                *out_bitmap = slot->bitmap + g->bitmap_offset;
            } else {
                *out_bitmap = NULL;
            }
        } else {
            *out_bitmap = NULL;
        }
    }
    return true;
}
