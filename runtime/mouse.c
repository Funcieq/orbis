#include "mouse.h"
#include "io.h"

#define PS2_DATA   0x60
#define PS2_STATUS 0x64
#define PS2_CMD    0x64

static volatile int32_t mouse_x = 0;
static volatile int32_t mouse_y = 0;
static int32_t bound_x = 640;
static int32_t bound_y = 480;
static volatile uint32_t mouse_buttons = 0;
static volatile uint64_t mouse_packets = 0;
static int mouse_ready = 0;

static uint8_t pkt_cycle = 0;
static uint8_t pkt_bytes[3];

static int wait_write(void) {
    for (int i = 0; i < 100000; i++) {
        if ((orbis_inb(PS2_STATUS) & 0x02) == 0) {
            return 1;
        }
    }
    return 0;
}

static int wait_read(void) {
    for (int i = 0; i < 100000; i++) {
        if ((orbis_inb(PS2_STATUS) & 0x01) != 0) {
            return 1;
        }
    }
    return 0;
}

static void mouse_write(uint8_t val) {
    if (!wait_write()) {
        return;
    }
    orbis_outb(PS2_CMD, 0xD4);
    if (!wait_write()) {
        return;
    }
    orbis_outb(PS2_DATA, val);
}

static uint8_t mouse_read(void) {
    if (!wait_read()) {
        return 0;
    }
    return orbis_inb(PS2_DATA);
}

void orbis_mouse_init(int32_t max_x, int32_t max_y) {
    if (max_x > 0) {
        bound_x = max_x;
    }
    if (max_y > 0) {
        bound_y = max_y;
    }
    mouse_x = bound_x / 2;
    mouse_y = bound_y / 2;
    mouse_buttons = 0;
    mouse_packets = 0;
    pkt_cycle = 0;

    /* Enable auxiliary PS/2 device (mouse). */
    wait_write();
    orbis_outb(PS2_CMD, 0xA8);

    /* Enable IRQ12 (bit 1) and enable mouse clock (clear bit 5) in controller config. */
    wait_write();
    orbis_outb(PS2_CMD, 0x20);
    uint8_t status = mouse_read();
    status |= 0x02;
    status &= (uint8_t)~0x20;
    wait_write();
    orbis_outb(PS2_CMD, 0x60);
    wait_write();
    orbis_outb(PS2_DATA, status);

    /* Set default parameters (0xF6) and enable packet streaming (0xF4). */
    mouse_write(0xF6);
    (void)mouse_read(); /* ACK */
    mouse_write(0xF4);
    (void)mouse_read(); /* ACK */

    mouse_ready = 1;
}

void orbis_mouse_handle_irq(void) {
    uint8_t status = orbis_inb(PS2_STATUS);
    /* Verify output buffer full (bit 0) and data comes from auxiliary mouse port (bit 5). */
    if ((status & 0x21) != 0x21) {
        return;
    }
    uint8_t b = orbis_inb(PS2_DATA);

    if (pkt_cycle == 0) {
        /* Byte 0 must have sync bit (bit 3) set. */
        if ((b & 0x08) == 0) {
            return;
        }
        pkt_bytes[0] = b;
        pkt_cycle = 1;
        return;
    }
    if (pkt_cycle == 1) {
        pkt_bytes[1] = b;
        pkt_cycle = 2;
        return;
    }

    pkt_bytes[2] = b;
    pkt_cycle = 0;

    uint8_t flags = pkt_bytes[0];
    /* Ignore packets with X/Y overflow flags set. */
    if (flags & 0xC0) {
        return;
    }

    int32_t dx = (int32_t)pkt_bytes[1];
    int32_t dy = (int32_t)pkt_bytes[2];
    if (flags & 0x10) {
        dx -= 256;
    }
    if (flags & 0x20) {
        dy -= 256;
    }

    int32_t nx = mouse_x + dx;
    int32_t ny = mouse_y - dy; /* Invert Y so moving up decreases screen Y. */
    if (nx < 0) nx = 0;
    if (ny < 0) ny = 0;
    if (nx >= bound_x) nx = bound_x - 1;
    if (ny >= bound_y) ny = bound_y - 1;

    mouse_x = nx;
    mouse_y = ny;
    mouse_buttons = (uint32_t)(flags & 0x07);
    mouse_packets++;
}

int32_t orbis_mouse_x(void) {
    return mouse_x;
}

int32_t orbis_mouse_y(void) {
    return mouse_y;
}

uint32_t orbis_mouse_buttons(void) {
    return mouse_buttons;
}

int orbis_mouse_left(void) {
    return (mouse_buttons & 0x01) ? 1 : 0;
}

int orbis_mouse_right(void) {
    return (mouse_buttons & 0x02) ? 1 : 0;
}

uint64_t orbis_mouse_packets(void) {
    return mouse_packets;
}

int orbis_mouse_ready(void) {
    return mouse_ready;
}
