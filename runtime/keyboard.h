#ifndef ORBIS_KEYBOARD_H
#define ORBIS_KEYBOARD_H

#include <stdint.h>

void orbis_kbd_handle_irq(void);
uint8_t orbis_kbd_read_key(void);
const char *orbis_kbd_read_line(void);

#endif /* ORBIS_KEYBOARD_H */
