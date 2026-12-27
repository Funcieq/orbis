#ifndef ORBIS_MOUSE_H
#define ORBIS_MOUSE_H

#include <stdint.h>

void orbis_mouse_init(int32_t max_x, int32_t max_y);
void orbis_mouse_handle_irq(void);
int32_t orbis_mouse_x(void);
int32_t orbis_mouse_y(void);
uint32_t orbis_mouse_buttons(void);
int orbis_mouse_left(void);
int orbis_mouse_right(void);
uint64_t orbis_mouse_packets(void);
int orbis_mouse_ready(void);

#endif /* ORBIS_MOUSE_H */
