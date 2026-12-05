# MatrixOS

**MatrixOS** is an independent operating system and technology ecosystem developed by **MatrixOS Co.**

## Vision

MatrixOS is being built to provide a modern, independent software platform designed for future devices, including smartphones and other connected hardware.

## Development Status

**Version:** 1.1 (kernel 4.1)
**Status:** Early Development — boots to a full-colour 1280x720 desktop

What works today:

- **Boot:** boot sector + stage 2 loader; works from a hard-disk image, floppy or USB stick
- **Graphics:** VESA linear framebuffer, 1280x720 in 32-bit colour (falls back to
  1024x768 / 800x600), double buffered, anti-aliased fonts, rounded glass panels
- **Boot splash** with the MatrixOS logo, then **account setup** on first boot and a
  **password login** after that (salted, iterated SHA-256 — the password is never stored)
- **Desktop:** wallpaper, top bar with date/time, sidebar, widgets (welcome, a real
  calendar, wallpaper), desktop folder icons, and a dock with search
- **Apps:** Files (browse, create, rename, delete, edit and save text files),
  Terminal, Settings and Matrix Hub (about)
- **Settings** (all system-wide and saved to disk): wallpaper; Blue / Dark / Light
  mode and accent colour; account (username, password, avatar colour); 12/24-hour
  clock, seconds and date; mouse pointer and scroll speed; About with storage use
- **Wallpapers:** Blue, Silver, Pink, Red and Spectrum; the accent colour follows the wallpaper
- **Hardware:** interrupts (IDT/PIC), 100 Hz timer, CMOS clock, PS/2 keyboard
  (Shift/Caps Lock) and mouse (with scroll wheel), ATA hard disk
- **Memory:** BIOS memory map, A20, `kmalloc`/`kfree` heap from 1MB
- **MatrixFS:** files and folders saved to disk, so they survive a restart

Terminal commands: `help`, `ls`, `cd`, `cat`, `touch`, `mkdir`, `rm`,
`write FILE TEXT`, `mem`, `disk`, `date`, `uptime`, `whoami`, `wallpaper [NAME]`,
`about`, `clear`, `logout`, `exit`

## Building

You need `nasm`, `clang`, `ld.lld` and `make` (on Windows, use WSL):

```sh
make            # builds build/matrixos.img (a 16MB hard-disk image)
make run        # boots it in QEMU (qemu-system-i386)
make reset-disk # wipes your saved files AND your account, then rebuilds
```

Rebuilding keeps the files and account you saved inside MatrixOS; `make clean`
deletes the whole `build/` folder, image included.

To boot without make (in PowerShell keep the quotes):

```
qemu-system-i386 -drive "file=build/matrixos.img,format=raw" -rtc base=localtime -m 256
```

`-rtc base=localtime` makes the clock show your local time instead of UTC.

### Forgot your password?

There's no reset yet. `make reset-disk` gives you a fresh disk (this also
deletes your saved files).

## Artwork, fonts and wallpapers

The generated files are committed, so building doesn't need Python. To change
the artwork, edit the sources and re-run the tools (they need Pillow):

| Change                | Edit                       | Then run                         |
|-----------------------|----------------------------|----------------------------------|
| Logo / icons          | `assets/logo.png`, `tools/make_icons.py` | `python3 tools/make_icons.py` |
| Fonts                 | `tools/make_fonts.py`      | `python3 tools/make_fonts.py`    |
| Wallpapers            | `assets/wallpapers/*.png`  | `python3 tools/make_wallpapers.py` |

Fonts: Inter, DejaVu Sans Mono and Montserrat (free, open licences).

## Memory layout

| Address    | What                                     |
|------------|------------------------------------------|
| `0x7C00`   | Boot sector                              |
| `0x8000`   | BIOS memory map (from stage 2)           |
| `0x8400`   | Graphics mode details (from stage 2)     |
| `0x10000`  | Stage 2                                  |
| `0x10800`  | Kernel (`linker.ld`)                     |
| `0x90000`  | Top of kernel stack                      |
| `0x100000` | Heap (`kmalloc`): back buffer, wallpaper, files |

## Disk layout

| Sector    | What                                     |
|-----------|------------------------------------------|
| 0         | Boot sector                              |
| 1 - 4     | Stage 2                                  |
| 5 - 1000  | Kernel                                   |
| 1020      | User account (name, salt, password hash) |
| 1021      | Settings (wallpaper, appearance, clock, mouse...) |
| 1024+     | MatrixFS: superblock, file table, file contents |
| 2048+     | Wallpaper pack (`assets/wallpapers.bin`) |

## Project Structure

```text
MatrixOS/
├── assets/              Logo, wallpapers (+ generated wallpaper pack)
├── boot/boot.asm        Boot sector: loads stage 2 + kernel
├── boot/stage2.asm      A20, memory map, VESA mode, 32-bit mode
├── include/matrixos.h   Kernel-wide declarations
├── include/ui.h         UI toolkit and apps
├── kernel/entry.asm     Kernel entry: stack + zero BSS
├── kernel/interrupts.asm, idt.c, timer.c, rtc.c
├── kernel/memory.c      Memory map, A20, kmalloc/kfree
├── kernel/matrixfs.c    Filesystem, saved to disk
├── kernel/account.c, sha256.c, settings.c, theme.c, wallpaper.c
├── kernel/ui.c          Buttons, text fields, input events
├── kernel/login.c       Splash, account setup, login
├── kernel/desktop.c     Desktop, dock, sidebar, widgets, windows
├── kernel/files.c, terminal.c, settings_app.c   Apps
├── kernel/fonts.c, icons.c   Generated by tools/
├── drivers/             Graphics, keyboard, mouse, ATA disk
├── tools/               Asset generators (Python + Pillow)
├── linker.ld
└── Makefile
```
