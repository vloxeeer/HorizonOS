/*
 * HorizonOS v1.0 "Aurora"
 * include/pmm.h — Physical Memory Manager (менеджер физических страниц)
 *
 * Отслеживает всю доступную физическую ОЗУ (страницы по 4096 байт)
 * с помощью битовой карты (bitmap):
 *   0 — страница свободна;
 *   1 — страница занята (ядро, BIOS, MMIO или выделена VMM/куче).
 */

#ifndef HORIZON_PMM_H
#define HORIZON_PMM_H

#include "types.h"
#include "multiboot.h"

/* Статическая битовая карта на 4 ГБ / 4 КБ = 1 048 576 страниц = 128 КБ */
#define PMM_MAX_PAGES   1048576u
#define PMM_BITMAP_SIZE (PMM_MAX_PAGES / 8u)

/* Инициализация PMM по карте памяти Multiboot от GRUB2. */
void pmm_init(const multiboot_info_t *mbi);

/* Выделить/освободить один физический блок (4096 байт). Возвращает физ. адрес или 0. */
uint32_t pmm_alloc_block(void);
void     pmm_free_block(uint32_t phys_addr);

/* Выделить/освободить несколько смежных физических блоков. */
uint32_t pmm_alloc_blocks(size_t count);
void     pmm_free_blocks(uint32_t phys_addr, size_t count);

/* Явная пометка региона памяти как занятого или свободного. */
void pmm_mark_region_used(uint32_t base, uint32_t size);
void pmm_mark_region_free(uint32_t base, uint32_t size);

/* Статистика физической памяти (в байтах и блоках). */
uint32_t pmm_get_total_memory(void);
uint32_t pmm_get_used_memory(void);
uint32_t pmm_get_free_memory(void);
uint32_t pmm_get_total_blocks(void);
uint32_t pmm_get_used_blocks(void);

#endif /* HORIZON_PMM_H */
