/*
 * MatrixOS kernel linker script
 *
 * Stage 2 loads the kernel to physical 1MB (0x100000) and jumps to its
 * first byte, so entry.asm's .text.entry section must come first. Its
 * header tells stage 2 how big the kernel is (__image_size).
 */

ENTRY(_start)

SECTIONS
{
    . = 0x100000;

    .text : {
        *(.text.entry)
        *(.text .text.*)
    }

    .rodata : {
        *(.rodata .rodata.*)
    }

    .data : {
        *(.data .data.*)
    }

    __image_end = .;
    __image_size = __image_end - 0x100000;

    /*
     * .bss is NOT stored in kernel.bin: it follows the kernel in memory.
     * entry.asm zeroes [__bss_start, __bss_end) before calling
     * kernel_main, so C globals really start at 0. The heap (memory.c)
     * starts after it.
     */
    .bss ALIGN(131072) (NOLOAD) : {      /* 128KB: the sound DMA buffer needs it */
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    }

    /DISCARD/ : {
        *(.comment)
        *(.note .note.*)
        *(.eh_frame)
    }
}

/* Stage 2 copies the kernel up in pieces; keep it (and its variables)
   well clear of the heap and the app window. */
ASSERT(__image_size < 0x800000, "MatrixOS kernel is too large (8MB)")
ASSERT(__bss_end < 0x1000000, "MatrixOS kernel variables (bss) are too large")
