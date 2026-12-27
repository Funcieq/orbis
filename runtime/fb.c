#include <stddef.h>

#include "fb.h"

static const struct limine_framebuffer *active_fb = NULL;

void orbis_fb_init(const struct limine_framebuffer *fb) {
    active_fb = fb;
}

uint64_t orbis_fb_width(void) {
    return active_fb ? active_fb->width : 0;
}

uint64_t orbis_fb_height(void) {
    return active_fb ? active_fb->height : 0;
}

void orbis_fb_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb) {
    if (!active_fb || active_fb->bpp != 32 || !active_fb->address) {
        return;
    }
    uint64_t fw = active_fb->width;
    uint64_t fh = active_fb->height;
    uint64_t pitch = active_fb->pitch;
    uint8_t *base = (uint8_t *)active_fb->address;

    for (uint64_t row = y; row < (uint64_t)y + h && row < fh; row++) {
        uint32_t *line = (uint32_t *)(base + row * pitch);
        for (uint64_t col = x; col < (uint64_t)x + w && col < fw; col++) {
            line[col] = rgb;
        }
    }
}

void orbis_fb_clear(uint32_t rgb) {
    if (!active_fb) {
        return;
    }
    orbis_fb_fill_rect(0, 0, (uint32_t)active_fb->width, (uint32_t)active_fb->height, rgb);
}

void orbis_fb_blit(const uint32_t *src, uint32_t w, uint32_t h) {
    if (!active_fb || active_fb->bpp != 32 || !active_fb->address || !src) {
        return;
    }
    uint64_t fw = active_fb->width;
    uint64_t fh = active_fb->height;
    uint64_t pitch = active_fb->pitch;
    uint8_t *base = (uint8_t *)active_fb->address;

    uint64_t rows = (h < fh) ? h : fh;
    uint64_t cols = (w < fw) ? w : fw;
    for (uint64_t row = 0; row < rows; row++) {
        uint32_t *dst_line = (uint32_t *)(base + row * pitch);
        const uint32_t *src_line = src + row * w;
        for (uint64_t col = 0; col < cols; col++) {
            dst_line[col] = src_line[col];
        }
    }
}

void orbis_fb_blit_rect(const uint32_t *src, uint32_t src_w, uint32_t src_h, int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!active_fb || active_fb->bpp != 32 || !active_fb->address || !src || w <= 0 || h <= 0) {
        return;
    }
    int32_t fw = (int32_t)active_fb->width;
    int32_t fh = (int32_t)active_fb->height;
    int32_t max_w = ((int32_t)src_w < fw) ? (int32_t)src_w : fw;
    int32_t max_h = ((int32_t)src_h < fh) ? (int32_t)src_h : fh;

    int32_t x0 = (x < 0) ? 0 : x;
    int32_t y0 = (y < 0) ? 0 : y;
    int32_t x1 = (x + w > max_w) ? max_w : (x + w);
    int32_t y1 = (y + h > max_h) ? max_h : (y + h);
    if (x0 >= x1 || y0 >= y1) {
        return;
    }

    uint64_t pitch = active_fb->pitch;
    uint8_t *base = (uint8_t *)active_fb->address;
    for (int32_t row = y0; row < y1; row++) {
        uint32_t *dst_line = (uint32_t *)(base + (uint64_t)row * pitch);
        const uint32_t *src_line = src + (uint64_t)row * src_w;
        for (int32_t col = x0; col < x1; col++) {
            dst_line[col] = src_line[col];
        }
    }
}

void orbis_fb_scroll_up(uint32_t pixels, uint32_t bg_rgb) {
    if (!active_fb || active_fb->bpp != 32 || !active_fb->address) {
        return;
    }
    uint64_t fw = active_fb->width;
    uint64_t fh = active_fb->height;
    uint64_t pitch = active_fb->pitch;
    uint8_t *base = (uint8_t *)active_fb->address;

    if (pixels >= fh) {
        orbis_fb_clear(bg_rgb);
        return;
    }

    uint64_t move_rows = fh - pixels;
    for (uint64_t row = 0; row < move_rows; row++) {
        uint32_t *dst = (uint32_t *)(base + row * pitch);
        const uint32_t *src = (const uint32_t *)(base + (row + pixels) * pitch);
        for (uint64_t col = 0; col < fw; col++) {
            dst[col] = src[col];
        }
    }
    orbis_fb_fill_rect(0, (uint32_t)move_rows, (uint32_t)fw, pixels, bg_rgb);
}
