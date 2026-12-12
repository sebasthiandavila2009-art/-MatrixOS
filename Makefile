# MatrixOS Build System
# Version 1.0

# ---------- tools ----------
# Each tool is used from PATH. On Windows, run make from Git Bash (the recipes
# need sh, dd and wc); LLVM and NASM are also found in the folders their
# installers use, because those installers don't add them to PATH.
ifeq ($(OS),Windows_NT)
# Without sh on PATH (PowerShell, cmd), make falls back to cmd.exe, which can't
# run these recipes: stop with a clear message instead of failing halfway.
ifneq ($(shell echo sh-ok 2>/dev/null),sh-ok)
$(error On Windows, run make from Git Bash (Start menu > Git Bash))
endif
LLVM_BIN := C:/Program Files/LLVM/bin
NASM_BIN := $(subst \,/,$(LOCALAPPDATA))/bin/NASM
endif

# $(call find_tool,name,folder): "name" when it is on PATH, otherwise its path in
# folder, quoted because Windows folders often contain spaces.
find_tool = $(shell command -v $(1) >/dev/null 2>&1 && echo $(1) || \
              { [ -n "$(2)" ] && [ -x "$(2)/$(1).exe" ] && echo '"$(2)/$(1)"'; } || echo $(1))

ASM := $(call find_tool,nasm,$(NASM_BIN))
CC := $(call find_tool,clang,$(LLVM_BIN))
AR := $(call find_tool,llvm-ar,$(LLVM_BIN))
# Use ld.lld from PATH (Linux/WSL, or macOS with lld on PATH), then the LLVM
# folder on Windows; fall back to Homebrew. ld.lld is used by name when it is on
# PATH, so a path with spaces never reaches the recipes.
# (LD is a built-in make variable, so test its origin instead of using ?=.)
ifeq ($(origin LD),default)
LD := $(shell command -v ld.lld >/dev/null 2>&1 && echo ld.lld || \
        { [ -n "$(LLVM_BIN)" ] && [ -x "$(LLVM_BIN)/ld.lld.exe" ] && echo '"$(LLVM_BIN)/ld.lld"'; } || \
        echo "$$(brew --prefix lld)/bin/ld.lld")
endif

# python3, or python where python3 doesn't run: on Windows, "python3" is often
# only the Microsoft Store placeholder.
PYTHON := $(shell python3 -c "" >/dev/null 2>&1 && echo python3 || echo python)
# The build scripts read and write UTF-8, whatever the system's language setting.
export PYTHONUTF8 = 1

QEMU ?= qemu-system-i386

CFLAGS = -target i386-unknown-none -m32 -std=gnu11 \
         -ffreestanding -fno-builtin -nostdlib \
         -fno-stack-protector -fno-pic -fno-pie \
         -mno-sse -mno-sse2 -mno-mmx -mno-80387 \
         -O2 -fno-strict-aliasing -Wall -Wextra -Wno-unused-function $(EXTRA)

BUILD = build
IMAGE = $(BUILD)/matrixos.img

C_SOURCES = kernel/kernel.c kernel/matrixfs.c kernel/lib.c \
            kernel/idt.c kernel/timer.c kernel/rtc.c kernel/memory.c \
            kernel/sha256.c kernel/account.c kernel/settings.c kernel/theme.c \
            kernel/cpu.c kernel/proc.c kernel/appicons.c \
            kernel/wallpaper.c kernel/ui.c kernel/login.c kernel/desktop.c \
            kernel/files.c kernel/terminal.c kernel/settings_app.c \
            kernel/fonts.c kernel/icons.c kernel/pci.c kernel/webpages.c kernel/editor.c kernel/net.c kernel/cookies.c kernel/inflate.c kernel/crypto.c kernel/tls.c kernel/pki.c kernel/png.c \
            drivers/keyboard.c drivers/mouse.c drivers/graphics.c drivers/ata.c drivers/sound.c drivers/e1000.c \
            drivers/rtl8139.c drivers/nic.c drivers/power.c drivers/serial.c
C_OBJECTS = $(patsubst %.c,$(BUILD)/%.o,$(C_SOURCES))

# entry.o must be first: stage 2 jumps to the kernel's first byte.
ASM_OBJECTS = $(BUILD)/kernel/entry.o $(BUILD)/kernel/interrupts.o $(BUILD)/kernel/biosblob.o

STAGE2_SECTORS = 4

.DEFAULT_GOAL := all

# Keep app object files between builds (make would delete them).
.PRECIOUS: $(BUILD)/apps/%.o

# ---------- apps ----------
# Each app is a separate program, linked to run at 0x40000000 and written
# to its own 128KB slot on the disk (sector 13312 + slot * 256).
APPS = calculator clock photos music web notes snake videos
APP_SLOT_SECTOR = 13312
APP_BINS = $(patsubst %,$(BUILD)/apps/%.app,$(APPS))

