; MatrixOS interrupt entry stubs
;
; Every CPU exception (0-31) and hardware IRQ (32-47, after the PIC is
; remapped) enters through a tiny stub that pushes a uniform frame and
; calls interrupt_dispatch() in idt.c.

BITS 32

section .text

extern interrupt_dispatch
extern idt_descriptor
global idt_load
global isr_stub_table

; Exceptions that push their own error code.
%macro ISR_ERR 1
isr_%1:
    push dword %1
    jmp isr_common
%endmacro

; Everything else: push a fake 0 error code so the frame is the same.
%macro ISR_NOERR 1
isr_%1:
    push dword 0
    push dword %1
    jmp isr_common
%endmacro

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
%assign i 22
%rep 26                 ; 22..47 (rest of the exceptions + 16 IRQs)
ISR_NOERR i
%assign i i+1
%endrep

isr_common:
    pusha
    cld
    push esp            ; struct interrupt_frame *
    call interrupt_dispatch
    add esp, 4
    popa
    add esp, 8          ; drop interrupt number + error code
    iret

; lidt with an absolute address (keeps the encoding simple).
idt_load:
    lidt [idt_descriptor]
    ret

section .rodata

isr_stub_table:
%assign i 0
%rep 48
    dd isr_ %+ i
%assign i i+1
%endrep
