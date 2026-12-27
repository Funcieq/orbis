#include "keyboard.h"
#include "console.h"

#define KBD_DATA_PORT 0x60
#define KBD_BUF_SIZE  128
#define LINE_BUF_SIZE 128

static inline uint8_t kbd_inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static int shift_held = 0;
static volatile uint8_t kbd_buf[KBD_BUF_SIZE];
static volatile uint32_t kbd_head = 0;
static volatile uint32_t kbd_tail = 0;
static char line_buf[LINE_BUF_SIZE];

static const char scancode_lower[128] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=','\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0,'a','s','d','f','g','h','j','k','l',';','\'','`',
    0,'\\','z','x','c','v','b','n','m',',','.','/',0,
    '*',0,' ',
};

static const char scancode_upper[128] = {
    0, 27, '!','@','#','$','%','^','&','*','(',')','_','+','\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n',
    0,'A','S','D','F','G','H','J','K','L',':','"','~',
    0,'|','Z','X','C','V','B','N','M','<','>','?',0,
    '*',0,' ',
};

void orbis_kbd_handle_irq(void) {
    uint8_t sc = kbd_inb(KBD_DATA_PORT);

    /* Left/right shift press & release */
    if (sc == 0x2A || sc == 0x36) {
        shift_held = 1;
        return;
    }
    if (sc == 0xAA || sc == 0xB6) {
        shift_held = 0;
        return;
    }
    /* Ignore key release events */
    if (sc & 0x80) {
        return;
    }

    char ch = shift_held ? scancode_upper[sc] : scancode_lower[sc];
    if (ch != 0) {
        uint32_t next = (kbd_head + 1) % KBD_BUF_SIZE;
        if (next != kbd_tail) {
            kbd_buf[kbd_head] = (uint8_t)ch;
            kbd_head = next;
        }
    }
}

uint8_t orbis_kbd_read_key(void) {
    while (kbd_head == kbd_tail) {
        __asm__ volatile ("hlt");
    }
    uint8_t ch = kbd_buf[kbd_tail];
    kbd_tail = (kbd_tail + 1) % KBD_BUF_SIZE;
    return ch;
}

const char *orbis_kbd_read_line(void) {
    uint32_t len = 0;
    for (;;) {
        uint8_t ch = orbis_kbd_read_key();
        if (ch == '\n' || ch == '\r') {
            orbis_console_putc('\n');
            line_buf[len] = '\0';
            return line_buf;
        }
        if (ch == '\b') {
            if (len > 0) {
                len--;
                orbis_console_putc('\b');
            }
            continue;
        }
        if (ch >= 0x20 && ch <= 0x7E && len < LINE_BUF_SIZE - 1) {
            line_buf[len++] = (char)ch;
            orbis_console_putc((char)ch);
        }
    }
}