$(BUILD)/apps/start.o: apps/start.asm
	@mkdir -p $(dir $@)
	$(ASM) -f elf32 $< -o $@

# Kernel parts that aren't speed-critical: built for size (the kernel image is limited).
SIZE_SOURCES = files desktop terminal settings_app pki login editor webpages matrixfs account settings theme appicons net
$(patsubst %,$(BUILD)/kernel/%.o,$(SIZE_SOURCES)): CFLAGS := $(filter-out -O2,$(CFLAGS)) -Os

$(BUILD)/apps/%.o: apps/%.c apps/matrix.h include/matrix_abi.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# The app library: every app links it, and only takes the parts it uses.
LIB_SOURCES = matrix textedit image svg ttf mp3 mem malloc video
LIB_OBJECTS = $(patsubst %,$(BUILD)/lib/%.o,$(LIB_SOURCES))

# The MP3 decoder (minimp3) uses floating point: built with the x87 maths
# unit on (the kernel switches its registers between apps).
APP_FPU_CFLAGS = $(filter-out -mno-80387,$(CFLAGS)) -w

$(BUILD)/lib/mp3.o: apps/lib/mp3.c apps/lib/mp3.h apps/lib/minimp3/minimp3.h
	@mkdir -p $(dir $@)
	$(CC) $(APP_FPU_CFLAGS) -Iapps/lib/minimp3 -c $< -o $@

# Video (pl_mpeg): floating point too.
$(BUILD)/lib/video.o: apps/lib/video.c apps/lib/video.h apps/lib/pl_mpeg/pl_mpeg.h
	@mkdir -p $(dir $@)
	$(CC) $(APP_FPU_CFLAGS) -Iapps/lib/minimp3 -c $< -o $@

# SVG pictures: floating point too.
$(BUILD)/lib/svg.o: apps/lib/svg.c apps/matrix.h include/matrix_abi.h
	@mkdir -p $(dir $@)
	$(CC) $(filter-out -mno-80387,$(CFLAGS)) -c $< -o $@

# TrueType letters: floating point too.
$(BUILD)/lib/ttf.o: apps/lib/ttf.c apps/lib/ttf.h apps/matrix.h include/matrix_abi.h
	@mkdir -p $(dir $@)
	$(CC) $(filter-out -mno-80387,$(CFLAGS)) -c $< -o $@

$(BUILD)/lib/image.o: apps/lib/webp.c apps/lib/vp8tables.h

$(BUILD)/lib/%.o: apps/lib/%.c apps/matrix.h include/matrix_abi.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# JavaScript (QuickJS, MIT licence) and the C library it needs. Floating
# point on; apps that use them link build/lib/libjs.a before libmatrix.a.
JS_SOURCES = quickjs libregexp libunicode cutils dtoa
LIBC_SOURCES = libc math
JS_CFLAGS = $(filter-out -mno-80387 -Wall -Wextra,$(CFLAGS)) -w -nostdinc \
            -isystem "$(shell $(CC) -print-resource-dir)/include" -Iapps/lib/libc/include -Iapps/lib/quickjs \
            -DCONFIG_VERSION=\"$(shell cat apps/lib/quickjs/VERSION)\"
JS_OBJECTS = $(patsubst %,$(BUILD)/js/%.o,$(JS_SOURCES)) $(patsubst %,$(BUILD)/libc/%.o,$(LIBC_SOURCES))

$(BUILD)/js/%.o: apps/lib/quickjs/%.c
	@mkdir -p $(dir $@)
	$(CC) $(JS_CFLAGS) -c $< -o $@

$(BUILD)/libc/%.o: apps/lib/libc/%.c
	@mkdir -p $(dir $@)
	$(CC) $(JS_CFLAGS) -c $< -o $@

$(BUILD)/lib/libjs.a: $(JS_OBJECTS)
	@rm -f $@
	$(AR) rcs $@ $^

# Apps built with the C library and JavaScript.
JS_APPS = web

# Web: its document code and the browser objects scripts see (made from webdom_prelude.js).
$(BUILD)/apps/webdom_prelude.h: apps/webdom_prelude.js tools/js2c.py
	@mkdir -p $(dir $@)
	$(PYTHON) tools/js2c.py $< $@ webdom_prelude

$(BUILD)/apps/webdom.o: apps/webdom.c apps/webdom.h $(BUILD)/apps/webdom_prelude.h
	@mkdir -p $(dir $@)
	$(CC) $(JS_CFLAGS) -O2 -I$(BUILD)/apps -c $< -o $@

