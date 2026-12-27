.section .text

.macro ISR_NOERR vec
.globl isr_stub_\vec
isr_stub_\vec:
    pushq $0
    pushq $\vec
    jmp isr_common
.endm

.macro ISR_ERR vec
.globl isr_stub_\vec
isr_stub_\vec:
    pushq $\vec
    jmp isr_common
.endm

ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_ERR   21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_ERR   29
ISR_ERR   30
ISR_NOERR 31
ISR_NOERR 32
ISR_NOERR 33
ISR_NOERR 44
ISR_NOERR 128

isr_common:
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15

    movq %rsp, %rdi
    call orbis_isr_dispatch

    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    addq $16, %rsp
    iretq

.globl orbis_load_gdt
orbis_load_gdt:
    lgdt (%rdi)
    pushq $0x08
    leaq .reload_cs(%rip), %rax
    pushq %rax
    lretq
.reload_cs:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    ret

.globl orbis_load_idt
orbis_load_idt:
    lidt (%rdi)
    ret

.globl orbis_load_tss
orbis_load_tss:
    movw %di, %ax
    ltr %ax
    ret

/* int orbis_enter_usermode(uint64_t entry_rip, uint64_t user_rsp) */
.globl orbis_enter_usermode
orbis_enter_usermode:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15

    movq %rsp, orbis_um_saved_rsp(%rip)

    /* Build iretq frame for ring 3: SS, RSP, RFLAGS, CS, RIP */
    pushq $0x1B          /* User data selector (0x18 | 3) */
    pushq %rsi           /* User RSP */
    pushfq
    popq %rax
    orq $0x200, %rax     /* Ensure IF=1 in ring 3 */
    pushq %rax           /* RFLAGS */
    pushq $0x23          /* User code selector (0x20 | 3) */
    pushq %rdi           /* User RIP */

    movw $0x1B, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    iretq

.globl orbis_usermode_return
orbis_usermode_return:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movq orbis_um_saved_rsp(%rip), %rsp
    movl %edi, %eax
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    sti
    ret

.section .bss
.balign 8
orbis_um_saved_rsp:
    .quad 0
.section .text

.globl orbis_read_cr2
orbis_read_cr2:
    movq %cr2, %rax
    ret

.globl orbis_test_div0
orbis_test_div0:
    xorl %edx, %edx
    movl $1, %eax
    xorl %ecx, %ecx
    idivl %ecx
    ret

.section .rodata
.globl isr_stub_table
isr_stub_table:
    .quad isr_stub_0
    .quad isr_stub_1
    .quad isr_stub_2
    .quad isr_stub_3
    .quad isr_stub_4
    .quad isr_stub_5
    .quad isr_stub_6
    .quad isr_stub_7
    .quad isr_stub_8
    .quad isr_stub_9
    .quad isr_stub_10
    .quad isr_stub_11
    .quad isr_stub_12
    .quad isr_stub_13
    .quad isr_stub_14
    .quad isr_stub_15
    .quad isr_stub_16
    .quad isr_stub_17
    .quad isr_stub_18
    .quad isr_stub_19
    .quad isr_stub_20
    .quad isr_stub_21
    .quad isr_stub_22
    .quad isr_stub_23
    .quad isr_stub_24
    .quad isr_stub_25
    .quad isr_stub_26
    .quad isr_stub_27
    .quad isr_stub_28
    .quad isr_stub_29
    .quad isr_stub_30
    .quad isr_stub_31
    .quad isr_stub_32
    .quad isr_stub_33

.section .note.GNU-stack,"",@progbits
