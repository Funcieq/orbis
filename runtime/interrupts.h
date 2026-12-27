#ifndef ORBIS_INTERRUPTS_H
#define ORBIS_INTERRUPTS_H

#include <stdint.h>

typedef struct InterruptFrame {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector;
    uint64_t error_code;
    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;
    uint64_t rsp;
    uint64_t ss;
} __attribute__((packed)) InterruptFrame;

void orbis_interrupts_init(void);
void orbis_isr_dispatch(InterruptFrame *frame);
void orbis_test_div0(void);
uint64_t orbis_timer_ticks(void);
uint64_t orbis_timer_uptime_ms(void);
void orbis_timer_sleep_ms(uint64_t ms);
void orbis_usermode_demo(void);

#endif /* ORBIS_INTERRUPTS_H */
