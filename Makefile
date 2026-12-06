# ============================================================================
# HorizonOS 2.0.0 "Aurora Fluent Edition" — Makefile
# ============================================================================

ifeq ($(shell which i686-elf-gcc 2>/dev/null),)
    CC := gcc
    LD := ld
else
    CC := i686-elf-gcc
    LD := i686-elf-ld
endif

NASM          := nasm
GRUB_MKRESCUE := grub-mkrescue
QEMU          := qemu-system-i386

KVM_FLAG := $(shell [ -r /dev/kvm ] && [ -w /dev/kvm ] && echo "-enable-kvm")

COMMON_CFLAGS := -std=gnu11 -m32 -ffreestanding -fno-builtin -fno-stack-protector \
                 -fno-pic -fno-pie -mno-red-zone -Wall -Wextra -Werror -O3 -g -Iinclude

# Ядро, драйверы и сеть не трогают XMM в обработчиках IRQ
KERNEL_CFLAGS := $(COMMON_CFLAGS) -mno-sse -mno-mmx
# Графика и GUI-приложения используют SSE2-оптимизации
GUI_CFLAGS    := $(COMMON_CFLAGS) -msse2 -mfpmath=sse

ASFLAGS := -f elf32
LDFLAGS := -m elf_i386 -T linker.ld --no-warn-mismatch

CORE_C_SOURCES := $(wildcard kernel/*.c drivers/*.c net/*.c)
GUI_C_SOURCES  := $(wildcard gui/*.c apps/*.c)
ASM_SOURCES    := $(wildcard boot/*.asm)

CORE_OBJECTS := $(CORE_C_SOURCES:.c=.o)
GUI_OBJECTS  := $(GUI_C_SOURCES:.c=.o)
ASM_OBJECTS  := $(ASM_SOURCES:.asm=.o)
ALL_OBJECTS  := $(CORE_OBJECTS) $(GUI_OBJECTS) $(ASM_OBJECTS)

KERNEL  := HorizonOS.elf
ISO     := HorizonOS-2.0.0.iso
ISO_DIR := iso

all: $(KERNEL)

$(KERNEL): $(ALL_OBJECTS) linker.ld
	@echo "  LD      $@"
	$(LD) $(LDFLAGS) -o $@ $(ALL_OBJECTS)

kernel/%.o: kernel/%.c
	@echo "  CC      $@"
	$(CC) $(KERNEL_CFLAGS) -c $< -o $@

drivers/%.o: drivers/%.c
	@echo "  CC      $@"
	$(CC) $(KERNEL_CFLAGS) -c $< -o $@

net/%.o: net/%.c
	@echo "  CC      $@"
	$(CC) $(KERNEL_CFLAGS) -c $< -o $@

gui/%.o: gui/%.c
	@echo "  CC+SSE2 $@"
	$(CC) $(GUI_CFLAGS) -c $< -o $@

apps/%.o: apps/%.c
	@echo "  CC+SSE2 $@"
	$(CC) $(GUI_CFLAGS) -c $< -o $@

boot/%.o: boot/%.asm
	@echo "  NASM    $@"
	$(NASM) $(ASFLAGS) $< -o $@

iso: $(KERNEL)
	@echo "  ISO     $(ISO)"
	mkdir -p $(ISO_DIR)/boot
	cp $(KERNEL) $(ISO_DIR)/boot/HorizonOS.elf
	$(GRUB_MKRESCUE) -o $(ISO) $(ISO_DIR)
	@echo "Built $(ISO) successfully."

run: iso
	$(QEMU) -m 512M -vga std -boot d -cdrom $(ISO) \
		-device sb16 -netdev user,id=net0 -device rtl8139,netdev=net0 $(KVM_FLAG)

run-debug: iso
	$(QEMU) -m 512M -vga std -boot d -cdrom $(ISO) -serial stdio \
		-device sb16 -netdev user,id=net0 -device rtl8139,netdev=net0 $(KVM_FLAG)

clean:
	rm -f $(ALL_OBJECTS) $(KERNEL) $(ISO) $(ISO_DIR)/boot/HorizonOS.elf

.PHONY: all iso run run-debug clean
