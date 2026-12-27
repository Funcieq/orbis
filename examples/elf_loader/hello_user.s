.section .text
.globl _start
_start:
    /* SYS_WRITE(msg) via int 0x80 */
    leaq msg(%rip), %rdi
    movl $1, %eax
    int $0x80

    /* SYS_EXIT(0) via int 0x80 */
    xorl %edi, %edi
    movl $2, %eax
    int $0x80

1:  jmp 1b

.section .rodata
msg:
    .asciz "ELF64 USER OK (loaded via orbis_elf_load)\n"

.section .note.GNU-stack,"",@progbits
