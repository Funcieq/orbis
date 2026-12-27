#ifndef ORBIS_CONSOLE_H
#define ORBIS_CONSOLE_H

#include <stdint.h>

void orbis_console_init(void);
void orbis_console_clear(void);
void orbis_console_set_color(uint32_t fg_rgb, uint32_t bg_rgb);
void orbis_console_set_cursor(uint32_t col, uint32_t row);
void orbis_console_show_cursor(int visible);
void orbis_console_putc(char c);
void orbis_console_print(const char *s);
void orbis_console_println(const char *s);
void orbis_console_print_u64(uint64_t val);
void orbis_console_print_hex64(uint64_t val);

#endif /* ORBIS_CONSOLE_H */
