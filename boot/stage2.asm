; MatrixOS Stage 2
; Version 1.0
;
; Loaded by the boot sector to physical 0x10000 and started in 16-bit
; real mode (CS = 0x1000). With room to spare it does everything that
; needs the BIOS before MatrixOS switches to 32-bit mode for good:
;
;   1. Turns on the A20 line (memory above 1MB).
;   2. Asks the BIOS for the memory map (E820)      -> BOOT_INFO
;   3. Finds and sets a VESA graphics mode, best first:
;        1280x720, 1024x768, 800x600, each in 32-bit colour before 24-bit
;      and records the framebuffer details           -> VIDEO_INFO
;   4. Enters 32-bit protected mode and jumps to the kernel, which
;      starts right after this stage at KERNEL_ADDRESS.

BITS 16
ORG 0

STAGE2_BASE     equ 0x10000
STAGE2_SIZE     equ 2048                  ; 4 sectors; kernel follows
KERNEL_ADDRESS  equ STAGE2_BASE + STAGE2_SIZE
STACK_TOP       equ 0x7C00                ; the kernel moves to its own stack

BOOT_INFO       equ 0x8000                ; E820 map (see kernel/memory.c)
E820_MAX        equ 32
VIDEO_INFO      equ 0x8400                ; see drivers/graphics.c
VBE_INFO        equ 0x9000                ; 512-byte VBE controller info
MODE_INFO       equ 0x9200                ; 256-byte VBE mode info

start:
    cli
    mov ax, cs
    mov ds, ax                            ; our variables: DS = 0x1000
    xor ax, ax
    mov ss, ax
    mov sp, 0x7C00
    sti

    mov [boot_drive], dl

    ; Tell the kernel which drive this is (for booting from a USB stick).
    push es
    xor ax, ax
    mov es, ax
    mov word [es:0x83F0], 0x4442          ; 'BD'
    mov [es:0x83F2], dl
    pop es

    ; ========================================
    ; 1. A20
    ; ========================================

    mov ax, 0x2401
    int 0x15

    in al, 0x92
    test al, 2
    jnz .a20_done
    or al, 2
    and al, 0xFE                          ; bit 0 would reset the PC
    out 0x92, al
.a20_done:

    ; ========================================
    ; 2. Memory map (INT 15h, E820) at 0000:BOOT_INFO
    ;    +0 entry count (word), +4 entries of 24 bytes
    ; ========================================

    xor ax, ax
    mov es, ax
    mov [es:BOOT_INFO], ax
    mov di, BOOT_INFO + 4
    xor ebx, ebx

.e820_next:
    mov eax, 0xE820
    mov edx, 0x534D4150                   ; 'SMAP'
    mov ecx, 24
    mov dword [es:di + 20], 1             ; default attr if BIOS returns 20 bytes
    int 0x15
    jc .e820_done
    cmp eax, 0x534D4150
    jne .e820_done
    add di, 24
    inc word [es:BOOT_INFO]
    cmp word [es:BOOT_INFO], E820_MAX
    jae .e820_done
    test ebx, ebx
    jnz .e820_next
.e820_done:

    ; ========================================
    ; 3. VESA graphics
    ; ========================================

    xor ax, ax
    mov es, ax
    mov dword [es:VBE_INFO], 'VBE2'       ; ask for VBE 2.0+ information
    mov di, VBE_INFO
    mov ax, 0x4F00
    int 0x10
    cmp ax, 0x004F
    jne no_vesa

    mov si, wanted_modes                  ; try each resolution in order

.next_wanted:
    mov ax, [si]
    test ax, ax
    jz no_vesa                            ; none of them available
    mov [want_width], ax
    mov ax, [si + 2]
    mov [want_height], ax
    mov ax, [si + 4]
    mov [want_bpp], ax
    add si, 6

    ; Walk the BIOS's list of modes (far pointer at VBE_INFO + 14).
    xor ax, ax
    mov es, ax
    mov ax, [es:VBE_INFO + 16]
    mov fs, ax
    mov bx, [es:VBE_INFO + 14]

