#include "interrupts.h"
#include "console.h"
#include "fb.h"
#include "io.h"
#include "keyboard.h"

#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1
#define PIC_EOI   0x20

#define PIT_CMD   0x43
#define PIT_CH0   0x40
#define PIT_HZ    100

static inline void port_outb(uint16_t port, uint8_t val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static volatile uint64_t pit_ticks = 0;

struct gdt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t flags;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t reserved;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

extern void orbis_load_gdt(const struct gdt_ptr *ptr);
extern void orbis_load_idt(const struct idt_ptr *ptr);
extern uint64_t orbis_read_cr2(void);
extern void *isr_stub_table[34];

/* Minimal 64-bit kernel GDT: null, code (0x08), data (0x10). */
static uint64_t gdt[3] __attribute__((aligned(16))) = {
    0x0000000000000000ULL,
    0x00AF9A000000FFFFULL,
    0x00CF92000000FFFFULL,
};

static struct idt_entry idt[256] __attribute__((aligned(16)));

static const char *const exception_names[32] = {
    "Divide-by-Zero (#DE)",
    "Debug (#DB)",
    "Non-Maskable Interrupt (#NMI)",
    "Breakpoint (#BP)",
    "Overflow (#OF)",
    "Bound Range Exceeded (#BR)",
    "Invalid Opcode (#UD)",
    "Device Not Available (#NM)",
    "Double Fault (#DF)",
    "Coprocessor Segment Overrun",
    "Invalid TSS (#TS)",
    "Segment Not Present (#NP)",
    "Stack-Segment Fault (#SS)",
    "General Protection Fault (#GP)",
    "Page Fault (#PF)",
    "Reserved (15)",
    "x87 Floating-Point (#MF)",
    "Alignment Check (#AC)",
    "Machine Check (#MC)",
    "SIMD Floating-Point (#XM)",
    "Virtualization (#VE)",
    "Control Protection (#CP)",
    "Reserved (22)",
    "Reserved (23)",
    "Reserved (24)",
    "Reserved (25)",
    "Reserved (26)",
    "Reserved (27)",
    "Hypervisor Injection (#HV)",
    "VMM Communication (#VC)",
    "Security Exception (#SX)",
    "Reserved (31)",
};

static void idt_set_gate(uint8_t vec, uint64_t handler, uint8_t flags) {
    idt[vec].offset_low  = (uint16_t)(handler & 0xFFFF);
    idt[vec].selector    = 0x08;
    idt[vec].ist         = 0;
    idt[vec].flags       = flags;
    idt[vec].offset_mid  = (uint16_t)((handler >> 16) & 0xFFFF);
    idt[vec].offset_high = (uint32_t)((handler >> 32) & 0xFFFFFFFF);
    idt[vec].reserved    = 0;
}

static void pic_remap(void) {
    port_outb(PIC1_CMD, 0x11);
    port_outb(PIC2_CMD, 0x11);
    port_outb(PIC1_DATA, 0x20); /* Master IRQs 0..7 -> vectors 32..39 */
    port_outb(PIC2_DATA, 0x28); /* Slave IRQs 8..15 -> vectors 40..47 */
    port_outb(PIC1_DATA, 0x04);
    port_outb(PIC2_DATA, 0x02);
    port_outb(PIC1_DATA, 0x01);
    port_outb(PIC2_DATA, 0x01);
    /* Unmask only IRQ0 (PIT timer) and IRQ1 (PS/2 keyboard). */
    port_outb(PIC1_DATA, 0xFC);
    port_outb(PIC2_DATA, 0xFF);
}

static void pit_init(uint32_t hz) {
    uint32_t divisor = 1193182u / hz;
    port_outb(PIT_CMD, 0x36); /* Channel 0, lobyte/hibyte, rate generator */
    port_outb(PIT_CH0, (uint8_t)(divisor & 0xFF));
    port_outb(PIT_CH0, (uint8_t)((divisor >> 8) & 0xFF));
}

static void pic_send_eoi(uint8_t irq) {
    if (irq >= 8) {
        port_outb(PIC2_CMD, PIC_EOI);
    }
    port_outb(PIC1_CMD, PIC_EOI);
}

uint64_t orbis_timer_ticks(void) {
    return pit_ticks;
}

uint64_t orbis_timer_uptime_ms(void) {
    return pit_ticks * (1000ULL / PIT_HZ);
}

void orbis_timer_sleep_ms(uint64_t ms) {
    uint64_t step = 1000ULL / PIT_HZ;
    uint64_t ticks_needed = (ms + step - 1) / step;
    uint64_t target = pit_ticks + ticks_needed;
    while (pit_ticks < target) {
        __asm__ volatile ("hlt");
    }
}

void orbis_interrupts_init(void) {
    struct gdt_ptr gdtr = {
        .limit = (uint16_t)(sizeof(gdt) - 1),
        .base = (uint64_t)&gdt[0],
    };
    orbis_load_gdt(&gdtr);

    pic_remap();
    pit_init(PIT_HZ);

    for (uint8_t i = 0; i < 34; i++) {
        idt_set_gate(i, (uint64_t)isr_stub_table[i], 0x8E);
    }

    struct idt_ptr idtr = {
        .limit = (uint16_t)(sizeof(idt) - 1),
        .base = (uint64_t)&idt[0],
    };
    orbis_load_idt(&idtr);
}

static void print_reg(const char *name, uint64_t val) {
    orbis_serial_write(name);
    orbis_serial_write_hex64(val);
    orbis_serial_write("\n");

    orbis_console_print(name);
    orbis_console_print_hex64(val);
    orbis_console_putc('\n');
}

void orbis_isr_dispatch(InterruptFrame *frame) {
    if (frame->vector == 32) {
        pit_ticks++;
        pic_send_eoi(0);
        return;
    }
    if (frame->vector == 33) {
        orbis_kbd_handle_irq();
        pic_send_eoi(1);
        return;
    }

    const char *name = (frame->vector < 32) ? exception_names[frame->vector] : "Unknown Exception";

    orbis_serial_write("\n=== ORBIS KERNEL PANIC ===\n");
    orbis_serial_write("Exception: ");
    orbis_serial_write(name);
    orbis_serial_write("\n");

    orbis_console_set_color(0xFFFFFF, 0x7F1D1D);
    orbis_console_clear();
    orbis_fb_fill_rect(0, 0, (uint32_t)orbis_fb_width(), 8, 0xEF4444);
    orbis_console_println("=== ORBIS KERNEL PANIC ===");
    orbis_console_print("Exception: ");
    orbis_console_println(name);
    orbis_console_println("");

    print_reg("Vector: ", frame->vector);
    print_reg("Error : ", frame->error_code);
    print_reg("RIP   : ", frame->rip);
    print_reg("CS    : ", frame->cs);
    print_reg("RFLAGS: ", frame->rflags);
    print_reg("RSP   : ", frame->rsp);
    if (frame->vector == 14) {
        print_reg("CR2   : ", orbis_read_cr2());
    }

    orbis_halt();
}
