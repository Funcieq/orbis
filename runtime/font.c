#include <stddef.h>

#include "font.h"
#include "font8x16.h"
#include "font8x8.h"
#include "pmm.h"

#define PSF1_MAGIC 0x0436u
#define PSF2_MAGIC 0x864AB572u

static const OrbisFont default_font = {
    .name = "font8x16",
    .width = 8,
    .height = 16,
    .first_char = 0x20,
    .char_count = 95,
    .bytes_per_glyph = 16,
    .bytes_per_row = 1,
    .glyphs = &font8x16[0][0],
    .alloc_phys = 0,
    .alloc_pages = 0,
};

static const OrbisFont compact_font = {
    .name = "font8x8",
    .width = 8,
    .height = 8,
    .first_char = 0x20,
    .char_count = 95,
    .bytes_per_glyph = 8,
    .bytes_per_row = 1,
    .glyphs = &font8x8[0][0],
    .alloc_phys = 0,
    .alloc_pages = 0,
};

static uint32_t rd16(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

const OrbisFont *orbis_font_default(void) {
    return &default_font;
}

const OrbisFont *orbis_font_compact(void) {
    return &compact_font;
}

const OrbisFont *orbis_font_load_psf(const void *data, uint64_t size, const char *name) {
    if (!data || size < 4) {
        return NULL;
    }
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t count = 0;
    uint32_t bpg = 0;
    uint32_t bpr = 0;
    uint64_t glyph_off = 0;

    if (rd16(bytes) == PSF1_MAGIC) {
        uint8_t mode = bytes[2];
        uint8_t charsize = bytes[3];
        if (charsize == 0) {
            return NULL;
        }
        width = 8;
        height = charsize;
        count = (mode & 0x01) ? 512u : 256u;
        bpg = charsize;
        bpr = 1;
        glyph_off = 4;
    } else if (size >= 32 && rd32(bytes) == PSF2_MAGIC) {
        uint32_t hdr_size = rd32(bytes + 8);
        count = rd32(bytes + 16);
        bpg = rd32(bytes + 20);
        height = rd32(bytes + 24);
        width = rd32(bytes + 28);
        if (hdr_size < 32 || width == 0 || height == 0 || count == 0 || bpg == 0) {
            return NULL;
        }
        bpr = (width + 7u) / 8u;
        if (bpr * height > bpg) {
            return NULL;
        }
        glyph_off = hdr_size;
    } else {
        return NULL;
    }

    uint64_t glyph_bytes = (uint64_t)count * (uint64_t)bpg;
    if (glyph_off + glyph_bytes > size) {
        return NULL;
    }

    uint64_t total_bytes = sizeof(OrbisFont) + glyph_bytes;
    uint64_t pages = (total_bytes + ORBIS_PAGE_SIZE - 1) / ORBIS_PAGE_SIZE;
    uint64_t phys = orbis_pmm_alloc_pages(pages);
    if (phys == 0) {
        return NULL;
    }

    uint8_t *mem = (uint8_t *)(phys + orbis_pmm_hhdm_offset());
    OrbisFont *f = (OrbisFont *)mem;
    uint8_t *dst_glyphs = mem + sizeof(OrbisFont);
    for (uint64_t i = 0; i < glyph_bytes; i++) {
        dst_glyphs[i] = bytes[glyph_off + i];
    }

    f->name = name ? name : "psf";
    f->width = width;
    f->height = height;
    f->first_char = 0;
    f->char_count = count;
    f->bytes_per_glyph = bpg;
    f->bytes_per_row = bpr;
    f->glyphs = dst_glyphs;
    f->alloc_phys = phys;
    f->alloc_pages = pages;
    return f;
}

void orbis_font_free(const OrbisFont *font) {
    if (!font || font->alloc_phys == 0 || font->alloc_pages == 0) {
        return;
    }
    uint64_t phys = font->alloc_phys;
    uint64_t pages = font->alloc_pages;
    for (uint64_t i = 0; i < pages; i++) {
        orbis_pmm_free_page(phys + i * ORBIS_PAGE_SIZE);
    }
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
    uint64_t row_off = (uint64_t)idx * font->bytes_per_glyph + (uint64_t)y * font->bytes_per_row;
    uint8_t byte = font->glyphs[row_off + (uint32_t)(x / 8)];
    return (byte & (uint8_t)(0x80u >> (uint32_t)(x % 8))) ? 1 : 0;
}
