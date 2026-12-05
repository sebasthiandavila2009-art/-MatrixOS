# MatrixOS Build System
# Version 0.8

ASM = nasm
CC = clang
# Use ld.lld from PATH (Linux/WSL, or macOS with lld on PATH); fall back to Homebrew.
# (LD is a built-in make variable, so test its origin instead of using ?=.)
ifeq ($(origin LD),default)
LD = $(shell command -v ld.lld || echo "$$(brew --prefix lld)/bin/ld.lld")
endif

QEMU ?= qemu-system-i386

CFLAGS = -target i386-unknown-none -m32 -std=gnu11 \
         -ffreestanding -fno-builtin -nostdlib \
         -fno-stack-protector -fno-pic -fno-pie \
         -mno-sse -mno-sse2 -mno-mmx -mno-80387 \
         -O2 -fno-strict-aliasing -Wall -Wextra -Wno-unused-function

BUILD = build
IMAGE = $(BUILD)/matrixos.img

C_SOURCES = kernel/kernel.c kernel/matrixfs.c kernel/lib.c \
            kernel/idt.c kernel/timer.c kernel/rtc.c kernel/memory.c \
            kernel/sha256.c kernel/account.c \
            drivers/keyboard.c drivers/mouse.c drivers/graphics.c drivers/ata.c
C_OBJECTS = $(patsubst %.c,$(BUILD)/%.o,$(C_SOURCES))

.PHONY: all run clean reset-disk

all: $(IMAGE)

# The bootloader is told how many sectors to load from the real size of
# kernel.bin, so it can never fall out of sync with the kernel.
$(BUILD)/boot.bin: boot/boot.asm $(BUILD)/kernel.bin
	@mkdir -p $(dir $@)
	$(ASM) -f bin -DKERNEL_SECTORS=$$(( ( $$(wc -c < $(BUILD)/kernel.bin) + 511 ) / 512 )) \
		boot/boot.asm -o $@

$(BUILD)/kernel/entry.o: kernel/entry.asm
	@mkdir -p $(dir $@)
	$(ASM) -f elf32 $< -o $@

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/kernel/interrupts.o: kernel/interrupts.asm
	@mkdir -p $(dir $@)
	$(ASM) -f elf32 $< -o $@

# entry.o must be first: the bootloader jumps to the first byte.
ASM_OBJECTS = $(BUILD)/kernel/entry.o $(BUILD)/kernel/interrupts.o

$(BUILD)/kernel.elf: $(ASM_OBJECTS) $(C_OBJECTS) linker.ld
	$(LD) -flavor gnu -m elf_i386 -T linker.ld -nostdlib \
		-o $@ $(ASM_OBJECTS) $(C_OBJECTS)

$(BUILD)/kernel.bin: $(BUILD)/kernel.elf
	$(LD) -flavor gnu -m elf_i386 -T linker.ld -nostdlib --oformat binary \
		-o $@ $(ASM_OBJECTS) $(C_OBJECTS)

# C files depend on the shared headers.
$(C_OBJECTS): include/matrixos.h include/logo.h

# The image is an 8MB hard disk:
#   sector 0        boot sector
#   sectors 1-1000  kernel
#   sector 1024+    MatrixFS (your saved files)
#
# Rebuilding only rewrites the boot sector and kernel, so files you
# saved in MatrixOS survive a rebuild. "make reset-disk" wipes them.
DISK_SECTORS = 16384

$(IMAGE): $(BUILD)/boot.bin $(BUILD)/kernel.bin
	@test -f $(IMAGE) || dd if=/dev/zero of=$(IMAGE) bs=512 count=$(DISK_SECTORS) status=none
	dd if=$(BUILD)/boot.bin of=$(IMAGE) conv=notrunc status=none
	dd if=$(BUILD)/kernel.bin of=$(IMAGE) bs=512 seek=1 conv=notrunc status=none
	@echo "Built $(IMAGE)"

run: $(IMAGE)
	$(QEMU) -drive file=$(IMAGE),format=raw -rtc base=localtime

reset-disk:
	rm -f $(IMAGE)
	$(MAKE) $(IMAGE)

clean:
	rm -rf $(BUILD)
