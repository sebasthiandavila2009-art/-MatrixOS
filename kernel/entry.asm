; MatrixOS Kernel Entry
; Version 0.6 - Zero BSS before C runs

BITS 32

section .text.entry

global _start
extern kernel_main
extern __bss_start
extern __bss_end

_start:
    mov esp, 0x90000
    cld

    ; C expects uninitialised globals to be 0. Nothing else clears
    ; this memory, so do it here before any C code runs.
    mov edi, __bss_start
    mov ecx, __bss_end
    sub ecx, edi
    shr ecx, 2
    xor eax, eax
    rep stosd

    call kernel_main

.hang:
    cli
    hlt
    jmp .hang
