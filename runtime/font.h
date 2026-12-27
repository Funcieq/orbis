#ifndef ORBIS_FONT_H
#define ORBIS_FONT_H

#include <stdint.h>

typedef struct OrbisFont {
    const char *name;
    uint32_t width;
    uint32_t height;
    uint32_t first_char;
    uint32_t char_count;
    uint32_t bytes_per_glyph;
    uint32_t bytes_per_row;
    const uint8_t *glyphs;
    uint64_t alloc_phys;
    uint64_t alloc_pages;
} OrbisFont;

const OrbisFont *orbis_font_default(void);
const OrbisFont *orbis_font_compact(void);
const OrbisFont *orbis_font_load_psf(const void *data, uint64_t size, const char *name);
void orbis_font_free(const OrbisFont *font);
int32_t orbis_font_width(const OrbisFont *font);
int32_t orbis_font_height(const OrbisFont *font);
const char *orbis_font_name(const OrbisFont *font);
int orbis_font_pixel(const OrbisFont *font, uint8_t ch, int32_t x, int32_t y);

#endif /* ORBIS_FONT_H */
