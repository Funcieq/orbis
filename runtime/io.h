#ifndef ORBIS_IO_H
#define ORBIS_IO_H

#include <stdint.h>

void orbis_serial_init(void);
void orbis_serial_putc(char c);
void orbis_serial_write(const char *s);
void orbis_serial_write_u64(uint64_t val);
void orbis_serial_write_hex64(uint64_t val);
int orbis_str_eq(const char *a, const char *b);
void orbis_panic(const char *msg);
void orbis_halt(void);

uint8_t orbis_inb(uint16_t port);
void orbis_outb(uint16_t port, uint8_t val);
uint16_t orbis_inw(uint16_t port);
void orbis_outw(uint16_t port, uint16_t val);
uint32_t orbis_inl(uint16_t port);
void orbis_outl(uint16_t port, uint32_t val);

#endif /* ORBIS_IO_H */
