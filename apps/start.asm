; MatrixOS app start code: runs main(), then tells the kernel we're done.
BITS 32
section .text.start
global _start
extern main

_start:
    call main
    mov eax, 0          ; SYS_EXIT
    int 0x30
.hang:
    jmp .hang
