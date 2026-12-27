#include "io.h"

#define COM1_PORT 0x3F8

static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

void orbis_serial_init(void) {
    outb(COM1_PORT + 1, 0x00); /* Disable interrupts */
    outb(COM1_PORT + 3, 0x80); /* Enable DLAB */
    outb(COM1_PORT + 0, 0x01); /* Divisor low byte (115200 baud) */
    outb(COM1_PORT + 1, 0x00); /* Divisor high byte */
    outb(COM1_PORT + 3, 0x03); /* 8 bits, no parity, 1 stop bit */
    outb(COM1_PORT + 2, 0xC7); /* Enable FIFO */
    outb(COM1_PORT + 4, 0x0B); /* IRQs enabled, RTS/DSR set */
}

void orbis_serial_putc(char c) {
    while ((inb(COM1_PORT + 5) & 0x20) == 0) {
        /* Wait for transmit buffer empty */
    }
    outb(COM1_PORT, (uint8_t)c);
}

void orbis_serial_write(const char *s) {
    if (!s) {
        return;
    }
    while (*s) {
        if (*s == '\n') {
            orbis_serial_putc('\r');
        }
        orbis_serial_putc(*s++);
    }
}

void orbis_serial_write_u64(uint64_t val) {
    char buf[21];
    int i = 0;
    if (val == 0) {
        orbis_serial_putc('0');
        return;
    }
    while (val > 0 && i < 20) {
        buf[i++] = (char)('0' + (val % 10));
        val /= 10;
    }
    while (i > 0) {
        orbis_serial_putc(buf[--i]);
    }
}

void orbis_serial_write_hex64(uint64_t val) {
    static const char hex[] = "0123456789ABCDEF";
    orbis_serial_write("0x");
    for (int i = 60; i >= 0; i -= 4) {
        orbis_serial_putc(hex[(val >> i) & 0xFULL]);
    }
}

int orbis_str_eq(const char *a, const char *b) {
    if (a == b) {
        return 1;
    }
    if (!a || !b) {
        return 0;
    }
    while (*a && *b) {
        if (*a != *b) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == *b;
}

void orbis_halt(void) {
    for (;;) {
        __asm__ volatile ("cli; hlt");
    }
}

void orbis_panic(const char *msg) {
    orbis_serial_write("\n[PANIC] ");
    orbis_serial_write(msg);
    orbis_serial_write("\n");
    orbis_halt();
}

uint8_t orbis_inb(uint16_t port) {
    return inb(port);
}

void orbis_outb(uint16_t port, uint8_t val) {
    outb(port, val);
}

uint16_t orbis_inw(uint16_t port) {
    uint16_t ret;
    __asm__ volatile ("inw %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

void orbis_outw(uint16_t port, uint16_t val) {
    __asm__ volatile ("outw %0, %1" : : "a"(val), "Nd"(port));
}

uint32_t orbis_inl(uint16_t port) {
    uint32_t ret;
    __asm__ volatile ("inl %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

void orbis_outl(uint16_t port, uint32_t val) {
    __asm__ volatile ("outl %0, %1" : : "a"(val), "Nd"(port));
}
