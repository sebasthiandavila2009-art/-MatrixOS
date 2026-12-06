; MatrixOS BIOS bridge
;
; On a real PC booted from a USB stick there's no IDE disk to talk to:
; the stick is only reachable through the BIOS (INT 13h), which only runs
; in 16-bit real mode. This little piece of code is copied to 0x6000 at
; start-up. The kernel calls it with interrupts off; it steps down to real
; mode, puts the interrupt controller and timer back the way the BIOS
; expects them, makes one INT 13h call, and comes back up to 32-bit
; protected mode with paging, exactly as before.
;
; Shared block at 0x6800 (struct bios_regs in drivers/ata.c):
;   +0  ax   +2 bx   +4 cx   +6 dx   +8 si   +10 di   +12 es
;   +14 flags (out)
;   +16 pic1 mask, +17 pic2 mask (the BIOS's, used during the call)
;   +18 kernel timer divisor (to put back afterwards)
;   +20 kernel pic1 mask, +21 kernel pic2 mask
; Disk address packets and the data itself go below (0x1000..0x5FFF).

BITS 32
ORG 0x6000

REGS        equ 0x6800
R_AX        equ REGS + 0
R_BX        equ REGS + 2
R_CX        equ REGS + 4
R_DX        equ REGS + 6
R_SI        equ REGS + 8
R_DI        equ REGS + 10
R_ES        equ REGS + 12
R_FLAGS     equ REGS + 14
R_BIOS_PIC1 equ REGS + 16
R_BIOS_PIC2 equ REGS + 17
R_DIVISOR   equ REGS + 18
R_PIC1      equ REGS + 20
R_PIC2      equ REGS + 21

CODE16      equ 0x30            ; GDT: 16-bit code, base 0, 64KB
DATA16      equ 0x38            ; GDT: 16-bit data, base 0, 64KB
CODE32      equ 0x08
DATA32      equ 0x10

entry:
    pushad
    pushfd
    cli
    mov [save_esp], esp
    sidt [save_idt]
    mov eax, cr0
    mov [save_cr0], eax

    ; Paging off (everything is identity-mapped, so this code doesn't move).
    and eax, 0x7FFFFFFF
    mov cr0, eax

    jmp CODE16:pm16

BITS 16
pm16:
    mov ax, DATA16
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    mov eax, cr0
    and eax, 0xFFFFFFFE         ; protection off: real mode
    mov cr0, eax
    jmp 0x0000:real

real:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov sp, 0x7BF0
    lidt [real_idt]

    ; The interrupt controllers back to the BIOS's numbering (8 and 0x70).
    mov al, 0x11
    out 0x20, al
    out 0xA0, al
    mov al, 0x08
    out 0x21, al
    mov al, 0x70
    out 0xA1, al
    mov al, 0x04
    out 0x21, al
    mov al, 0x02
    out 0xA1, al
    mov al, 0x01
    out 0x21, al
    out 0xA1, al
    mov al, [R_BIOS_PIC1]
    out 0x21, al
    mov al, [R_BIOS_PIC2]
    out 0xA1, al

    ; The timer at the BIOS's 18.2 times a second.
    mov al, 0x36
    out 0x43, al
    xor al, al
    out 0x40, al
    out 0x40, al

    ; The call.
    mov ax, [R_ES]
    mov es, ax
    mov ax, [R_AX]
    mov bx, [R_BX]
    mov cx, [R_CX]
    mov dx, [R_DX]
    mov si, [R_SI]
    mov di, [R_DI]
    sti
    int 0x13
    cli
    pushf
    push ax
    xor ax, ax
    mov ds, ax
    pop ax
    mov [R_AX], ax
    mov [R_BX], bx
    mov [R_CX], cx
    mov [R_DX], dx
    pop ax
    mov [R_FLAGS], ax
    xor ax, ax
    mov es, ax

    ; Timer and interrupt controllers back to how MatrixOS has them.
    mov al, 0x36
    out 0x43, al
    mov ax, [R_DIVISOR]
    out 0x40, al
    mov al, ah
    out 0x40, al

    mov al, 0x11
    out 0x20, al
    out 0xA0, al
    mov al, 0x20
    out 0x21, al
    mov al, 0x28
    out 0xA1, al
    mov al, 0x04
    out 0x21, al
    mov al, 0x02
    out 0xA1, al
    mov al, 0x01
    out 0x21, al
    out 0xA1, al
    mov al, [R_PIC1]
    out 0x21, al
    mov al, [R_PIC2]
    out 0xA1, al

    ; Back up to 32-bit protected mode (the GDT is still loaded).
    mov eax, [save_cr0]
    and eax, 0x7FFFFFFF
    or eax, 1
    mov cr0, eax
    jmp dword CODE32:pm32

BITS 32
pm32:
    mov ax, DATA32
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, [save_esp]
    mov eax, [save_cr0]
    mov cr0, eax                ; paging on again
    lidt [save_idt]
    popfd
    popad
    ret

align 4
save_esp:   dd 0
save_cr0:   dd 0
save_idt:   dw 0
            dd 0
real_idt:   dw 0x3FF
            dd 0
