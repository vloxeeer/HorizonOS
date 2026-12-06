/*
 * HorizonOS v1.0 "Aurora"
 * include/gdt.h — Global Descriptor Table (GDT) и Task State Segment (TSS)
 *
 * В x86 Protected Mode сегментация всё ещё обязательна как базовый слой
 * перед страничной адресацией: CPU берёт селектор из CS/DS/SS, находит
 * дескриптор в GDT и проверяет базу, лимит и уровень привилегий (DPL).
 *
 * Мы используем плоскую модель памяти (Flat Memory Model):
 * все сегменты кода и данных начинаются с 0x00000000 и имеют лимит 4 ГБ.
 * Реальное разделение и защита памяти затем обеспечиваются через VMM (Paging).
 *
 * Структура GDT HorizonOS (6 записей):
 *   0x00 (индекс 0) — Null Descriptor (обязателен по спецификации x86)
 *   0x08 (индекс 1) — Kernel Code  (Ring 0, RX, 0..4 ГБ)
 *   0x10 (индекс 2) — Kernel Data  (Ring 0, RW, 0..4 ГБ)
 *   0x18 (индекс 3) — User Code    (Ring 3, RX, 0..4 ГБ — задел под userland)
 *   0x20 (индекс 4) — User Data    (Ring 3, RW, 0..4 ГБ — задел под userland)
 *   0x28 (индекс 5) — TSS          (Task State Segment для стека Ring 0)
 */

#ifndef HORIZON_GDT_H
#define HORIZON_GDT_H

#include "types.h"

/* Селекторы сегментов (смещение в таблице GDT в байтах | RPL) */
#define GDT_NULL_SEL        0x00u
#define GDT_KERNEL_CODE_SEL 0x08u
#define GDT_KERNEL_DATA_SEL 0x10u
#define GDT_USER_CODE_SEL   0x18u
#define GDT_USER_DATA_SEL   0x20u
#define GDT_TSS_SEL         0x28u

/* Количество дескрипторов в GDT */
#define GDT_ENTRY_COUNT     6u

/* Одна запись GDT (8 байт, формат строго фиксирован аппаратурой x86) */
typedef struct {
    uint16_t limit_low;   /* Биты 0..15 лимита сегмента */
    uint16_t base_low;    /* Биты 0..15 базового адреса */
    uint8_t  base_middle; /* Биты 16..23 базового адреса */
    uint8_t  access;      /* Байт доступа: P, DPL, S, Type */
    uint8_t  granularity; /* Флаги G, D/B, L, AVL + биты 16..19 лимита */
    uint8_t  base_high;   /* Биты 24..31 базового адреса */
} __attribute__((packed)) gdt_entry_t;

/* Регистр GDTR — передаётся инструкции LGDT */
typedef struct {
    uint16_t limit;       /* Размер таблицы GDT в байтах минус 1 */
    uint32_t base;        /* Линейный адрес начала массива GDT */
} __attribute__((packed)) gdt_ptr_t;

/* Аппаратный Task State Segment (104 байта для 32-битного x86).
 * При переключении из Ring 3 в Ring 0 процессор автоматически загружает
 * SS0 и ESP0 из TSS, чтобы не использовать пользовательский стек. */
typedef struct {
    uint32_t prev_tss;
    uint32_t esp0;        /* Стек ядра при входе из Ring 3 */
    uint32_t ss0;         /* Селектор стека ядра (0x10) */
    uint32_t esp1;
    uint32_t ss1;
    uint32_t esp2;
    uint32_t ss2;
    uint32_t cr3;
    uint32_t eip;
    uint32_t eflags;
    uint32_t eax;
    uint32_t ecx;
    uint32_t edx;
    uint32_t ebx;
    uint32_t esp;
    uint32_t ebp;
    uint32_t esi;
    uint32_t edi;
    uint32_t es;
    uint32_t cs;
    uint32_t ss;
    uint32_t ds;
    uint32_t fs;
    uint32_t gs;
    uint32_t ldt;
    uint16_t trap;
    uint16_t iomap_base;
} __attribute__((packed)) tss_entry_t;

/* Инициализация GDT и TSS, перезагрузка сегментных регистров. */
void gdt_init(void);

/* Обновление ESP0 в TSS (используется при переключении задач). */
void tss_set_kernel_stack(uint32_t esp0);

#endif /* HORIZON_GDT_H */
