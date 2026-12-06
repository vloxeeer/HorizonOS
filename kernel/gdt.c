/*
 * HorizonOS v1.0 "Aurora"
 * kernel/gdt.c — Настройка Global Descriptor Table и Task State Segment
 */

#include "gdt.h"
#include "string.h"

/* Таблица из 6 дескрипторов и указатель GDTR */
static gdt_entry_t gdt_entries[GDT_ENTRY_COUNT];
static gdt_ptr_t   gdt_ptr;
static tss_entry_t tss_entry;

/* Начальный стек ядра из boot/boot.asm (нужен как базовый esp0 для TSS) */
extern uint8_t stack_top[];

/*
 * gdt_set_gate — заполняет один 8-байтовый дескриптор GDT.
 */
static void gdt_set_gate(uint32_t index, uint32_t base, uint32_t limit,
                         uint8_t access, uint8_t gran)
{
    gdt_entries[index].base_low    = (uint16_t)(base & 0xFFFFu);
    gdt_entries[index].base_middle = (uint8_t)((base >> 16) & 0xFFu);
    gdt_entries[index].base_high   = (uint8_t)((base >> 24) & 0xFFu);

    gdt_entries[index].limit_low   = (uint16_t)(limit & 0xFFFFu);
    gdt_entries[index].granularity = (uint8_t)(((limit >> 16) & 0x0Fu) |
                                               (gran & 0xF0u));
    gdt_entries[index].access      = access;
}

/*
 * gdt_write_tss — настраивает сегмент TSS (индекс 5, селектор 0x28).
 */
static void gdt_write_tss(uint32_t index, uint16_t ss0, uint32_t esp0)
{
    uint32_t base  = (uint32_t)(uintptr_t)&tss_entry;
    uint32_t limit = sizeof(tss_entry_t) - 1u;

    /* Байт доступа 0x89: Present=1, DPL=0, S=0 (системный), Type=9 (32-bit TSS) */
    gdt_set_gate(index, base, limit, 0x89u, 0x00u);

    memset(&tss_entry, 0, sizeof(tss_entry_t));
    tss_entry.ss0        = ss0;
    tss_entry.esp0       = esp0;
    tss_entry.cs         = GDT_KERNEL_CODE_SEL | 0x03u;
    tss_entry.ss         = GDT_KERNEL_DATA_SEL | 0x03u;
    tss_entry.ds         = GDT_KERNEL_DATA_SEL | 0x03u;
    tss_entry.es         = GDT_KERNEL_DATA_SEL | 0x03u;
    tss_entry.fs         = GDT_KERNEL_DATA_SEL | 0x03u;
    tss_entry.gs         = GDT_KERNEL_DATA_SEL | 0x03u;
    /* Карта портов I/O отключена: iomap_base указывает за пределы TSS */
    tss_entry.iomap_base = (uint16_t)sizeof(tss_entry_t);
}

/*
 * gdt_flush — загружает GDTR и перезагружает CS через дальний прыжок (far jmp),
 * а также все регистры данных значением GDT_KERNEL_DATA_SEL (0x10).
 */
static void gdt_flush(uint32_t gdt_ptr_addr)
{
    __asm__ volatile (
        "lgdt (%0)\n\t"
        "mov $0x10, %%ax\n\t"
        "mov %%ax, %%ds\n\t"
        "mov %%ax, %%es\n\t"
        "mov %%ax, %%fs\n\t"
        "mov %%ax, %%gs\n\t"
        "mov %%ax, %%ss\n\t"
        "ljmp $0x08, $1f\n\t"
        "1:\n\t"
        :
        : "r"(gdt_ptr_addr)
        : "eax", "memory"
    );
}

/*
 * tss_flush — загружает регистр задачи TR селектором TSS (0x28).
 */
static void tss_flush(void)
{
    __asm__ volatile (
        "mov $0x28, %%ax\n\t"
        "ltr %%ax\n\t"
        :
        :
        : "eax", "memory"
    );
}

void gdt_init(void)
{
    gdt_ptr.limit = (uint16_t)(sizeof(gdt_entries) - 1u);
    gdt_ptr.base  = (uint32_t)(uintptr_t)&gdt_entries[0];

    /* 0x00: Нулевой дескриптор */
    gdt_set_gate(0, 0, 0, 0, 0);

    /* 0x08: Kernel Code (P=1, DPL=0, S=1, Code RX: 0x9A; G=1, 32-bit: 0xCF) */
    gdt_set_gate(1, 0x00000000u, 0x000FFFFFu, 0x9Au, 0xCFu);

    /* 0x10: Kernel Data (P=1, DPL=0, S=1, Data RW: 0x92; G=1, 32-bit: 0xCF) */
    gdt_set_gate(2, 0x00000000u, 0x000FFFFFu, 0x92u, 0xCFu);

    /* 0x18: User Code (P=1, DPL=3, S=1, Code RX: 0xFA; G=1, 32-bit: 0xCF) */
    gdt_set_gate(3, 0x00000000u, 0x000FFFFFu, 0xFAu, 0xCFu);

    /* 0x20: User Data (P=1, DPL=3, S=1, Data RW: 0xF2; G=1, 32-bit: 0xCF) */
    gdt_set_gate(4, 0x00000000u, 0x000FFFFFu, 0xF2u, 0xCFu);

    /* 0x28: TSS со стеком ядра */
    gdt_write_tss(5, GDT_KERNEL_DATA_SEL, (uint32_t)(uintptr_t)stack_top);

    /* Применяем новую GDT и активируем TSS */
    gdt_flush((uint32_t)(uintptr_t)&gdt_ptr);
    tss_flush();
}

void tss_set_kernel_stack(uint32_t esp0)
{
    tss_entry.esp0 = esp0;
}
