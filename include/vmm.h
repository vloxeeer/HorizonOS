/*
 * HorizonOS v1.0 "Aurora"
 * include/vmm.h — Virtual Memory Manager (страничная адресация x86 Paging)
 *
 * Реализует двухуровневую таблицу страниц x86 (4 КБ страницы):
 *   Page Directory (1024 записи * 4 байта = 4 КБ, выровнено на 4 КБ)
 *     -> Page Table (1024 записи * 4 байта = 4 КБ, выровнено на 4 КБ)
 *       -> Физическая страница 4096 байт.
 */

#ifndef HORIZON_VMM_H
#define HORIZON_VMM_H

#include "types.h"
#include "multiboot.h"

/* Флаги записей Page Directory (PDE) и Page Table (PTE) */
#define VMM_FLAG_PRESENT       (1u << 0)  /* Страница присутствует в ОЗУ */
#define VMM_FLAG_WRITABLE      (1u << 1)  /* Разрешена запись (RW) */
#define VMM_FLAG_USER          (1u << 2)  /* Доступна из Ring 3 (User) */
#define VMM_FLAG_WRITETHROUGH  (1u << 3)
#define VMM_FLAG_NOCACHE       (1u << 4)  /* Отключить кэш (полезно для MMIO) */

#define VMM_ENTRIES_PER_TABLE  1024u

typedef struct {
    uint32_t entries[VMM_ENTRIES_PER_TABLE];
} __attribute__((aligned(PAGE_SIZE))) page_table_t;

typedef struct {
    uint32_t entries[VMM_ENTRIES_PER_TABLE];
} __attribute__((aligned(PAGE_SIZE))) page_directory_t;

/* Инициализация VMM: identity-маппинг ОЗУ, ядра и LFB, включение CR0.PG. */
void vmm_init(const multiboot_info_t *mbi);

/* Отобразить виртуальную страницу virt на физическую phys с заданными флагами. */
bool vmm_map_page(uint32_t virt, uint32_t phys, uint32_t flags);

/* Отобразить непрерывный диапазон виртуальных адресов. */
bool vmm_map_region(uint32_t virt, uint32_t phys, uint32_t size, uint32_t flags);

/* Удалить отображение виртуальной страницы и сбросить TLB. */
void vmm_unmap_page(uint32_t virt);

/* Получить физический адрес по виртуальному (0 если не отображён). */
uint32_t vmm_get_phys_addr(uint32_t virt);

/* Инвалидация одной записи TLB (INVLPG). */
void vmm_invlpg(uint32_t virt);

/* Активировать Page Directory (загрузить CR3). */
void vmm_switch_directory(page_directory_t *dir);

page_directory_t *vmm_get_kernel_directory(void);

#endif /* HORIZON_VMM_H */
