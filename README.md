# MatrixOS

**MatrixOS** is an independent operating system and technology ecosystem developed by **MatrixOS Co.**

## Vision

MatrixOS is being built to provide a modern, independent software platform designed for future devices, including smartphones and other connected hardware.

## Screenshots

![The MatrixOS desktop](docs/screenshots/desktop.png)

| | |
|:-:|:-:|
| ![Login screen](docs/screenshots/login.png) | ![The Web app's start page](docs/screenshots/web.png) |
| Login | Web, with the Sora start page |
| ![Settings](docs/screenshots/settings.png) | ![Photos](docs/screenshots/photos.png) |
| Settings | Photos |

## Development Status

**Version:** 5.0
**Status:** Early Development — boots to a full-colour 1280x720 desktop

What works today:

- **Boot:** boot sector + stage 2 loader; works from a hard-disk image or a **USB stick on a
  real PC** (see [Running on a real PC](#running-on-a-real-pc)): with no IDE disk, the stick is
  read and written through the BIOS, by stepping down to real mode for each call
  (`boot/bios.asm`). Only a disk whose first sector says MATRIXOS is ever used, so a PC's
  own hard disk is never touched
- **Graphics driver:** drives the Bochs/QEMU display adapter (QEMU's standard VGA,
  also VirtualBox) directly, so the resolution can be changed in Settings at any time
  (1024x768 up to 1920x1080); falls back to the VESA mode picked at boot on other
  cards. Double buffered, and only the part of the screen that changed is redrawn: the
  desktop is kept as its own layer, windows go on top, and moving the mouse, typing or
  dragging a window redraws just that area. Anti-aliased fonts, lines, rounded glass
  panels and a smooth, shadowed mouse pointer that doesn't flicker
- **Sound driver:** Sound Blaster 16 (16-bit stereo DMA, 44.1 kHz) mixing a 4-voice
  synthesizer, a music stream from apps (MP3 / WAV) and recorded system sounds (`assets/sounds/`, built into `assets/sounds.bin` by
  `tools/make_sounds.py`): logging in and out, opening and closing windows, clicks,
  errors, locking, screenshots, notifications. PC speaker when there's no sound card.
  Volume and system sounds on/off in Settings
- **Boot splash** with the MatrixOS logo, then **account setup** on first boot and a
  **password login** after that (salted, iterated SHA-256 — the password is never stored)
- **Windows:** drag one to the left or right edge to fill half the screen, or to the top to
  fill it (a preview shows where); pull it away to get its old size back. Green button or
  double-click the title to maximize, drag the bottom-right corner to resize, **Alt+Tab**
  to switch windows. Minimized windows shrink into their dock icon and grow back out
- **Desktop:** wallpaper, top bar with date/time, sidebar, a dock with search, and
  widgets you choose with **Edit widgets** (Welcome, Calendar, Wallpaper, Clock, System);
  hover a widget to remove it. Click your name in the top bar to **lock** the screen;
  **Print Screen** saves a screenshot to Pictures as a PNG
- **Apps as separate programs:** apps are stored on the disk, run in the CPU's user
  mode (ring 3) with their own memory (paging), and talk to MatrixOS through system
  calls (`int 0x30`). If an app crashes or hangs, only that app is closed
- **Separate apps:** Calculator, **Clock** (analog clock, stopwatch with laps, timer
  that rings), **Photos** (your PNG, JPEG, GIF and BMP pictures from Documents, Downloads
  and Pictures, plus the wallpapers), **Music** (your **MP3 and WAV** files from Music,
  Downloads and Documents, with their titles and artists, plus 7 tunes written as notes),
  **Web** (an internet browser), **Notes** (notes saved in Documents/Notes, saved by themselves
  as you type) and **Snake**. Apps can use floating point: the kernel gives each app its
  own x87 registers. MP3s are decoded by minimp3 (CC0) in the app library
- **Opening files:** double-click a file in Files (or type `open FILE` in the Terminal) and
  it opens in the right app: `.txt` and `.md` in Notes, `.html` in Web, pictures in Photos,
  `.mp3` and `.wav` in Music
- **Internet:** a driver for the Intel PRO/1000 (e1000) network card and MatrixOS's own
  internet stack: Ethernet, ARP, IPv4, ICMP, UDP, DHCP (gets an address by itself), DNS,
  TCP, HTTP and **TLS 1.3** (HTTPS) with its own cryptography: X25519, ChaCha20-Poly1305,
  AES-128-GCM, HKDF, and certificate checking (below). The Web app opens `https://` and `http://` sites in **tabs** (Ctrl+T, Ctrl+W, Ctrl+Tab),
  searches **DuckDuckGo** when you type words, keeps **bookmarks** (the star), **history** and
  **downloads** (files that aren't pages go straight to /Downloads). Pages show their text,
  links, **pictures**, **tables** and **simple CSS** (`<style>`, style sheets and `style=""`:
  hidden elements, colours and backgrounds, bold/italic, alignment, sizes), and **forms
  work**: search boxes, text boxes, passwords, check boxes, radio buttons, drop-down lists,
  text areas and buttons, sent with GET or POST. No JavaScript.
- **Certificate checking:** https sites must prove who they are: MatrixOS checks the
  site's certificate chain up to one of the 116 root authorities it trusts (Mozilla's
  list, `assets/roots.bin`, made by `tools/make_roots.py`), the dates, the site's name, and
  the handshake signature, with its own RSA (PKCS#1 v1.5 and PSS), ECDSA (P-256, P-384),
  SHA-384/512 and X.509 code (`kernel/pki.c`). Web shows **Secure**, or a warning page
  you can choose to go past
- **Pictures:** MatrixOS's own decoders for PNG (every colour type, interlaced too), JPEG
  (baseline and progressive), GIF and BMP, in the app library (`apps/lib/image.c`). Big
  pictures are shrunk while they're decoded, so they fit in memory
  Terminal: `net`, `ping HOST`
- **Text editing:** a real cursor (arrows, Home/End, Page Up/Down, click to place it),
  selecting with Shift or by dragging, double-click selects a word, Ctrl+A/C/X/V with a
  clipboard shared by every app, Ctrl+S saves. Text boxes and the Terminal have a cursor
  too, and the Terminal remembers commands (Up/Down)
- **Built-in apps:** Files (browse, create, rename, delete, edit and save text files),
  Terminal, Settings and Matrix Hub (app launcher)
- **Icons** follow the mode: glowing blue tiles, dark glass or soft white tiles
- **Settings** (all system-wide and saved to disk): wallpaper; Blue / Dark / Light
  mode and accent colour; display resolution; volume and startup sound; account (username, password, avatar colour); 12/24-hour
  clock, seconds and date; mouse pointer and scroll speed; About with storage use
- **Wallpapers:** Blue, Silver, Pink, Red and Spectrum; the accent colour follows the wallpaper
- **Hardware:** interrupts (IDT/PIC), 100 Hz timer, CMOS clock, PS/2 keyboard
  (Shift/Caps Lock) and mouse (with scroll wheel), ATA hard disk
- **Memory:** BIOS memory map, A20, `kmalloc`/`kfree` heap from 1MB
- **MatrixFS 2:** a block filesystem on the disk: up to 2,048 files and folders,
  files up to 4MB, folders inside folders, and every change saved straight away.
  Disks from older versions are made bigger and their files copied over automatically

Terminal commands: `help`, `ls`, `cd`, `pwd`, `tree`, `find`, `cat`, `head`, `wc`, `grep`,
`touch`, `mkdir`, `rm`, `cp`, `mv`, `write FILE TEXT`, `echo TEXT > FILE` (`>>` adds),
`open FILE`, `play FILE`, `download URL`, `net`, `ping HOST`, `mem`, `disk`, `date`,
`uptime`, `whoami`, `wallpaper [NAME]`, `apps`, `run NAME`, `ps`, `kill NAME`, `sound NAME`,
`calc SUM`, `history`, `about`, `clear`, `logout`, `exit`. Tab finishes command and file
names. File commands take paths: `cd Documents/Work`, `cd ..`, `cat /System/About MatrixOS.txt`

## Writing an app

Apps live in `apps/`. Each one is a C file that includes `apps/matrix.h`:

```c
#include "matrix.h"

APP("Hello", APP_ICON_GENERIC);

int main(void)
{
    window(300, 120, "Hello");
    for (;;) {
        struct app_event e;
        fill(0, 0, 300, 120, 0x0A1224, 255);
        text(24, 48, "Hello from my app!", 0xFFFFFF, FONT_UI);
        present();
        wait_event(&e);
    }
}
```

Apps can also draw pictures (`pic_load` + `picture`), ask for more memory
(`APP_WITH_MEMORY(name, icon, megabytes)`, up to 32MB), draw lines, play notes (`sound_play`), get timer events
(`set_timer`), read and write files by path (`file_read`,
`file_write`), get the file they were opened with (`get_arg`) and use the shared text
editor (`te_*` in `matrix.h`, from the app library in `apps/lib/`). Add its name to `APPS` in the Makefile and run `make`: it's written to the next
app slot on the disk and shows up in the dock and Matrix Hub. See
`include/matrix_abi.h` for every system call and event.

## Building

You need `nasm`, `clang`, `ld.lld`, `make` and Python 3 with Pillow
(`pip install pillow`).

On Windows, either use WSL, or build natively from **Git Bash** (it comes with
Git for Windows) after installing the tools:

```
winget install LLVM.LLVM NASM.NASM ezwinports.make
```

The Makefile finds LLVM and NASM in their install folders even though they aren't
on PATH, and uses `python` when `python3` is only the Microsoft Store placeholder.
Open a new Git Bash window after installing, so `make` is on PATH. Running make
from PowerShell or cmd stops with a message asking for Git Bash.


```sh
make            # builds build/matrixos.img (a 136MB hard-disk image; an older, smaller one is made bigger, keeping your files)
make run        # boots it in QEMU (qemu-system-i386), with sound and internet
make run AUDIO=pa   # pick QEMU's audio backend: dsound (Windows, default), coreaudio, pa, alsa
make reset-disk # wipes your saved files AND your account, then rebuilds
```

Rebuilding keeps the files and account you saved inside MatrixOS; `make clean`
deletes the whole `build/` folder, image included.

To boot without make (in PowerShell keep the quotes):

```
qemu-system-i386 -drive "file=build/matrixos.img,format=raw" -rtc base=localtime -m 256 -audiodev dsound,id=snd0 -device sb16,audiodev=snd0 -machine pcspk-audiodev=snd0 -nic user,model=e1000
```

`-rtc base=localtime` makes the clock show your local time instead of UTC. The
`-audiodev ... -device sb16 ...` part adds the sound card (`dsound` is for Windows;
use `coreaudio` on a Mac or `pa` on Linux). Without it MatrixOS still runs, silently.
`-nic user,model=e1000` gives MatrixOS a network card that shares your computer's
internet connection. (QEMU's simple network doesn't pass pings to the internet, so
`ping` only answers for `10.0.2.2`; web pages work.)

### Copying your own files onto the disk

With QEMU closed, `tools/mfs.py` copies files (photos, pages, notes) onto the MatrixOS disk
and back off it:

```sh
python3 tools/mfs.py put build/matrixos.img my-photo.jpg /Pictures/my-photo.jpg
python3 tools/mfs.py ls  build/matrixos.img /Pictures
python3 tools/mfs.py get build/matrixos.img /Documents/Notes/Note\ 1.txt note.txt
```

Files can be up to 4MB. Photos shows pictures from Documents, Downloads and Pictures.

### Running on a real PC

MatrixOS can start from a USB stick on a PC that can boot the old (BIOS / "legacy") way:

1. Write `build/matrixos.img` to a USB stick (this erases the stick). On Windows, use
   [Rufus](https://rufus.ie): pick the stick, click SELECT and choose the image, and if it
   asks, choose **DD image** mode. On Linux or a Mac: `sudo dd if=build/matrixos.img of=/dev/sdX bs=4M`
   (check the device name first: dd overwrites whatever you point it at).
2. In the PC's firmware settings, turn on **CSM / Legacy boot** (and turn off Secure Boot).
   PCs that can only boot UEFI can't start MatrixOS yet.
3. Start the PC with the stick in and pick it in the boot menu (often F12, F11, F8 or Esc).

Your files, account and settings are saved on the stick. What works on real hardware: the
screen (VESA, 1280x720 or the closest the graphics card offers), keyboard and mouse
(PS/2, or USB through the PC's legacy USB support), the PC speaker for sounds, and the
stick itself. Not yet: most network cards (only Intel e1000), most sound cards, and
UEFI-only PCs. To try the USB path in QEMU, boot the image as a USB stick:

```
qemu-system-i386 -drive "if=none,id=stick,file=build/matrixos.img,format=raw" -usb -device usb-storage,drive=stick,bootindex=0 -m 256
```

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
| `0x1000`   | BIOS disk calls: data passes through here (USB sticks) |
| `0x6000`   | The real-mode BIOS bridge (`boot/bios.asm`), and its shared block at `0x6800` |
| `0x7C00`   | Boot sector                              |
| `0x8000`   | BIOS memory map (from stage 2); boot drive at `0x83F0` |
| `0x8400`   | Graphics mode details (from stage 2)     |
| `0x10000`  | Stage 2                                  |
| `0x10800`  | Kernel code and data (`linker.ld`)       |
| `0x7C00`   | Boot stack (the kernel moves to its own stack above 1MB) |
| `0x100000` | Kernel variables (.bss), then the heap (`kmalloc`): back buffer, wallpaper, files, app memory |
| `0x40000000` | App window: the running app's own 4MB, mapped by paging |

## Disk layout

| Sector    | What                                     |
|-----------|------------------------------------------|
| 0         | Boot sector                              |
| 1 - 4     | Stage 2                                  |
| 5 - ~1140 | Kernel (up to ~570KB: it's loaded below 640KB) |
| 1024+     | Old MatrixFS 1 (only read once, to copy files over) |
| 2048+     | Wallpaper pack (`assets/wallpapers.bin`) |
| 13304     | User account (name, salt, password hash); until 1.9 it was sector 1020 |
| 13305     | Settings (wallpaper, appearance, clock, mouse...); until 1.9 sector 1021 |
| 13312+    | Apps: 128KB slot each (up to 8) |
| 15360+    | Trusted root certificates (`assets/roots.bin`) |
| 15616+    | System sounds (`assets/sounds.bin`) |
| 16384+    | MatrixFS 2, to the end of the disk: superblock, block bitmap, 2,048 inodes, 4KB blocks |

## Project Structure

```text
MatrixOS/
├── assets/              Logo, wallpapers (+ generated wallpaper pack)
├── boot/boot.asm        Boot sector: loads stage 2 + kernel
├── boot/stage2.asm      A20, memory map, VESA mode, 32-bit mode
├── boot/bios.asm        Real-mode bridge for BIOS disk calls (USB sticks)
├── include/matrixos.h   Kernel-wide declarations
├── include/ui.h         UI toolkit and apps
├── kernel/entry.asm     Kernel entry: stack + zero BSS
├── apps/                Separate apps + their SDK (matrix.h, start.asm, app.ld)
├── include/matrix_abi.h System calls and events shared by kernel and apps
├── kernel/interrupts.asm, idt.c, timer.c, rtc.c
├── kernel/cpu.c         GDT, TSS, paging (app memory protection)
├── kernel/proc.c        Running apps, system calls, crash handling
├── kernel/memory.c      Memory map, A20, kmalloc/kfree
├── kernel/matrixfs.c    MatrixFS 2 filesystem, saved to disk
├── kernel/pci.c         Finding PCI devices (graphics and network cards)
├── kernel/net.c         Internet stack: ARP, IP, ICMP, UDP, DHCP, DNS, TCP, HTTP
├── kernel/tls.c         TLS 1.3 client (HTTPS)
├── kernel/pki.c         Certificate checking: X.509, RSA, ECDSA, SHA-384/512, trusted roots
├── kernel/crypto.c      X25519, ChaCha20-Poly1305, AES-128-GCM, HMAC, HKDF
├── kernel/editor.c      Multi-line text editor (cursor, selection, clipboard)
├── drivers/e1000.c      Intel PRO/1000 network card
├── kernel/webpages.c    The Web app's built-in pages (/System/Web)
├── drivers/sound.c      Sound Blaster 16 + PC speaker
├── kernel/account.c, sha256.c, settings.c, theme.c, wallpaper.c
├── kernel/ui.c          Buttons, text fields, input events
├── kernel/login.c       Splash, account setup, login
├── kernel/desktop.c     Desktop, dock, sidebar, widgets, windows
├── kernel/files.c, terminal.c, settings_app.c   Built-in apps
├── kernel/appicons.c    App icon tiles that follow the mode
├── kernel/fonts.c, icons.c   Generated by tools/
├── drivers/             Graphics, keyboard, mouse, ATA disk
├── tools/               Asset generators (Python + Pillow)
├── linker.ld
└── Makefile
```
