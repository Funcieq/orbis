#include "interrupts.h"
#include "console.h"
#include "fb.h"
#include "io.h"
#include "keyboard.h"
#include "mouse.h"
#include "pmm.h"
#include "sched.h"
#include "vmm.h"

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
static OrbisSyscallHandler custom_syscall_handler = 0;

void orbis_set_syscall_handler(OrbisSyscallHandler handler) {
    custom_syscall_handler = handler;
}

void orbis_print_cstr(uint64_t ptr) {
    if (!ptr) {
        return;
    }
    const char *s = (const char *)ptr;
    orbis_serial_write(s);
    orbis_console_print(s);
}

__attribute__((weak)) uint64_t orbis_user_syscall_handler(
    uint64_t num, uint64_t a1, uint64_t a2,
    uint64_t a3, uint64_t a4, uint64_t a5
) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    switch (num) {
    case 1: /* Default demo SYS_WRITE(const char *msg) */
        orbis_print_cstr(a1);
        return 0;
    case 2: /* Default demo SYS_EXIT(int code) */
        orbis_usermode_return((int)a1);
        return 0;
    default:
        return (uint64_t)-1;
    }
}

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

struct tss64 {
    uint32_t reserved0;
    uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iopb_offset;
} __attribute__((packed));

extern void orbis_load_gdt(const struct gdt_ptr *ptr);
extern void orbis_load_idt(const struct idt_ptr *ptr);
extern void orbis_load_tss(uint16_t selector);
extern int orbis_enter_usermode(uint64_t entry_rip, uint64_t user_rsp);
extern void orbis_usermode_return(int code);
extern uint64_t orbis_read_cr2(void);
extern void isr_stub_44(void);
extern void isr_stub_128(void);
extern void *isr_stub_table[34];

/* GDT: null, kcode(0x08), kdata(0x10), udata(0x18|3=0x1B), ucode(0x20|3=0x23), TSS(0x28..0x37). */
static uint64_t gdt[7] __attribute__((aligned(16))) = {
    0x0000000000000000ULL,
    0x00AF9A000000FFFFULL,
    0x00CF92000000FFFFULL,
    0x00CFF2000000FFFFULL,
    0x00AFFA000000FFFFULL,
    0x0000000000000000ULL,
    0x0000000000000000ULL,
};

static struct tss64 kernel_tss __attribute__((aligned(16)));
static uint8_t tss_rsp0_stack[16384] __attribute__((aligned(16)));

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
    /* Unmask IRQ0 (PIT), IRQ1 (keyboard), IRQ2 (cascade), and IRQ12 (PS/2 mouse). */
    port_outb(PIC1_DATA, 0xF8);
    port_outb(PIC2_DATA, 0xEF);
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

static void tss_install(void) {
    uint64_t base = (uint64_t)&kernel_tss;
    uint32_t limit = (uint32_t)(sizeof(kernel_tss) - 1);

    uint8_t *tp = (uint8_t *)&kernel_tss;
    for (uint64_t i = 0; i < sizeof(kernel_tss); i++) {
        tp[i] = 0;
    }
    kernel_tss.rsp0 = (uint64_t)(tss_rsp0_stack + sizeof(tss_rsp0_stack));
    kernel_tss.iopb_offset = (uint16_t)sizeof(kernel_tss);

    uint64_t low = 0;
    low |= (uint64_t)(limit & 0xFFFF);
    low |= (base & 0xFFFFFFULL) << 16;
    low |= 0x89ULL << 40; /* Present, 64-bit TSS available */
    low |= (uint64_t)((limit >> 16) & 0x0F) << 48;
    low |= ((base >> 24) & 0xFFULL) << 56;

    uint64_t high = (base >> 32) & 0xFFFFFFFFULL;
    gdt[5] = low;
    gdt[6] = high;
}

static void enable_sse(void) {
    /* SSE/SSE2 is architectural on x86_64; QBE may emit XMM moves when spilling regs. */
    uint64_t cr0, cr4;
    __asm__ volatile ("movq %%cr0, %0" : "=r"(cr0));
    cr0 &= ~(1ULL << 2); /* Clear EM */
    cr0 |= (1ULL << 1);  /* Set MP */
    __asm__ volatile ("movq %0, %%cr0" : : "r"(cr0));

    __asm__ volatile ("movq %%cr4, %0" : "=r"(cr4));
    cr4 |= (1ULL << 9);  /* Set OSFXSR */
    cr4 |= (1ULL << 10); /* Set OSXMMEXCPT */
    __asm__ volatile ("movq %0, %%cr4" : : "r"(cr4));
}

