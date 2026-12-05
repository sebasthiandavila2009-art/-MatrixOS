; MatrixOS Bootloader
; Version 6.0 - Robust kernel loader
;
; What it does:
;   1. Sets up segments and a stack (before touching memory).
;   2. Asks the BIOS for the boot drive's real geometry, so the same
;      image boots as a floppy in an emulator AND from a USB stick
;      (where the BIOS may emulate a hard disk with other geometry).
;   3. Loads the kernel to physical 0x10000, one sector at a time,
;      moving ES forward each sector so it never wraps a 64K segment
;      and never overwrites this boot sector at 0x7C00.
;   4. Turns on the A20 line (so memory above 1MB works) and asks the
;      BIOS for the memory map, which it leaves at BOOT_INFO.
;   5. Switches to VGA mode 13h, enters 32-bit protected mode and
;      jumps to the kernel.

BITS 16
ORG 0x7C00

KERNEL_SEGMENT  equ 0x1000              ; 0x1000:0000 = physical 0x10000
KERNEL_ADDRESS  equ 0x10000
STACK_TOP       equ 0x90000
BOOT_INFO       equ 0x8000                ; memory map for the kernel (see memory.c)
E820_MAX        equ 32

%ifndef KERNEL_SECTORS
    %error "KERNEL_SECTORS not defined - build with the Makefile"
%endif

; Kernel + stack must fit between 0x10000 and the stack at 0x90000.
%if KERNEL_SECTORS > 1000
    %error "Kernel too large for the bootloader (max 1000 sectors)"
%endif

; ----------------------------------------
; BIOS Parameter Block
;
; Some BIOSes (especially when booting a USB stick as a floppy)
; write geometry values into bytes 3..61 of the boot sector. Reserving
; a proper BPB here stops them from corrupting our code.
; ----------------------------------------

    jmp short start
    nop

bpb_oem             db 'MATRIXOS'
bpb_bytes_per_sec   dw 512
bpb_sec_per_clus    db 1
bpb_reserved        dw 1
bpb_fats            db 2
bpb_root_entries    dw 224
bpb_total_sectors   dw 2880
bpb_media           db 0xF0
bpb_sec_per_fat     dw 9
bpb_sec_per_track   dw 18
bpb_heads           dw 2
bpb_hidden          dd 0
bpb_total_big       dd 0
bpb_drive           db 0
bpb_reserved2       db 0
bpb_signature       db 0x29
bpb_serial          dd 0x4D41_5452
bpb_label           db 'MATRIXOS   '
bpb_fs_type         db 'FAT12   '

start:
    cli
    jmp 0x0000:.flush_cs                ; normalise CS:IP to 0000:7Cxx