.next_mode:
    mov cx, [fs:bx]
    cmp cx, 0xFFFF
    je .next_wanted
    add bx, 2

    push bx
    xor ax, ax
    mov es, ax
    mov di, MODE_INFO
    mov ax, 0x4F01                        ; get mode info for mode CX
    int 0x10
    pop bx
    cmp ax, 0x004F
    jne .next_mode

    mov ax, [es:MODE_INFO]                ; attributes: supported + linear fb
    and ax, 0x0081
    cmp ax, 0x0081
    jne .next_mode
    cmp byte [es:MODE_INFO + 0x1B], 6     ; memory model: direct colour
    jne .next_mode
    mov ax, [es:MODE_INFO + 0x12]
    cmp ax, [want_width]
    jne .next_mode
    mov ax, [es:MODE_INFO + 0x14]
    cmp ax, [want_height]
    jne .next_mode
    mov al, [es:MODE_INFO + 0x19]
    cmp al, [want_bpp]
    jne .next_mode

    mov [mode_number], cx

    ; Record the details for the kernel before switching.
    mov dword [es:VIDEO_INFO], 'MXVB'
    mov eax, [es:MODE_INFO + 0x28]        ; physical framebuffer address
    mov [es:VIDEO_INFO + 4], eax
    mov ax, [es:MODE_INFO + 0x12]
    mov [es:VIDEO_INFO + 8], ax           ; width
    mov ax, [es:MODE_INFO + 0x14]
    mov [es:VIDEO_INFO + 10], ax          ; height
    mov ax, [es:MODE_INFO + 0x10]
    mov [es:VIDEO_INFO + 12], ax          ; bytes per line
    mov al, [es:MODE_INFO + 0x19]
    mov [es:VIDEO_INFO + 14], al          ; bits per pixel
    mov al, [boot_drive]
    mov [es:VIDEO_INFO + 15], al

    mov [list_pointer], bx                ; BX is needed for the call
    mov ax, 0x4F02                        ; set mode, linear framebuffer
    mov bx, [mode_number]
    or bx, 0x4000
    int 0x10
    mov bx, [list_pointer]
    cmp ax, 0x004F
    jne .next_mode

    jmp enter_protected_mode

no_vesa:
    mov si, msg_no_vesa
.print:
    lodsb
    test al, al
    jz .hang
    mov ah, 0x0E
    xor bh, bh
    int 0x10
    jmp .print
.hang:
    cli
    hlt
    jmp .hang

    ; ========================================
    ; 4. 32-bit protected mode
    ; ========================================

enter_protected_mode:
    cli
    lgdt [gdt_descriptor]

    mov eax, cr0
    or eax, 1
    mov cr0, eax

    jmp dword CODE_SELECTOR:(protected_mode + STAGE2_BASE)

BITS 32

protected_mode:
    mov ax, DATA_SELECTOR
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, STACK_TOP
    cld

    mov eax, KERNEL_ADDRESS
    jmp eax

BITS 16

; ========================================
; GDT - flat 4GB code and data segments
; ========================================

align 8
gdt_start:
    dq 0                                  ; null descriptor

    dw 0xFFFF, 0x0000                     ; code: base 0, limit 4GB, ring 0
    db 0x00, 10011010b, 11001111b, 0x00

    dw 0xFFFF, 0x0000                     ; data: base 0, limit 4GB, ring 0
    db 0x00, 10010010b, 11001111b, 0x00
gdt_end:

gdt_descriptor:
    dw gdt_end - gdt_start - 1
    dd gdt_start + STAGE2_BASE            ; linear address

CODE_SELECTOR equ 0x08
DATA_SELECTOR equ 0x10

; ========================================
; Data
; ========================================

wanted_modes:                             ; width, height, bits per pixel
    dw 1280, 720, 32
    dw 1280, 720, 24
    dw 1024, 768, 32
    dw 1024, 768, 24
    dw 800, 600, 32
    dw 800, 600, 24
    dw 0

want_width      dw 0
want_height     dw 0
want_bpp        dw 0
mode_number     dw 0
list_pointer    dw 0
boot_drive      db 0

msg_no_vesa     db 'MatrixOS needs a VESA 2.0 graphics card.', 13, 10, 0

times STAGE2_SIZE - ($ - $$) db 0
