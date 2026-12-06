/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * kernel/vmm.c — Страничная адресация + PAT Write-Combining (WC) для LFB
 */

#include "vmm.h"
#include "pmm.h"
#include "string.h"
#include "serial.h"
#include "idt.h"
#include "io.h"

#define IA32_PAT_MSR 0x277u

static page_directory_t *kernel_directory = NULL;
static page_directory_t *current_directory = NULL;
static bool paging_enabled = false;
static bool pat_wc_enabled = false;

void vmm_invlpg(uint32_t virt)
{
    __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
}

void vmm_switch_directory(page_directory_t *dir)
{
    uint32_t phys = (uint32_t)(uintptr_t)dir;
    current_directory = dir;
    __asm__ volatile ("mov %0, %%cr3" : : "r"(phys) : "memory");
}

page_directory_t *vmm_get_kernel_directory(void)
{
    return kernel_directory;
}

bool vmm_is_wc_enabled(void)
{
    return pat_wc_enabled;
}

/* Настройка записи PA4 в IA32_PAT MSR = 0x01 (Write-Combining).
 * Индекс PA4 выбирается флагом PTE_PAT (бит 7 = 0x80) при PCD=0, PWT=0. */
static bool vmm_setup_pat_wc(void)
{
    uint32_t eax, ebx, ecx, edx;
    uint64_t pat;

    cpuid(1u, &eax, &ebx, &ecx, &edx);
    if ((edx & (1u << 16)) == 0u) {
        return false; /* CPU не поддерживает PAT */
    }

    pat = rdmsr(IA32_PAT_MSR);
    /* PA4 находится в битах 32..39. Ставим 0x01 = Write-Combining (WC). */
    pat &= ~(0xFFULL << 32);
    pat |= (0x01ULL << 32);
    wrmsr(IA32_PAT_MSR, pat);
    wbinvd();
    return true;
}

static bool vmm_map_page_in_dir(page_directory_t *dir, uint32_t virt,
                                uint32_t phys, uint32_t flags)
{
    uint32_t pd_idx = (virt >> 22) & 0x3FFu;
    uint32_t pt_idx = (virt >> 12) & 0x3FFu;
    page_table_t *pt;

    if ((dir->entries[pd_idx] & VMM_FLAG_PRESENT) == 0u) {
        uint32_t pt_phys = pmm_alloc_block();
        if (pt_phys == 0u) {
            return false;
        }
        pt = (page_table_t *)(uintptr_t)pt_phys;
        memset(pt, 0, sizeof(page_table_t));

        dir->entries[pd_idx] = (pt_phys & PAGE_MASK) |
                               VMM_FLAG_PRESENT |
                               VMM_FLAG_WRITABLE |
                               (flags & VMM_FLAG_USER);
    } else {
        uint32_t pt_phys = dir->entries[pd_idx] & PAGE_MASK;
        pt = (page_table_t *)(uintptr_t)pt_phys;
        if ((flags & VMM_FLAG_USER) != 0u) {
            dir->entries[pd_idx] |= VMM_FLAG_USER;
        }
    }

    pt->entries[pt_idx] = (phys & PAGE_MASK) | (flags & 0xFFFu) | VMM_FLAG_PRESENT;

    if (paging_enabled && dir == current_directory) {
        vmm_invlpg(virt);
    }
    return true;
}

bool vmm_map_page(uint32_t virt, uint32_t phys, uint32_t flags)
{
    if (current_directory == NULL) return false;
    return vmm_map_page_in_dir(current_directory, virt, phys, flags);
}

bool vmm_map_region(uint32_t virt, uint32_t phys, uint32_t size, uint32_t flags)
{
    uint32_t v_start = ALIGN_DOWN(virt, PAGE_SIZE);
    uint32_t p_start = ALIGN_DOWN(phys, PAGE_SIZE);
    uint32_t v_end   = ALIGN_UP(virt + size, PAGE_SIZE);
    uint32_t cur_v   = v_start;
    uint32_t cur_p   = p_start;

    while (cur_v < v_end) {
        if (!vmm_map_page(cur_v, cur_p, flags)) return false;
        cur_v += PAGE_SIZE;
        cur_p += PAGE_SIZE;
    }
    return true;
}