$(BUILD)/apps/web.app: $(BUILD)/apps/webdom.o
$(BUILD)/apps/web.app: APP_LIBS = $(BUILD)/apps/webdom.o $(BUILD)/lib/libjs.a
$(BUILD)/apps/web.o: apps/webdom.h
$(patsubst %,$(BUILD)/apps/%.o,$(JS_APPS)): CFLAGS := $(JS_CFLAGS) -Os
$(patsubst %,$(BUILD)/apps/%.app,$(JS_APPS)): $(BUILD)/lib/libjs.a

$(BUILD)/lib/libmatrix.a: $(LIB_OBJECTS)
	@rm -f $@
	$(AR) rcs $@ $^

$(BUILD)/apps/%.app: $(BUILD)/apps/start.o $(BUILD)/apps/%.o $(BUILD)/lib/libmatrix.a apps/app.ld
	$(LD) -flavor gnu -m elf_i386 -T apps/app.ld -nostdlib -o $(BUILD)/apps/$*.elf \
		$(BUILD)/apps/start.o $(BUILD)/apps/$*.o $(APP_LIBS) $(BUILD)/lib/libmatrix.a
	$(LD) -flavor gnu -m elf_i386 -T apps/app.ld -nostdlib --oformat binary -o $@ \
		$(BUILD)/apps/start.o $(BUILD)/apps/$*.o $(APP_LIBS) $(BUILD)/lib/libmatrix.a

.PHONY: all run clean reset-disk

all: $(IMAGE)

$(BUILD)/kernel/%.o: kernel/%.asm
	@mkdir -p $(dir $@)
	$(ASM) -f elf32 $< -o $@

# -MMD: each .o also gets a .d list of the headers it used, so changing a
# header (a struct in tls.h, say) rebuilds every file that uses it.
$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(C_OBJECTS): include/matrixos.h include/ui.h

$(BUILD)/kernel.elf: $(ASM_OBJECTS) $(C_OBJECTS) linker.ld
	$(LD) -flavor gnu -m elf_i386 -T linker.ld -nostdlib \
		-o $@ $(ASM_OBJECTS) $(C_OBJECTS)

$(BUILD)/kernel.bin: $(BUILD)/kernel.elf
	$(LD) -flavor gnu -m elf_i386 -T linker.ld -nostdlib --oformat binary \
		-o $@ $(ASM_OBJECTS) $(C_OBJECTS)

# The BIOS bridge: real-mode code the kernel copies to 0x6000 (USB sticks on real PCs).
$(BUILD)/bios.bin: boot/bios.asm
	@mkdir -p $(dir $@)
	$(ASM) -f bin $< -o $@

$(BUILD)/kernel/biosblob.o: $(BUILD)/bios.bin

$(BUILD)/stage2.bin: boot/stage2.asm
	@mkdir -p $(dir $@)
	$(ASM) -f bin $< -o $@

# The boot sector is told how many sectors to load (stage 2 + kernel)
# from the real size of kernel.bin, so it can never fall out of sync.
# The boot sector loads stage 2; stage 2 reads the kernel's size from
# its header and loads it to 1MB. The kernel sits on the disk from sector 5
# up to the wallpapers at sector 2048.
$(BUILD)/boot.bin: boot/boot.asm $(BUILD)/kernel.bin
	@mkdir -p $(dir $@)
	@test $$(( 1 + $(STAGE2_SECTORS) + ( $$(wc -c < $(BUILD)/kernel.bin) + 511 ) / 512 )) -le 2048 || \
		{ echo "Kernel too large for its place on the disk (sectors 5-2047)"; exit 1; }
	$(ASM) -f bin -DLOAD_SECTORS=$(STAGE2_SECTORS) boot/boot.asm -o $@

# The image is a 16MB hard disk:
#   sector 0          boot sector
#   sectors 1-4       stage 2
#   sectors 5-...     kernel (up to ~570KB: it's loaded below 640KB)
#   sector 1020       user account        sector 1021  settings
#   sectors 1024+     old MatrixFS 1 (copied into MatrixFS 2 on first boot)
#   sectors 2048+     wallpaper pack (assets/wallpapers.bin)
#   sector 13304      your account (until 4.9: sector 1020)
#   sector 13305      settings (until 4.9: sector 1021)
#   sectors 13312+    apps, 256 sectors (128KB) each (up to 8)
#   sectors 15360+    trusted root certificates for https (assets/roots.bin, up to 128KB)
#   sectors 15616+    system sounds (assets/sounds.bin, up to 384KB)
#   sectors 16384+    MatrixFS 2 (your saved files) - to the end of the disk
#
# Rebuilding only rewrites the boot code, kernel, apps, wallpapers, certificates and sounds, so
# the files and account you saved in MatrixOS survive a rebuild. An older,
# smaller disk is made bigger without losing anything.
# "make reset-disk" wipes everything.
DISK_SECTORS = 278528

