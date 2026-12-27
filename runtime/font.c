#include "font.h"
#include "font8x16.h"
#include "font8x8.h"

static const OrbisFont default_font = {
    .name = "font8x16",
    .width = 8,
    .height = 16,
    .first_char = 0x20,
    .char_count = 95,
    .glyphs = &font8x16[0][0],
};

static const OrbisFont compact_font = {
    .name = "font8x8",
    .width = 8,
    .height = 8,
    .first_char = 0x20,
    .char_count = 95,
    .glyphs = &font8x8[0][0],
};

const OrbisFont *orbis_font_default(void) {
    return &default_font;
}

const OrbisFont *orbis_font_compact(void) {
    return &compact_font;
}

int32_t orbis_font_width(const OrbisFont *font) {
    return font ? (int32_t)font->width : 0;
}

int32_t orbis_font_height(const OrbisFont *font) {
    return font ? (int32_t)font->height : 0;
}

const char *orbis_font_name(const OrbisFont *font) {
    return (font && font->name) ? font->name : "";
}

int orbis_font_pixel(const OrbisFont *font, uint8_t ch, int32_t x, int32_t y) {
    if (!font || !font->glyphs) {
        return 0;
    }
    if (x < 0 || y < 0 || (uint32_t)x >= font->width || (uint32_t)y >= font->height) {
        return 0;
    }
    if (ch < font->first_char || ch >= font->first_char + font->char_count) {
        return 0;
    }
    uint32_t idx = (uint32_t)(ch - font->first_char);
    uint8_t row = font->glyphs[idx * font->height + (uint32_t)y];
    return (row & (uint8_t)(0x80u >> (uint32_t)x)) ? 1 : 0;
}
