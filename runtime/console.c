#include <stddef.h>

#include "console.h"
#include "fb.h"
#include "font8x16.h"

#define GLYPH_W     8
#define GLYPH_H     16
#define CELL_W      9
#define LINE_H      20
#define PAD_X       20
#define PAD_Y       16

/* Clean default terminal theme: pure black background, crisp light text. */
#define DEFAULT_FG  0xE5E5E5
#define DEFAULT_BG  0x000000

static uint32_t con_col = 0;
static uint32_t con_row = 0;
static uint32_t con_fg = DEFAULT_FG;
static uint32_t con_bg = DEFAULT_BG;
static int cursor_visible = 0;

static uint32_t max_cols(void) {
    uint64_t w = orbis_fb_width();
    if (w <= PAD_X * 2) {
        return 1;
    }
    return (uint32_t)((w - PAD_X * 2) / CELL_W);
}

static uint32_t max_rows(void) {
    uint64_t h = orbis_fb_height();
    if (h <= PAD_Y * 2) {
        return 1;
    }
    return (uint32_t)((h - PAD_Y * 2) / LINE_H);
}

static void draw_cursor_at(uint32_t col, uint32_t row, uint32_t color) {
    uint32_t px = PAD_X + col * CELL_W;
    uint32_t py = PAD_Y + row * LINE_H + (GLYPH_H - 2);
    orbis_fb_fill_rect(px, py, GLYPH_W, 2, color);
}

static void scroll_one_line(void) {
    orbis_fb_scroll_up(LINE_H, con_bg);
    if (con_row > 0) {
        con_row--;
    }
}

void orbis_console_init(void) {
    con_fg = DEFAULT_FG;
    con_bg = DEFAULT_BG;
    cursor_visible = 0;
    orbis_console_clear();
}

void orbis_console_clear(void) {
    con_col = 0;
    con_row = 0;
    orbis_fb_clear(con_bg);
}

void orbis_console_set_color(uint32_t fg_rgb, uint32_t bg_rgb) {
    con_fg = fg_rgb;
    con_bg = bg_rgb;
}

void orbis_console_set_cursor(uint32_t col, uint32_t row) {
    if (cursor_visible) {
        draw_cursor_at(con_col, con_row, con_bg);
    }
    con_col = col;
    con_row = row;
    if (cursor_visible) {
        draw_cursor_at(con_col, con_row, con_fg);
    }
}

void orbis_console_show_cursor(int visible) {
    if (cursor_visible && !visible) {
        draw_cursor_at(con_col, con_row, con_bg);
    }
    cursor_visible = visible;
    if (cursor_visible) {
        draw_cursor_at(con_col, con_row, con_fg);
    }
}

static void draw_glyph(uint32_t px, uint32_t py, char c) {
    if (c < 0x20 || c > 0x7E) {
        c = ' ';
    }
    const uint8_t *rows = font8x16[c - 0x20];
    orbis_fb_fill_rect(px, py, CELL_W, LINE_H, con_bg);
    for (uint32_t y = 0; y < GLYPH_H; y++) {
        uint8_t bits = rows[y];
        for (uint32_t x = 0; x < GLYPH_W; x++) {
            if (bits & (0x80u >> x)) {
                orbis_fb_fill_rect(px + x, py + y, 1, 1, con_fg);
            }
        }
    }
}

void orbis_console_putc(char c) {
    if (cursor_visible) {
        draw_cursor_at(con_col, con_row, con_bg);
    }

    if (c == '\b') {
        if (con_col > 0) {
            con_col--;
        } else if (con_row > 0) {
            con_row--;
            con_col = max_cols() - 1;
        }
        uint32_t px = PAD_X + con_col * CELL_W;
        uint32_t py = PAD_Y + con_row * LINE_H;
        orbis_fb_fill_rect(px, py, CELL_W, LINE_H, con_bg);
        if (cursor_visible) {
            draw_cursor_at(con_col, con_row, con_fg);
        }
        return;
    }

    if (c == '\n') {
        con_col = 0;
        con_row++;
        if (con_row >= max_rows()) {
            scroll_one_line();
        }
        if (cursor_visible) {
            draw_cursor_at(con_col, con_row, con_fg);
        }
        return;
    }

    if (c == '\r') {
        con_col = 0;
        if (cursor_visible) {
            draw_cursor_at(con_col, con_row, con_fg);
        }
        return;
    }

    uint32_t px = PAD_X + con_col * CELL_W;
    uint32_t py = PAD_Y + con_row * LINE_H;
    draw_glyph(px, py, c);
    con_col++;
    if (con_col >= max_cols()) {
        con_col = 0;
        con_row++;
        if (con_row >= max_rows()) {
            scroll_one_line();
        }
    }
    if (cursor_visible) {
        draw_cursor_at(con_col, con_row, con_fg);
    }
}

void orbis_console_print(const char *s) {
    if (!s) {
        return;
    }
    while (*s) {
        orbis_console_putc(*s++);
    }
}

void orbis_console_println(const char *s) {
    orbis_console_print(s);
    orbis_console_putc('\n');
}

void orbis_console_print_u64(uint64_t val) {
    char buf[21];
    int i = 0;
    if (val == 0) {
        orbis_console_putc('0');
        return;
    }
    while (val > 0 && i < 20) {
        buf[i++] = (char)('0' + (val % 10));
        val /= 10;
    }
    while (i > 0) {
        orbis_console_putc(buf[--i]);
    }
}

void orbis_console_print_hex64(uint64_t val) {
    static const char hex[] = "0123456789ABCDEF";
    orbis_console_print("0x");
    for (int i = 60; i >= 0; i -= 4) {
        orbis_console_putc(hex[(val >> i) & 0xFULL]);
    }
}
