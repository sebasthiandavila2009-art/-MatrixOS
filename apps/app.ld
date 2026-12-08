/*
 * MatrixOS app linker script: apps run at APP_BASE (0x40000000) with
 * the app header first.
 */
ENTRY(_start)

SECTIONS
{
    . = 0x40000000;

    .header : { KEEP(*(.header)) }
    .text : { *(.text.start) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    __image_end = .;

    .bss (NOLOAD) : { *(.bss .bss.*) *(COMMON) }
    __memory_end = .;

    /DISCARD/ : { *(.comment) *(.note .note.*) *(.eh_frame) }
}

__image_size = __image_end - 0x40000000;
/* Apps over 128KB are installed as files in /System/Apps (MatrixOS 2.0). */
