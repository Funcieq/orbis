#ifndef ORBIS_FB_H
#define ORBIS_FB_H

#include <stdint.h>

#include "limine.h"

void orbis_fb_init(const struct limine_framebuffer *fb);
uint64_t orbis_fb_width(void);
uint64_t orbis_fb_height(void);
void orbis_fb_clear(uint32_t rgb);
void orbis_fb_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb);
void orbis_fb_blit(const uint32_t *src, uint32_t w, uint32_t h);
void orbis_fb_blit_rect(const uint32_t *src, uint32_t src_w, uint32_t src_h, int32_t x, int32_t y, int32_t w, int32_t h);
void orbis_fb_scroll_up(uint32_t pixels, uint32_t bg_rgb);

#endif /* ORBIS_FB_H */