$(IMAGE): $(BUILD)/boot.bin $(BUILD)/stage2.bin $(BUILD)/kernel.bin assets/wallpapers.bin $(BUILD)/Wallpapers.pack $(BUILD)/Icons.pack assets/roots.bin assets/sounds.bin $(APP_BINS)
	@if [ ! -f $(IMAGE) ]; then \
		dd if=/dev/zero of=$(IMAGE) bs=512 count=$(DISK_SECTORS) status=none; \
	elif [ $$(wc -c < $(IMAGE)) -lt $$(( $(DISK_SECTORS) * 512 )) ]; then \
		echo "Making $(IMAGE) bigger ($$(( $(DISK_SECTORS) / 2048 )) MB), keeping your files"; \
		dd if=/dev/zero of=$(IMAGE) bs=512 count=0 seek=$(DISK_SECTORS) status=none; \
	fi
	dd if=$(BUILD)/boot.bin of=$(IMAGE) conv=notrunc status=none
	dd if=$(BUILD)/stage2.bin of=$(IMAGE) bs=512 seek=1 conv=notrunc status=none
	dd if=$(BUILD)/kernel.bin of=$(IMAGE) bs=512 seek=$$(( 1 + $(STAGE2_SECTORS) )) conv=notrunc status=none
	dd if=assets/wallpapers.bin of=$(IMAGE) bs=512 seek=2048 conv=notrunc status=none
	dd if=/dev/zero of=$(IMAGE) bs=512 seek=15360 count=256 conv=notrunc status=none
	dd if=assets/roots.bin of=$(IMAGE) bs=512 seek=15360 conv=notrunc status=none
	dd if=/dev/zero of=$(IMAGE) bs=512 seek=15616 count=768 conv=notrunc status=none
	dd if=assets/sounds.bin of=$(IMAGE) bs=512 seek=15616 conv=notrunc status=none
	@$(PYTHON) tools/mfs.py mkdir $(IMAGE) /System >/dev/null 2>&1; \
	$(PYTHON) tools/mfs.py mkdir $(IMAGE) /System/Apps >/dev/null 2>&1; \
	slot=0; for app in $(APP_BINS); do \
		dd if=/dev/zero of=$(IMAGE) bs=512 seek=$$(( $(APP_SLOT_SECTOR) + slot * 256 )) count=256 conv=notrunc status=none; \
		if [ $$(wc -c < $$app) -le 131072 ]; then \
			dd if=$$app of=$(IMAGE) bs=512 seek=$$(( $(APP_SLOT_SECTOR) + slot * 256 )) conv=notrunc status=none; \
		else \
			name=$$(basename $$app .app); \
			$(PYTHON) tools/mfs.py put $(IMAGE) $$app /System/Apps/$$(echo $$name | cut -c1 | tr a-z A-Z)$$(echo $$name | cut -c2-).app >/dev/null; \
		fi; \
		slot=$$((slot + 1)); \
	done
	@python3 tools/mfs.py mkdir $(IMAGE) /System/Fonts >/dev/null 2>&1; \
	for f in assets/fonts/*.ttf; do python3 tools/mfs.py put $(IMAGE) $$f /System/Fonts/$$(basename $$f) >/dev/null; done
	@python3 tools/mfs.py put $(IMAGE) $(BUILD)/Wallpapers.pack /System/Wallpapers.pack >/dev/null 2>&1 || echo "(start MatrixOS once, then make again to add /System/Wallpapers.pack)"
	@python3 tools/mfs.py put $(IMAGE) $(BUILD)/Icons.pack /System/Icons.pack >/dev/null 2>&1 || echo "(start MatrixOS once, then make again to add /System/Icons.pack)"
	@echo "Built $(IMAGE)"

# The sharp wallpapers and the app icons live in MatrixFS (/System).
$(BUILD)/Wallpapers.pack: tools/make_wallpapers.py $(wildcard assets/wallpapers/*.jpg)
	$(PYTHON) tools/make_wallpapers.py --hd-only

$(BUILD)/Icons.pack: tools/make_icon_pack.py $(wildcard assets/icons/*.png)
	$(PYTHON) tools/make_icon_pack.py

# Sound: a Sound Blaster 16 card. AUDIO picks QEMU's audio backend:
# dsound (Windows), coreaudio (macOS), pa or alsa (Linux).
AUDIO ?= dsound

run: $(IMAGE)
	$(QEMU) -drive file=$(IMAGE),format=raw -rtc base=localtime -m 256 \
		-audiodev $(AUDIO),id=snd0 -device sb16,audiodev=snd0 -machine pcspk-audiodev=snd0 \
		-nic user,model=e1000

reset-disk:
	rm -f $(IMAGE)
	$(MAKE) $(IMAGE)

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)

clean:
	rm -rf $(BUILD)
