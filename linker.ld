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

    __image_end = .;

    /*
     * .bss is NOT stored in kernel.bin. It lives at 1MB (above the BIOS
     * area), so it doesn't take room from the kernel's code below 0x90000.
     * entry.asm turns on A20 and zeroes [__bss_start, __bss_end) before
     * calling kernel_main, so C globals really start at 0. The heap
     * (memory.c) starts after it.
     */
    .bss 0x100000 (NOLOAD) : {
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

/* The kernel image must stay below the stack at 0x90000 (and the
   boot sector can load at most 1000 sectors). */
ASSERT(__image_end < 0x88000, "MatrixOS kernel is too large")
ASSERT(__bss_end < 0x180000, "MatrixOS kernel variables (bss) are too large")
