; The BIOS bridge (boot/bios.asm), built separately and kept here, so the
; kernel can copy it to 0x6000 at start-up.
section .rodata
global bios_blob
global bios_blob_end
bios_blob:
    incbin "build/bios.bin"
bios_blob_end:
