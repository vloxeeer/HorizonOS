/*
 * HorizonOS v1.0 "Aurora"
 * kernel/pmm.c — Битовый менеджер физических страниц (4 КБ)
 */

#include "pmm.h"
#include "string.h"
#include "serial.h"

/* Символы границ ядра из linker.ld */
extern uint8_t kernel_start[];
extern uint8_t _end[];

/* Битовая карта в .bss (128 КБ, в ELF-файле на диске места не занимает) */
static uint8_t  pmm_bitmap[PMM_BITMAP_SIZE];
static uint32_t pmm_total_blocks = 0;
static uint32_t pmm_used_blocks  = 0;
static uint32_t pmm_max_usable_bytes = 0;

static inline void bitmap_set(uint32_t bit)
{
    if (bit < PMM_MAX_PAGES) {
        pmm_bitmap[bit >> 3] |= (uint8_t)(1u << (bit & 7u));
    }
}

static inline void bitmap_clear(uint32_t bit)
{
    if (bit < PMM_MAX_PAGES) {
        pmm_bitmap[bit >> 3] &= (uint8_t)~(1u << (bit & 7u));
    }
}

static inline bool bitmap_test(uint32_t bit)
{
    if (bit >= PMM_MAX_PAGES) {
        return true;
    }
    return (pmm_bitmap[bit >> 3] & (1u << (bit & 7u))) != 0u;
}

void pmm_mark_region_free(uint32_t base, uint32_t size)
{
    uint32_t start_page = ALIGN_UP(base, PAGE_SIZE) / PAGE_SIZE;
    uint32_t end_addr;
    uint32_t end_page;
    uint32_t p;

    if (size == 0u) {
        return;
    }

    /* Защита от переполнения 32-битной арифметики на границе 4 ГБ */
    if (base > UINT32_MAX - size) {
        end_addr = UINT32_MAX;
    } else {
        end_addr = base + size;
    }
    end_page = ALIGN_DOWN(end_addr, PAGE_SIZE) / PAGE_SIZE;

    if (end_page > PMM_MAX_PAGES) {
        end_page = PMM_MAX_PAGES;
    }

    for (p = start_page; p < end_page; p++) {
        if (bitmap_test(p)) {
            bitmap_clear(p);
            if (pmm_used_blocks > 0u) {
                pmm_used_blocks--;
            }
        }
    }
}

void pmm_mark_region_used(uint32_t base, uint32_t size)
{
    uint32_t start_page = ALIGN_DOWN(base, PAGE_SIZE) / PAGE_SIZE;
    uint32_t end_addr;
    uint32_t end_page;
    uint32_t p;

    if (size == 0u) {
        return;
    }

    if (base > UINT32_MAX - size) {
        end_addr = UINT32_MAX;
    } else {
        end_addr = base + size;
    }
    end_page = ALIGN_UP(end_addr, PAGE_SIZE) / PAGE_SIZE;

    if (end_page > PMM_MAX_PAGES) {
        end_page = PMM_MAX_PAGES;
    }

    for (p = start_page; p < end_page; p++) {
        if (!bitmap_test(p)) {
            bitmap_set(p);
            pmm_used_blocks++;
        }
    }
}

void pmm_init(const multiboot_info_t *mbi)
{
    uint32_t kernel_phys_start = (uint32_t)(uintptr_t)kernel_start;
    uint32_t kernel_phys_end   = (uint32_t)(uintptr_t)_end;
    uint32_t kernel_size       = kernel_phys_end - kernel_phys_start;
    uint32_t max_ram_addr      = 0u;

    /* Изначально считаем всю память занятой (1), чтобы случайно
     * не выделить зарезервированные BIOS/MMIO регионы. */
    memset(pmm_bitmap, 0xFF, sizeof(pmm_bitmap));
    pmm_total_blocks = PMM_MAX_PAGES;
    pmm_used_blocks  = PMM_MAX_PAGES;

    if (mbi != NULL && (mbi->flags & MB_INFO_MMAP) != 0u) {
        uint32_t offset = 0u;
        while (offset < mbi->mmap_length) {
            const multiboot_mmap_entry_t *entry =
                (const multiboot_mmap_entry_t *)(uintptr_t)(mbi->mmap_addr + offset);

            if (entry->type == MB_MMAP_TYPE_AVAILABLE && entry->addr < 0x100000000ULL) {
                uint64_t region_start = entry->addr;
                uint64_t region_end   = entry->addr + entry->len;

                /* В 32-битном ядре без PAE работаем до 4 ГБ (и ограничиваем 512 МБ
                 * для уверенного 1:1 маппинга в VMM). */
                if (region_end > 0x20000000ULL) {
                    region_end = 0x20000000ULL;
                }

                if (region_end > region_start) {
                    uint32_t len32 = (uint32_t)(region_end - region_start);
                    pmm_mark_region_free((uint32_t)region_start, len32);
                    if ((uint32_t)region_end > max_ram_addr) {
                        max_ram_addr = (uint32_t)region_end;
                    }
                }
            }

            if (entry->size == 0u) {
                break;
            }
            offset += entry->size + sizeof(uint32_t);
        }
    } else if (mbi != NULL && (mbi->flags & MB_INFO_MEMORY) != 0u) {
        /* Fallback по mem_upper, если карты mmap нет */
        uint32_t upper_bytes = mbi->mem_upper * 1024u;
        if (upper_bytes > 0x1FF00000u) {
            upper_bytes = 0x1FF00000u;
        }
        pmm_mark_region_free(0x100000u, upper_bytes);
        max_ram_addr = 0x100000u + upper_bytes;
    } else {
        /* Аварийный fallback: 32 МБ */
        pmm_mark_region_free(0x100000u, 31u * 1024u * 1024u);
        max_ram_addr = 32u * 1024u * 1024u;
    }

    if (max_ram_addr == 0u) {
        max_ram_addr = 32u * 1024u * 1024u;
    }
    pmm_max_usable_bytes = ALIGN_UP(max_ram_addr, PAGE_SIZE);
    pmm_total_blocks = pmm_max_usable_bytes / PAGE_SIZE;

    /* Пересчитаем реально свободные и занятые блоки в пределах доступной ОЗУ */
    pmm_used_blocks = 0u;
    {
        uint32_t p;
        for (p = 0u; p < pmm_total_blocks; p++) {
            if (bitmap_test(p)) {
                pmm_used_blocks++;
            }
        }
    }

    /* Защищаем первый мегабайт (BIOS, IVT, EBDA, VGA) и само ядро (+ .bss) */
    pmm_mark_region_used(0x00000000u, 0x00100000u);
    pmm_mark_region_used(kernel_phys_start, kernel_size);

    /* Защищаем структуру Multiboot и модули, если они лежат в свободной ОЗУ */
    if (mbi != NULL) {
        pmm_mark_region_used((uint32_t)(uintptr_t)mbi, sizeof(multiboot_info_t));
        if ((mbi->flags & MB_INFO_MMAP) != 0u && mbi->mmap_length > 0u) {
            pmm_mark_region_used(mbi->mmap_addr, mbi->mmap_length);
        }
        if ((mbi->flags & MB_INFO_FB) != 0u && mbi->framebuffer_addr < 0x100000000ULL) {
            uint32_t fb_size = mbi->framebuffer_pitch * mbi->framebuffer_height;
            pmm_mark_region_used((uint32_t)mbi->framebuffer_addr, fb_size);
        }
    }

    klog("[PMM] Physical RAM: %u MB (%u blocks total, %u used, %u free)\n",
         pmm_max_usable_bytes / (1024u * 1024u),
         pmm_total_blocks,
         pmm_used_blocks,
         pmm_total_blocks - pmm_used_blocks);
}

uint32_t pmm_alloc_block(void)
{
    uint32_t i;

    for (i = 0u; i < pmm_total_blocks; i++) {
        if (!bitmap_test(i)) {
            bitmap_set(i);
            pmm_used_blocks++;
            return i * PAGE_SIZE;
        }
    }
    return 0u;
}

void pmm_free_block(uint32_t phys_addr)
{
    uint32_t block = phys_addr / PAGE_SIZE;
    if (block == 0u || block >= pmm_total_blocks) {
        return;
    }
    if (bitmap_test(block)) {
        bitmap_clear(block);
        if (pmm_used_blocks > 0u) {
            pmm_used_blocks--;
        }
    }
}

uint32_t pmm_alloc_blocks(size_t count)
{
    uint32_t run_start = 0u;
    size_t run_len = 0u;
    uint32_t i;

    if (count == 0u) {
        return 0u;
    }
    if (count == 1u) {
        return pmm_alloc_block();
    }

    for (i = 0u; i < pmm_total_blocks; i++) {
        if (!bitmap_test(i)) {
            if (run_len == 0u) {
                run_start = i;
            }
            run_len++;
            if (run_len == count) {
                size_t j;
                for (j = 0u; j < count; j++) {
                    bitmap_set(run_start + (uint32_t)j);
                    pmm_used_blocks++;
                }
                return run_start * PAGE_SIZE;
            }
        } else {
            run_len = 0u;
        }
    }
    return 0u;
}

void pmm_free_blocks(uint32_t phys_addr, size_t count)
{
    size_t j;
    for (j = 0u; j < count; j++) {
        pmm_free_block(phys_addr + (uint32_t)(j * PAGE_SIZE));
    }
}

uint32_t pmm_get_total_memory(void)
{
    return pmm_total_blocks * PAGE_SIZE;
}

uint32_t pmm_get_used_memory(void)
{
    return pmm_used_blocks * PAGE_SIZE;
}

uint32_t pmm_get_free_memory(void)
{
    if (pmm_used_blocks >= pmm_total_blocks) {
        return 0u;
    }
    return (pmm_total_blocks - pmm_used_blocks) * PAGE_SIZE;
}

uint32_t pmm_get_total_blocks(void)
{
    return pmm_total_blocks;
}

uint32_t pmm_get_used_blocks(void)
{
    return pmm_used_blocks;
}
