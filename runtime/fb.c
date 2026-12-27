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
