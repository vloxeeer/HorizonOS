/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * include/vmm.h — Virtual Memory Manager (Paging + PAT Write-Combining)
 */

#ifndef HORIZON_VMM_H
#define HORIZON_VMM_H

#include "types.h"
#include "multiboot.h"

#define VMM_FLAG_PRESENT      (1u << 0)
#define VMM_FLAG_WRITABLE     (1u << 1)
#define VMM_FLAG_USER         (1u << 2)
#define VMM_FLAG_WRITETHROUGH (1u << 3)
#define VMM_FLAG_NOCACHE      (1u << 4)
#define VMM_FLAG_PAT          (1u << 7)

#define PAGE_DIRECTORY_INDEX(vaddr) (((uint32_t)(vaddr) >> 22) & 0x3FFu)
#define PAGE_TABLE_INDEX(vaddr)     (((uint32_t)(vaddr) >> 12) & 0x3FFu)

typedef struct {
    uint32_t entries[1024];
} __attribute__((aligned(4096))) page_table_t;

typedef struct {
    uint32_t entries[1024];
} __attribute__((aligned(4096))) page_directory_t;

void     vmm_init(const multiboot_info_t *mbi);
bool     vmm_map_page(uint32_t virt, uint32_t phys, uint32_t flags);
bool     vmm_map_region(uint32_t virt, uint32_t phys, uint32_t size, uint32_t flags);
void     vmm_unmap_page(uint32_t virt);
uint32_t vmm_get_phys_addr(uint32_t virt);
void     vmm_invlpg(uint32_t virt);
void     vmm_switch_directory(page_directory_t *dir);
page_directory_t *vmm_get_kernel_directory(void);
bool     vmm_is_wc_enabled(void);

#endif /* HORIZON_VMM_H */
