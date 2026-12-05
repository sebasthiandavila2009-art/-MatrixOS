; MatrixOS interrupt entry stubs + switching into apps
;
; Every CPU exception (0-31), hardware IRQ (32-47) and the app system
; call (48 = int 0x30) enters through a tiny stub that pushes a uniform
; frame (struct interrupt_frame) and calls interrupt_dispatch() in idt.c.

BITS 32

section .text

extern interrupt_dispatch
extern idt_descriptor
global idt_load
global isr_stub_table
global app_enter
global app_leave

KERNEL_DS equ 0x10
USER_DS   equ 0x1B
USER_CS   equ 0x2B

; struct interrupt_frame offsets
F_ES      equ 0
F_DS      equ 4
F_EDI     equ 8
F_ESI     equ 12
F_EBP     equ 16
F_EBX     equ 24
F_EDX     equ 28
F_ECX     equ 32
F_EAX     equ 36
F_EIP     equ 48
F_EFLAGS  equ 56
F_USERESP equ 60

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
%rep 27                 ; 22..48 (rest of the exceptions, 16 IRQs, syscall)
ISR_NOERR i
%assign i i+1
%endrep

isr_common:
    pusha
    push ds
    push es
    mov ax, KERNEL_DS   ; an app may have left its own segments loaded
    mov ds, ax
    mov es, ax
    cld
    push esp            ; struct interrupt_frame *
    call interrupt_dispatch
    add esp, 4
    pop es
    pop ds
    popa
    add esp, 8          ; drop interrupt number + error code
    iret

; lidt with an absolute address (keeps the encoding simple).
idt_load:
    lidt [idt_descriptor]
    ret

; ----------------------------------------------------------------------
; void app_enter(struct interrupt_frame *f, struct kernel_context *k)
;
; Saves where the kernel is (like setjmp) and jumps into the app at
; ring 3 with the registers from *f. "Returns" when the kernel later
; calls app_leave(k, value) - from a system call that has to wait, a
; crash, or a timeout - with value in EAX.
; ----------------------------------------------------------------------
app_enter:
    mov eax, [esp + 4]          ; frame
    mov edx, [esp + 8]          ; kernel context

    mov [edx + 0], ebx
    mov [edx + 4], esi
    mov [edx + 8], edi
    mov [edx + 12], ebp
    lea ecx, [esp + 4]          ; stack as it will be after we "return"
    mov [edx + 16], ecx
    mov ecx, [esp]              ; return address
    mov [edx + 20], ecx

    ; iret frame for the jump to ring 3
    push dword USER_DS                  ; ss
    push dword [eax + F_USERESP]        ; esp
    push dword [eax + F_EFLAGS]         ; eflags
    push dword USER_CS                  ; cs
    push dword [eax + F_EIP]            ; eip

    mov cx, USER_DS
    mov ds, cx
    mov es, cx
    mov fs, cx
    mov gs, cx

    mov ebx, [eax + F_EBX]
    mov ecx, [eax + F_ECX]
    mov edx, [eax + F_EDX]
    mov esi, [eax + F_ESI]
    mov edi, [eax + F_EDI]
    mov ebp, [eax + F_EBP]
    mov eax, [eax + F_EAX]
    iret

; void app_leave(struct kernel_context *k, int value)  - never returns
app_leave:
    mov edx, [esp + 4]
    mov eax, [esp + 8]
    mov ebx, [edx + 0]
    mov esi, [edx + 4]
    mov edi, [edx + 8]
    mov ebp, [edx + 12]
    mov esp, [edx + 16]
    jmp [edx + 20]

section .rodata

isr_stub_table:
%assign i 0
%rep 49
    dd isr_ %+ i
%assign i i+1
%endrep