void vmm_unmap_page(uint32_t virt)
{
    uint32_t pd_idx = (virt >> 22) & 0x3FFu;
    uint32_t pt_idx = (virt >> 12) & 0x3FFu;
    page_table_t *pt;

    if (current_directory == NULL) return;
    if ((current_directory->entries[pd_idx] & VMM_FLAG_PRESENT) == 0u) return;
    pt = (page_table_t *)(uintptr_t)(current_directory->entries[pd_idx] & PAGE_MASK);
    pt->entries[pt_idx] = 0u;
    if (paging_enabled) vmm_invlpg(virt);
}

uint32_t vmm_get_phys_addr(uint32_t virt)
{
    uint32_t pd_idx = (virt >> 22) & 0x3FFu;
    uint32_t pt_idx = (virt >> 12) & 0x3FFu;
    page_table_t *pt;

    if (current_directory == NULL) return 0u;
    if ((current_directory->entries[pd_idx] & VMM_FLAG_PRESENT) == 0u) return 0u;
    pt = (page_table_t *)(uintptr_t)(current_directory->entries[pd_idx] & PAGE_MASK);
    if ((pt->entries[pt_idx] & VMM_FLAG_PRESENT) == 0u) return 0u;
    return (pt->entries[pt_idx] & PAGE_MASK) | (virt & 0xFFFu);
}

void vmm_init(const multiboot_info_t *mbi)
{
    uint32_t dir_phys;
    uint32_t total_ram;
    uint32_t addr;
    uint32_t cr0;
    uint32_t lfb_flags;

    dir_phys = pmm_alloc_block();
    if (dir_phys == 0u) {
        kernel_panic("VMM: failed to allocate Page Directory", NULL);
    }

    kernel_directory = (page_directory_t *)(uintptr_t)dir_phys;
    memset(kernel_directory, 0, sizeof(page_directory_t));
    current_directory = kernel_directory;

    pat_wc_enabled = vmm_setup_pat_wc();
    lfb_flags = pat_wc_enabled
                    ? (VMM_FLAG_WRITABLE | VMM_FLAG_PAT)
                    : (VMM_FLAG_WRITABLE | VMM_FLAG_WRITETHROUGH);

    total_ram = pmm_get_total_memory();
    if (total_ram < 16u * 1024u * 1024u) {
        total_ram = 16u * 1024u * 1024u;
    }

    for (addr = PAGE_SIZE; addr < total_ram; addr += PAGE_SIZE) {
        if (!vmm_map_page_in_dir(kernel_directory, addr, addr, VMM_FLAG_WRITABLE)) {
            kernel_panic("VMM: out of memory while identity-mapping RAM", NULL);
        }
    }

    vmm_map_page_in_dir(kernel_directory, 0xB8000u, 0xB8000u, VMM_FLAG_WRITABLE);

    if (mbi != NULL && (mbi->flags & MB_INFO_FB) != 0u &&
        mbi->framebuffer_addr != 0ULL && mbi->framebuffer_addr < 0x100000000ULL) {
        uint32_t fb_phys  = (uint32_t)mbi->framebuffer_addr;
        uint32_t fb_size  = mbi->framebuffer_pitch * mbi->framebuffer_height;
        uint32_t fb_start = ALIGN_DOWN(fb_phys, PAGE_SIZE);
        uint32_t fb_end   = ALIGN_UP(fb_phys + fb_size, PAGE_SIZE);

        for (addr = fb_start; addr < fb_end; addr += PAGE_SIZE) {
            if (!vmm_map_page_in_dir(kernel_directory, addr, addr, lfb_flags)) {
                kernel_panic("VMM: failed to map Linear Framebuffer", NULL);
            }
        }
        klog("[VMM] Mapped LFB 0x%08X-0x%08X (%u KB, cache=%s)\n",
             fb_start, fb_end, (fb_end - fb_start) / 1024u,
             pat_wc_enabled ? "PAT Write-Combining" : "Write-Through");
    }

    vmm_switch_directory(kernel_directory);
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000u;
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0) : "memory");
    paging_enabled = true;

    klog("[VMM] Paging enabled (CR3=0x%08X, RAM=%u MB, PAT_WC=%u)\n",
         dir_phys, total_ram / (1024u * 1024u), pat_wc_enabled ? 1u : 0u);
}
