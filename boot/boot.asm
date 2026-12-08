; MatrixOS Boot Sector
; Version 7.0 - Loads stage 2 + kernel
;
; The BIOS loads this 512-byte sector to 0x7C00. It:
;   1. Sets up segments and a stack.
;   2. Asks the BIOS for the boot drive's geometry (works for floppies,
;      hard disks and USB sticks).
;   3. Loads stage 2 and the kernel (LOAD_SECTORS sectors, starting at
;      sector 1) to physical 0x10000, one sector at a time.
;   4. Jumps to stage 2 (boot/stage2.asm), still in 16-bit real mode.
;      Stage 2 does the rest: A20, memory map, graphics mode, 32-bit mode.

BITS 16
ORG 0x7C00

LOAD_SEGMENT    equ 0x1000              ; 0x1000:0000 = physical 0x10000

%ifndef LOAD_SECTORS
    %error "LOAD_SECTORS not defined - build with the Makefile"
%endif

; Stage 2 + kernel must fit between 0x10000 and 0x9E800 (just below the
; BIOS's extended data area at 0x9FC00).
%if LOAD_SECTORS > 1140
    %error "Kernel too large for the bootloader (max 1140 sectors)"
%endif

; ----------------------------------------
; BIOS Parameter Block
;
; Some BIOSes (especially when booting a USB stick as a floppy) write
; geometry values into bytes 3..61 of the boot sector. Reserving a BPB
; here stops them from corrupting our code.
; ----------------------------------------

    jmp short start
    nop

bpb_oem             db 'MATRIXOS'
bpb_bytes_per_sec   dw 512
bpb_sec_per_clus    db 1
bpb_reserved        dw 1
bpb_fats            db 2
bpb_root_entries    dw 224
bpb_total_sectors   dw 0                   ; (see bpb_total_big)
bpb_media           db 0xF8                ; fixed disk (not a floppy)
bpb_sec_per_fat     dw 9
bpb_sec_per_track   dw 63
bpb_heads           dw 255
bpb_hidden          dd 0
bpb_total_big       dd 278528
bpb_drive           db 0
bpb_reserved2       db 0
bpb_signature       db 0x29
bpb_serial          dd 0x4D41_5452
bpb_label           db 'MATRIXOS   '
bpb_fs_type         db 'MATRIXOS'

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
    ; Load stage 2 + kernel, starting at LBA 1
    ; ========================================

    mov ax, LOAD_SEGMENT
    mov es, ax
    mov si, 1                           ; current LBA
    mov di, LOAD_SECTORS                ; sectors left to read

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
    ; Hand over to stage 2 (boot drive in DL)
    ; ========================================

    mov dl, [boot_drive]
    jmp LOAD_SEGMENT:0x0000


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
; Variables
; ========================================

boot_drive          db 0
sectors_per_track   dw 63
head_count          dw 255

msg_error           db 'MatrixOS: disk read error', 0


; ========================================
; Boot Signature
; ========================================

; A partition table, so a PC treats a USB stick with MatrixOS on it as a
; hard disk (not a floppy): one active partition, from sector 1 to the end
; of the 136MB image (type 0xDA: data, no filesystem a PC would recognise).
times 446-($-$$) db 0
partition_table:
    db 0x80                             ; active (bootable)
    db 0, 2, 0                          ; start: CHS 0/0/2 (sector 1)
    db 0xDA                             ; type
    db 0xFE, 0xFF, 0xFF                 ; end: past what CHS can say
    dd 1                                ; first sector (LBA)
    dd 278527                           ; sectors
    times 48 db 0                       ; the other three entries: empty
dw 0xAA55