void orbis_interrupts_init(void) {
    enable_sse();
    tss_install();

    struct gdt_ptr gdtr = {
        .limit = (uint16_t)(sizeof(gdt) - 1),
        .base = (uint64_t)&gdt[0],
    };
    orbis_load_gdt(&gdtr);
    orbis_load_tss(0x28);

    pic_remap();
    pit_init(PIT_HZ);

    for (uint8_t i = 0; i < 34; i++) {
        idt_set_gate(i, (uint64_t)isr_stub_table[i], 0x8E);
    }
    /* Slave PIC IRQ12 (PS/2 mouse) -> vector 44. */
    idt_set_gate(44, (uint64_t)isr_stub_44, 0x8E);
    /* Syscall gate: vector 0x80 with DPL=3 so ring 3 code can invoke it. */
    idt_set_gate(0x80, (uint64_t)isr_stub_128, 0xEE);

    struct idt_ptr idtr = {
        .limit = (uint16_t)(sizeof(idt) - 1),
        .base = (uint64_t)&idt[0],
    };
    orbis_load_idt(&idtr);
}

void orbis_interrupts_init_ap(void) {
    enable_sse();
    struct gdt_ptr gdtr = {
        .limit = (uint16_t)(sizeof(gdt) - 1),
        .base = (uint64_t)&gdt[0],
    };
    orbis_load_gdt(&gdtr);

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
        if ((frame->cs & 3) == 0) {
            orbis_sched_tick();
        }
        return;
    }
    if (frame->vector == 33) {
        orbis_kbd_handle_irq();
        pic_send_eoi(1);
        return;
    }
    if (frame->vector == 44) {
        orbis_mouse_handle_irq();
        pic_send_eoi(12);
        return;
    }
    if (frame->vector == 0x80) {
        if (custom_syscall_handler) {
            frame->rax = custom_syscall_handler(
                frame->rax, frame->rdi, frame->rsi,
                frame->rdx, frame->r10, frame->r8
            );
            return;
        }
        frame->rax = orbis_user_syscall_handler(
            frame->rax, frame->rdi, frame->rsi,
            frame->rdx, frame->r10, frame->r8
        );
        return;
    }

    const char *name = (frame->vector < 32) ? exception_names[frame->vector] : "Unknown Exception";

    /* If a ring 3 user task faults, terminate it safely instead of panicking the kernel. */
    if ((frame->cs & 3) == 3) {
        orbis_serial_write("[RING3 FAULT] ");
        orbis_serial_write(name);
        orbis_serial_write(" at RIP ");
        orbis_serial_write_hex64(frame->rip);
        orbis_serial_write("\n");
        orbis_usermode_return(-1);
        return;
    }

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

/* Executes a tiny self-contained ring 3 payload that calls int 0x80 SYS_WRITE and SYS_EXIT. */
void orbis_usermode_demo(void) {
    const uint64_t user_code_va  = 0x0000000000400000ULL;
    const uint64_t user_stack_va = 0x0000000000800000ULL;

    uint64_t code_phys  = orbis_pmm_alloc_page();
    uint64_t stack_phys = orbis_pmm_alloc_page();
    if (!code_phys || !stack_phys) {
        orbis_serial_write("RING3 FAIL: out of memory\n");
        return;
    }

    if (!orbis_vmm_map(user_code_va, code_phys, ORBIS_VMM_USER | ORBIS_VMM_WRITE) ||
        !orbis_vmm_map(user_stack_va, stack_phys, ORBIS_VMM_USER | ORBIS_VMM_WRITE)) {
        orbis_serial_write("RING3 FAIL: vmm_map\n");
        return;
    }

    /*
     * Ring 3 x86_64 machine code:
     *   lea rdi, [rip + msg]   ; 48 8D 3D 0E 00 00 00
     *   mov eax, 1             ; B8 01 00 00 00  (SYS_WRITE)
     *   int 0x80               ; CD 80
     *   mov eax, 2             ; B8 02 00 00 00  (SYS_EXIT)
     *   xor edi, edi           ; 31 FF           (exit code 0)
     *   int 0x80               ; CD 80
     *   msg: "RING3 OK (int 0x80 syscall)\n\0"
     */
    static const uint8_t code_prefix[] = {
        0x48, 0x8D, 0x3D, 0x10, 0x00, 0x00, 0x00,
        0xB8, 0x01, 0x00, 0x00, 0x00,
        0xCD, 0x80,
        0xB8, 0x02, 0x00, 0x00, 0x00,
        0x31, 0xFF,
        0xCD, 0x80,
    };
    static const char msg[] = "RING3 OK (int 0x80 syscall)\n";

    uint8_t *dst = (uint8_t *)(code_phys + orbis_pmm_hhdm_offset());
    for (uint64_t i = 0; i < sizeof(code_prefix); i++) {
        dst[i] = code_prefix[i];
    }
    for (uint64_t i = 0; i < sizeof(msg); i++) {
        dst[sizeof(code_prefix) + i] = (uint8_t)msg[i];
    }

    int rc = orbis_enter_usermode(user_code_va, user_stack_va + 4096);
    if (rc != 0) {
        orbis_serial_write("RING3 FAIL: unexpected exit code\n");
    }

    orbis_vmm_unmap(user_code_va);
    orbis_vmm_unmap(user_stack_va);
    orbis_pmm_free_page(code_phys);
    orbis_pmm_free_page(stack_phys);
}
