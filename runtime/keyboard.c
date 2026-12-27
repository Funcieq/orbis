#include "keyboard.h"
#include "console.h"

#define KBD_DATA_PORT 0x60
#define KBD_BUF_SIZE  128
#define LINE_BUF_SIZE 128
#define HIST_MAX      16

#define KEY_UP   0x81
#define KEY_DOWN 0x82

static inline uint8_t kbd_inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static int shift_held = 0;
static int extended = 0;
static volatile uint8_t kbd_buf[KBD_BUF_SIZE];
static volatile uint32_t kbd_head = 0;
static volatile uint32_t kbd_tail = 0;

static char line_buf[LINE_BUF_SIZE];
static char history[HIST_MAX][LINE_BUF_SIZE];
static uint32_t hist_count = 0;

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

static void push_key(uint8_t key) {
    uint32_t next = (kbd_head + 1) % KBD_BUF_SIZE;
    if (next != kbd_tail) {
        kbd_buf[kbd_head] = key;
        kbd_head = next;
    }
}

void orbis_kbd_handle_irq(void) {
    uint8_t sc = kbd_inb(KBD_DATA_PORT);

    if (sc == 0xE0) {
        extended = 1;
        return;
    }
    if (extended) {
        extended = 0;
        if (sc == 0x48) {
            push_key(KEY_UP);
        } else if (sc == 0x50) {
            push_key(KEY_DOWN);
        }
        return;
    }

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
        push_key((uint8_t)ch);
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

static void copy_str(char *dst, const char *src, uint32_t max_len) {
    uint32_t i = 0;
    while (src[i] && i < max_len - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static uint32_t str_len(const char *s) {
    uint32_t n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static void replace_line(uint32_t *cur_len, const char *text) {
    while (*cur_len > 0) {
        (*cur_len)--;
        orbis_console_putc('\b');
    }
    copy_str(line_buf, text, LINE_BUF_SIZE);
    *cur_len = str_len(line_buf);
    orbis_console_print(line_buf);
}

const char *orbis_kbd_read_line(void) {
    uint32_t len = 0;
    uint32_t hist_pos = hist_count;
    line_buf[0] = '\0';

    orbis_console_show_cursor(1);
    for (;;) {
        uint8_t ch = orbis_kbd_read_key();
        if (ch == '\n' || ch == '\r') {
            orbis_console_show_cursor(0);
            orbis_console_putc('\n');
            line_buf[len] = '\0';
            if (len > 0) {
                if (hist_count < HIST_MAX) {
                    copy_str(history[hist_count++], line_buf, LINE_BUF_SIZE);
                } else {
                    for (uint32_t i = 1; i < HIST_MAX; i++) {
                        copy_str(history[i - 1], history[i], LINE_BUF_SIZE);
                    }
                    copy_str(history[HIST_MAX - 1], line_buf, LINE_BUF_SIZE);
                }
            }
            return line_buf;
        }
        if (ch == '\b') {
            if (len > 0) {
                len--;
                line_buf[len] = '\0';
                orbis_console_putc('\b');
            }
            continue;
        }
        if (ch == KEY_UP) {
            if (hist_pos > 0) {
                hist_pos--;
                replace_line(&len, history[hist_pos]);
            }
            continue;
        }
        if (ch == KEY_DOWN) {
            if (hist_pos < hist_count) {
                hist_pos++;
                if (hist_pos == hist_count) {
                    replace_line(&len, "");
                } else {
                    replace_line(&len, history[hist_pos]);
                }
            }
            continue;
        }
        if (ch >= 0x20 && ch <= 0x7E && len < LINE_BUF_SIZE - 1) {
            line_buf[len++] = (char)ch;
            line_buf[len] = '\0';
            orbis_console_putc((char)ch);
        }
    }
}
