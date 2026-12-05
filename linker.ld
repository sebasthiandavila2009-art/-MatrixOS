/*
 * MatrixOS kernel linker script
 *
 * The boot sector loads stage 2 (2KB) and the kernel together to
 * physical 0x10000. Stage 2 jumps to the kernel's first byte at
 * 0x10800, so entry.asm's .text.entry section must come first.
 */

ENTRY(_start)

SECTIONS
{
    . = 0x10800;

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

    /*
     * .bss is NOT stored in kernel.bin. entry.asm zeroes
     * [__bss_start, __bss_end) before calling kernel_main, so
     * C globals really start at 0.
     */
    .bss (NOLOAD) : {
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

/* Kernel image + bss must stay below the stack at 0x90000 (and the
   boot sector can load at most 1000 sectors). */
ASSERT(__bss_end < 0x88000, "MatrixOS kernel is too large")
