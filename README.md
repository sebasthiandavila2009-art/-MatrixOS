# MatrixOS

**MatrixOS** is an independent operating system and technology ecosystem developed by **MatrixOS Co.**

## Vision

MatrixOS is being built to provide a modern, independent software platform designed for future devices, including smartphones and other connected hardware.

## MatrixOS Base

The initial development focuses on building the core operating system:

- Bootloader
- Kernel
- Hardware drivers
- Filesystem
- System services
- User interface
- Applications

## Development Status

**Version:** 0.8 (kernel 2.9)
**Status:** Early Development — boots to the MatrixBook desktop

What works today:

- Floppy-image bootloader that also boots from USB (reads real drive geometry)
- 32-bit protected-mode kernel in VGA mode 13h (320x200)
- PS/2 mouse and keyboard (polled)
- Desktop with Terminal (`help`, `about`, `ls`, `clear`, `exit`) and Files app
- MatrixFS in-memory filesystem: new file, new folder, rename, delete, open

## Building

You need `nasm`, `clang`, `ld.lld` and `make` (on Windows, use WSL):

```sh
make          # builds build/matrixos.img
make run      # boots it in QEMU (qemu-system-i386)
```

To boot without make: `qemu-system-i386 -drive file=build/matrixos.img,format=raw,if=floppy`

## Memory layout

| Address   | What                                   |
|-----------|----------------------------------------|
| `0x7C00`  | Boot sector                            |
| `0x10000` | Kernel (`kernel.bin`, linked by `linker.ld`) |
| `0x90000` | Top of kernel stack                    |
| `0xA0000` | VGA framebuffer                        |

## Project Structure

```text
MatrixOS/
├── boot/boot.asm        Bootloader (512-byte boot sector)
├── kernel/entry.asm     Kernel entry: stack + zero BSS, calls kernel_main
├── kernel/kernel.c      Desktop, windows, terminal
├── kernel/matrixfs.c    In-memory filesystem
├── kernel/lib.c         memset/memcpy for the compiler
├── drivers/             Graphics, keyboard, mouse
├── linker.ld            Kernel memory layout
└── Makefile
```