.flush_cs:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti                                 ; BIOS disk calls need interrupts

    mov [boot_drive], dl                ; DS is now known to be 0

    ; Reset disk
    xor ah, ah
    int 0x13

    ; ========================================
    ; Ask the BIOS for the drive geometry
    ; (falls back to 1.44MB floppy: 18 spt, 2 heads)
    ; ========================================

    mov ah, 0x08
    mov dl, [boot_drive]
    xor di, di                          ; some BIOSes want ES:DI = 0
    int 0x13
    jc .geometry_done

    and cx, 0x3F                        ; max sector number = sectors/track
    jz .geometry_done
    mov [sectors_per_track], cx
    mov al, dh                          ; max head index -> head count
    xor ah, ah                          ; (16-bit, so 256 heads can't wrap to 0)
    inc ax
    mov [head_count], ax

.geometry_done:
    xor ax, ax
    mov ds, ax                          ; ah=08h may change ES (and DS on
    mov es, ax                          ; some buggy BIOSes) - restore them

    ; ========================================
    ; Enable A20 so memory above 1MB is usable
    ; (BIOS call first, then the "fast A20" port)
    ; ========================================

    mov ax, 0x2401
    int 0x15

    in al, 0x92
    test al, 2
    jnz .a20_done
    or al, 2
    and al, 0xFE                        ; bit 0 would reset the PC
    out 0x92, al
.a20_done:

    ; ========================================
    ; BIOS memory map (INT 15h, E820)
    ;   BOOT_INFO + 0 : number of entries (word)
    ;   BOOT_INFO + 4 : entries, 24 bytes each
    ;                   (base qword, length qword, type dword, attr dword)
    ; ========================================

    xor ax, ax
    mov es, ax
    mov [BOOT_INFO], ax
    mov di, BOOT_INFO + 4
    xor ebx, ebx

.e820_next:
    mov eax, 0xE820
    mov edx, 0x534D4150                 ; 'SMAP'
    mov ecx, 24
    mov dword [di + 20], 1              ; default attr if BIOS returns 20 bytes
    int 0x15
    jc .e820_done
    cmp eax, 0x534D4150
    jne .e820_done
    add di, 24
    inc word [BOOT_INFO]
    cmp word [BOOT_INFO], E820_MAX
    jae .e820_done
    test ebx, ebx
    jnz .e820_next
.e820_done:

    ; ========================================
    ; Load the kernel
    ;
    ; KERNEL_SECTORS comes from the Makefile (real size of
    ; kernel.bin). The kernel starts at LBA 1, right after
    ; this boot sector.
    ; ========================================

    mov ax, KERNEL_SEGMENT
    mov es, ax
    mov si, 1                           ; current LBA
    mov di, KERNEL_SECTORS              ; sectors left to read

.read_sector:
    ; LBA -> CHS
    ;   sector   = (LBA % spt) + 1
    ;   track    = LBA / spt
    ;   head     = track % heads
    ;   cylinder = track / heads
    mov ax, si
    xor dx, dx
    div word [sectors_per_track]        ; ax = track, dx = sector - 1
    inc dx
    mov bx, dx                          ; bl = sector

    xor dx, dx
    div word [head_count]               ; ax = cylinder, dx = head

    mov dh, dl                          ; dh = head
    mov ch, al                          ; ch = cylinder low 8 bits
    shl ah, 6                           ; cylinder bits 8-9 -> cl bits 6-7
    mov cl, bl
    or cl, ah
    mov dl, [boot_drive]
    xor bx, bx                          ; ES:BX = ES:0000

    mov bp, 3                           ; reads can fail; try 3 times

.try:
    mov ax, 0x0201                      ; read 1 sector
    int 0x13
    jnc .sector_ok

    push cx
    push dx
    xor ah, ah                          ; reset the disk and retry
    int 0x13
    pop dx
    pop cx

    dec bp
    jnz .try
    jmp disk_error

.sector_ok:
    mov ax, es
    add ax, 512 / 16                    ; next 512 bytes
    mov es, ax
    inc si
    dec di
    jnz .read_sector

    ; ========================================
    ; VGA Mode 13h (320x200, 256 colours)
    ; ========================================

    mov ax, 0x0013
    int 0x10

    ; ========================================
    ; Enter protected mode
    ; ========================================

    cli
    lgdt [gdt_descriptor]

    mov eax, cr0
    or eax, 1
    mov cr0, eax

    jmp dword CODE_SELECTOR:protected_mode


; ========================================
; Disk Error - print a message and halt
; ========================================

disk_error:
    mov si, msg_error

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
; Protected Mode
; ========================================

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


; ========================================
; GDT - flat 4GB code and data segments
; ========================================

align 8
gdt_start:
    dq 0                                ; null descriptor

    ; Code: base 0, limit 4GB, ring 0, 32-bit
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 10011010b
    db 11001111b
    db 0x00

    ; Data: base 0, limit 4GB, ring 0, 32-bit
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 10010010b
    db 11001111b
    db 0x00
gdt_end:

gdt_descriptor:
    dw gdt_end - gdt_start - 1
    dd gdt_start

CODE_SELECTOR equ 0x08
DATA_SELECTOR equ 0x10


; ========================================
; Variables
; ========================================

boot_drive          db 0
sectors_per_track   dw 18
head_count          dw 2

msg_error           db 'MatrixOS: disk read error', 0


; ========================================
; Boot Signature
; ========================================

times 510-($-$$) db 0
dw 0xAA55
