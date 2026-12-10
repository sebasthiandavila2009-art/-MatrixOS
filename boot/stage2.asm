; MatrixOS Stage 2
; Version 2.0
;
; Loaded by the boot sector to physical 0x10000 and started in 16-bit
; real mode (CS = 0x1000). With room to spare it does everything that
; needs the BIOS before MatrixOS switches to 32-bit mode for good:
;
;   1. Turns on the A20 line (memory above 1MB).
;   2. Asks the BIOS for the memory map (E820)      -> BOOT_INFO
;   3. Loads the kernel (from sector 5) to 1MB: 32KB at a time into low
;      memory, each piece copied up by the BIOS (INT 15h AH=87). The
;      kernel's first sector says how big it is ('MXKN' + size).
;   4. Finds and sets a VESA graphics mode, best first:
;        1280x720, 1024x768, 800x600, each in 32-bit colour before 24-bit
;      and records the framebuffer details           -> VIDEO_INFO
;   5. Enters 32-bit protected mode and jumps to the kernel at 1MB.

BITS 16
ORG 0

STAGE2_BASE     equ 0x10000
STAGE2_SIZE     equ 2048                  ; 4 sectors; kernel follows on disk
KERNEL_SECTOR   equ 5                     ; boot sector + stage 2 come first
KERNEL_ADDRESS  equ 0x100000              ; 1MB
BUFFER_SEGMENT  equ 0x2000                ; 0x20000: where pieces are read
CHUNK           equ 64                    ; sectors per piece (32KB)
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
    ; 3. The kernel, to 1MB
    ; ========================================

    call load_kernel

    ; ========================================
    ; 4. VESA graphics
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
    ; 5. 32-bit protected mode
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

;
; ----------------------------------------
; Loading the kernel
; ----------------------------------------

load_kernel:
    ; The drive's shape, for BIOSes without LBA reads (CHS fallback).
    mov ah, 0x08
    mov dl, [boot_drive]
    push es
    xor di, di
    mov es, di
    int 0x13
    pop es
    jc .shape_known
    and cx, 0x3F
    jz .shape_known
    mov [sectors_per_track], cx
    movzx ax, dh
    inc ax
    mov [head_count], ax
.shape_known:

    ; The kernel's first sector: 'MXKN' and its size at bytes 4..11.
    mov dword [lba], KERNEL_SECTOR
    mov word [count], 1
    call read_piece
    jc disk_error

    push es
    mov ax, BUFFER_SEGMENT
    mov es, ax
    cmp dword [es:4], 'MXKN'
    jne .bad
    mov eax, [es:8]
    pop es

    add eax, 511
    shr eax, 9
    mov [sectors_left], eax
    mov dword [destination], KERNEL_ADDRESS

.next:
    mov eax, [sectors_left]
    test eax, eax
    jz .done
    cmp eax, CHUNK
    jbe .size_ok
    mov eax, CHUNK
.size_ok:
    mov [count], ax
    call read_piece
    jc disk_error

    ; Copy it up: INT 15h AH=87 moves CX words, using the table at ES:SI.
    mov eax, [destination]
    mov [move_table + 0x18 + 2], ax
    shr eax, 16
    mov [move_table + 0x18 + 4], al
    mov [move_table + 0x18 + 7], ah
    mov cx, [count]
    shl cx, 8                             ; sectors -> 16-bit words
    push es
    push ds
    pop es
    mov si, move_table
    mov ah, 0x87
    int 0x15
    pop es
    jc copy_error

    movzx eax, word [count]
    add [lba], eax
    sub [sectors_left], eax
    shl eax, 9
    add [destination], eax
    jmp .next

.bad:
    pop es
    mov si, msg_no_kernel
    jmp print_and_hang
.done:
    ret

; Read [count] sectors from sector [lba] to BUFFER_SEGMENT:0. CF on error.
read_piece:
    pushad
    mov ax, [count]
    mov [dap + 2], ax
    mov eax, [lba]
    mov [dap + 8], eax
    mov si, dap
    mov ah, 0x42
    mov dl, [boot_drive]
    int 0x13
    jnc .ok

    ; No LBA reads: one sector at a time with cylinder/head/sector.
    push es
    mov ax, BUFFER_SEGMENT
    mov es, ax
    xor bx, bx
    mov eax, [lba]
    mov di, [count]
.sector:
    push eax
    xor edx, edx
    movzx ecx, word [sectors_per_track]
    div ecx                               ; eax = track, edx = sector - 1
    mov cl, dl
    inc cl
    xor edx, edx
    movzx esi, word [head_count]
    div esi                               ; eax = cylinder, edx = head
    mov dh, dl
    mov ch, al
    shl ah, 6
    or cl, ah
    mov dl, [boot_drive]
    mov bp, 3                             ; tries
.retry:
    mov ax, 0x0201
    int 0x13
    jnc .sector_ok
    xor ah, ah
    int 0x13                              ; reset the drive, try again
    dec bp
    jnz .retry
    pop eax
    pop es
    popad
    stc
    ret
.sector_ok:
    pop eax
    inc eax
    add bx, 512
    dec di
    jnz .sector
    pop es
.ok:
    popad
    clc
    ret

disk_error:
    mov si, msg_disk_error
    jmp print_and_hang
copy_error:
    mov si, msg_copy_error
    jmp print_and_hang

print_and_hang:
    lodsb
    test al, al
    jz .hang
    mov ah, 0x0E
    xor bh, bh
    int 0x10
    jmp print_and_hang
.hang:
    cli
    hlt
    jmp .hang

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
sectors_per_track dw 63
head_count      dw 255
count           dw 0
lba             dd 0
sectors_left    dd 0
destination     dd 0

align 4
dap:                                      ; INT 13h AH=42 disk address packet
    db 16, 0
    dw 0                                  ; sectors
    dw 0, BUFFER_SEGMENT                  ; offset, segment
    dq 0                                  ; first sector

align 8
move_table:                               ; INT 15h AH=87: 6 descriptors
    times 16 db 0                         ; (dummy, table: the BIOS fills)
    dw 0xFFFF, 0x0000                     ; from: 0x20000
    db 0x02, 0x93, 0x00, 0x00
    dw 0xFFFF, 0x0000                     ; to: filled in for each piece
    db 0x00, 0x93, 0x00, 0x00
    times 16 db 0                         ; (BIOS code and stack)

msg_no_kernel   db 'MatrixOS: the kernel is missing from the disk.', 13, 10, 0
msg_disk_error  db 'MatrixOS: could not read the kernel from the disk.', 13, 10, 0
msg_copy_error  db 'MatrixOS: could not copy the kernel to 1MB.', 13, 10, 0

msg_no_vesa     db 'MatrixOS needs a VESA 2.0 graphics card.', 13, 10, 0

times STAGE2_SIZE - ($ - $$) db 0
