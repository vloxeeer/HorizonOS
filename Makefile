# ============================================================================
# HorizonOS v1.0 "Aurora" — Makefile
# ============================================================================
# Цели:
#   make            — собрать ядро (HorizonOS.elf)
#   make iso        — собрать загрузочный образ HorizonOS.iso (GRUB2)
#   make run        — запустить в QEMU (автоопределение KVM)
#   make run-debug  — QEMU с -serial stdio (лог COM1 в консоль хоста)
#   make run-vbox   — подсказка по запуску в VirtualBox (см. Фазу 6)
#   make clean      — удалить все артефакты сборки
#   make help       — список целей
#
# Кросс-компилятор: i686-elf-gcc (если установлен) или хостовый gcc
# с -m32. Установка зависимостей: scripts/setup_env.sh.
# ============================================================================

# --- Компилятор и инструменты --------------------------------------------
ifeq ($(shell which i686-elf-gcc 2>/dev/null),)
    CC      := gcc
    LD      := ld
    OBJDUMP := objdump
else
    CC      := i686-elf-gcc
    LD      := i686-elf-ld
    OBJDUMP := i686-elf-objdump
endif

NASM          := nasm
XORRISO       := xorriso
GRUB_MKRESCUE := grub-mkrescue
QEMU          := qemu-system-i386

# Автоматически включаем KVM, если /dev/kvm доступен (на WSL2/CI — без KVM)
KVM_FLAG := $(shell [ -r /dev/kvm ] && [ -w /dev/kvm ] && echo "-enable-kvm")

# --- Флаги компиляции C ----------------------------------------------------
# -m32                 — 32-битный код (x86 Protected Mode)
# -ffreestanding       — без libc и стандартного стартапа
# -fno-builtin         — без подстановки встроенных memcpy/memset от GCC
# -fno-stack-protector — без stack canary (в ядре нет __stack_chk_fail)
# -fno-pic -fno-pie    — фиксированный базовый адрес 0x100000
# -mno-red-zone        — запретить red zone (безопасно для прерываний)
# -mno-sse -mno-mmx    — не генерировать SSE/MMX в общем коде ядра и IRQ
# -Wall -Wextra -Werror— строгая проверка: ни одного предупреждения
CFLAGS := -std=gnu11 -m32 -ffreestanding -fno-builtin -fno-stack-protector \
          -fno-pic -fno-pie -mno-red-zone -mno-sse -mno-mmx \
          -Wall -Wextra -Werror -O2 -g -Iinclude

# --- Флаги ассемблера NASM -------------------------------------------------
ASFLAGS := -f elf32

# --- Флаги линковки --------------------------------------------------------
LDFLAGS := -m elf_i386 -T linker.ld --no-warn-mismatch

# --- Исходники -------------------------------------------------------------
C_SOURCES   := $(wildcard kernel/*.c drivers/*.c gui/*.c)
ASM_SOURCES := $(wildcard boot/*.asm)

C_OBJECTS   := $(C_SOURCES:.c=.o)
ASM_OBJECTS := $(ASM_SOURCES:.asm=.o)

KERNEL  := HorizonOS.elf
ISO     := HorizonOS.iso
ISO_DIR := iso

# --- Правила сборки --------------------------------------------------------

all: $(KERNEL)

$(KERNEL): $(C_OBJECTS) $(ASM_OBJECTS) linker.ld
	@echo "  LD      $@"
	$(LD) $(LDFLAGS) -o $@ $(C_OBJECTS) $(ASM_OBJECTS)

%.o: %.c
	@echo "  CC      $@"
	$(CC) $(CFLAGS) -c $< -o $@

%.o: %.asm
	@echo "  NASM    $@"
	$(NASM) $(ASFLAGS) $< -o $@

# --- ISO-образ (GRUB2, BIOS-загрузка) --------------------------------------
iso: $(KERNEL)
	@echo "  ISO     $(ISO)"
	mkdir -p $(ISO_DIR)/boot
	cp $(KERNEL) $(ISO_DIR)/boot/HorizonOS.elf
	$(GRUB_MKRESCUE) -o $(ISO) $(ISO_DIR)
	@echo "Готово: $(ISO) — загрузите его в VirtualBox/QEMU или запишите на USB."

# --- Запуск в QEMU ---------------------------------------------------------
run: iso
	$(QEMU) -m 64M -vga std -boot d -cdrom $(ISO) $(KVM_FLAG)

run-debug: iso
	$(QEMU) -m 64M -vga std -boot d -cdrom $(ISO) -serial stdio $(KVM_FLAG)

run-vbox:
	@echo "VirtualBox: создайте ВМ (Other/Unknown, 32-bit), подключите $(ISO)"
	@echo "как CD-ROM, видеопамять 64 МБ, графический контроллер VBoxVGA / VMSVGA,"
	@echo "мышь PS/2, звук PC Speaker. Подробно — Фаза 6, раздел VirtualBox."

# --- Очистка ---------------------------------------------------------------
clean:
	rm -f $(C_OBJECTS) $(ASM_OBJECTS) $(KERNEL) $(ISO)
	rm -f $(ISO_DIR)/boot/HorizonOS.elf
	@echo "Очищено."

help:
	@echo "HorizonOS — цели Makefile:"
	@echo "  make           — собрать ядро HorizonOS.elf"
	@echo "  make iso       — собрать HorizonOS.iso (GRUB2)"
	@echo "  make run       — запустить в QEMU"
	@echo "  make run-debug — QEMU + лог COM1 в консоль"
	@echo "  make run-vbox  — подсказка по VirtualBox"
	@echo "  make clean     — удалить артефакты"
	@echo "  make help      — этот список"

.PHONY: all iso run run-debug run-vbox clean help
