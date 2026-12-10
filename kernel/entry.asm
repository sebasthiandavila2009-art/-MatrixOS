; MatrixOS Kernel Entry
; Version 0.8 - Loaded at 1MB; a header tells stage 2 the kernel's size

BITS 32

section .text.entry

global _start
extern kernel_main
extern __bss_start
extern __bss_end
extern __image_size

_start:
    jmp short start32
    nop
    nop
    ; The header stage 2 reads (bytes 4..11 of the kernel).
    db 'MXKN'
    dd __image_size

start32:
    mov esp, 0x7C00             ; a temporary stack below the boot sector
    cld

    ; Variables live above 1MB: make sure the A20 line is on ("fast A20").
    ; Stage 2 already did this; it doesn't hurt to be sure.
    in al, 0x92
    or al, 2
    and al, 0xFE
    out 0x92, al

    ; C expects uninitialised globals to be 0. Nothing else clears
    ; this memory, so do it here before any C code runs.
    mov edi, __bss_start
    mov ecx, __bss_end
    sub ecx, edi
    shr ecx, 2
    xor eax, eax
    rep stosd

    ; The real kernel stack lives with the variables, after the kernel.
    mov esp, kernel_stack_top
    call kernel_main

.hang:
    cli
    hlt
    jmp .hang

section .bss
align 16
kernel_stack:
    resb 65536
kernel_stack_top:
