/*
 * HorizonOS v1.0 "Aurora"
 * include/kheap.h — Динамическая куча ядра (Kernel Heap Allocator)
 *
 * Аллокатор на двусвязном списке блоков с автоматическим расширением
 * через VMM/PMM и объединением (coalescing) соседних свободных чанков.
 */

#ifndef HORIZON_KHEAP_H
#define HORIZON_KHEAP_H

#include "types.h"

/* Виртуальная область кучи ядра: 0x40000000 .. 0x58000000 (до 384 МБ) */
#define KHEAP_START        0x40000000u
#define KHEAP_INITIAL_SIZE (4u * 1024u * 1024u)   /* Стартовый размер: 4 МБ */
#define KHEAP_MAX_SIZE     (384u * 1024u * 1024u) /* Потолок роста: 384 МБ */

typedef struct {
    uint32_t total_size;
    uint32_t used_size;
    uint32_t free_size;
    uint32_t block_count;
    uint32_t free_block_count;
} kheap_stats_t;

/* Инициализация кучи ядра (после pmm_init и vmm_init). */
void kheap_init(void);

/* Стандартные функции выделения и освобождения памяти ядра. */
void *kmalloc(size_t size);
void *kcalloc(size_t count, size_t size);
void *krealloc(void *ptr, size_t new_size);
void  kfree(void *ptr);

/* Диагностическая статистика кучи (для команды mem и System Monitor). */
void kheap_get_stats(kheap_stats_t *stats);

#endif /* HORIZON_KHEAP_H */
