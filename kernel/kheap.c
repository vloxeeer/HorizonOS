/*
 * HorizonOS v1.0 "Aurora"
 * kernel/kheap.c — Реализация кучи ядра (kmalloc / kcalloc / krealloc / kfree)
 */

#include "kheap.h"
#include "pmm.h"
#include "vmm.h"
#include "io.h"
#include "string.h"
#include "serial.h"
#include "idt.h"

#define KHEAP_MAGIC 0x485A4850u /* "HZHP" — контроль целостности заголовка */
#define KHEAP_ALIGN 16u

typedef struct kheap_block {
    uint32_t            magic;
    size_t              size;     /* Размер полезной области данных после заголовка */
    bool                is_free;
    struct kheap_block *prev;
    struct kheap_block *next;
} __attribute__((aligned(KHEAP_ALIGN))) kheap_block_t;

static kheap_block_t *heap_head = NULL;
static kheap_block_t *heap_tail = NULL;
static uint32_t       heap_current_end = KHEAP_START;
static bool           heap_ready = false;

/* Блокировка прерываний внутри операций с кучей (защита от IRQ/планировщика) */
static inline uint32_t kheap_lock(void)
{
    uint32_t eflags;
    __asm__ volatile ("pushf\n\tpop %0\n\tcli" : "=r"(eflags) : : "memory");
    return eflags;
}

static inline void kheap_unlock(uint32_t eflags)
{
    if ((eflags & (1u << 9)) != 0u) {
        sti();
    }
}

/* Расширяет кучу как минимум на min_bytes, выделяя страницы через PMM+VMM. */
static bool kheap_expand(size_t min_bytes)
{
    size_t grow_bytes = ALIGN_UP(min_bytes + sizeof(kheap_block_t), PAGE_SIZE);
    uint32_t new_end;
    uint32_t addr;
    kheap_block_t *new_block;

    if (grow_bytes < 64u * 1024u) {
        grow_bytes = 64u * 1024u;
    }

    if ((heap_current_end - KHEAP_START) + grow_bytes > KHEAP_MAX_SIZE) {
        return false;
    }

    new_end = heap_current_end + (uint32_t)grow_bytes;

    for (addr = heap_current_end; addr < new_end; addr += PAGE_SIZE) {
        uint32_t phys = pmm_alloc_block();
        if (phys == 0u) {
            return false;
        }
        if (!vmm_map_page(addr, phys, VMM_FLAG_WRITABLE)) {
            pmm_free_block(phys);
            return false;
        }
    }

    new_block = (kheap_block_t *)(uintptr_t)heap_current_end;
    new_block->magic   = KHEAP_MAGIC;
    new_block->size    = grow_bytes - sizeof(kheap_block_t);
    new_block->is_free = true;
    new_block->prev    = heap_tail;
    new_block->next    = NULL;

    if (heap_tail != NULL) {
        heap_tail->next = new_block;
    } else {
        heap_head = new_block;
    }
    heap_tail = new_block;
    heap_current_end = new_end;

    /* Объединяем с предыдущим блоком, если он тоже свободен */
    if (new_block->prev != NULL && new_block->prev->is_free) {
        kheap_block_t *prev = new_block->prev;
        prev->size += sizeof(kheap_block_t) + new_block->size;
        prev->next  = NULL;
        heap_tail   = prev;
    }

    return true;
}

void kheap_init(void)
{
    uint32_t addr;
    uint32_t init_end = KHEAP_START + KHEAP_INITIAL_SIZE;

    for (addr = KHEAP_START; addr < init_end; addr += PAGE_SIZE) {
        uint32_t phys = pmm_alloc_block();
        if (phys == 0u || !vmm_map_page(addr, phys, VMM_FLAG_WRITABLE)) {
            kernel_panic("KHEAP: failed to map initial kernel heap", NULL);
        }
    }

    heap_head = (kheap_block_t *)(uintptr_t)KHEAP_START;
    heap_head->magic   = KHEAP_MAGIC;
    heap_head->size    = KHEAP_INITIAL_SIZE - sizeof(kheap_block_t);
    heap_head->is_free = true;
    heap_head->prev    = NULL;
    heap_head->next    = NULL;

    heap_tail        = heap_head;
    heap_current_end = init_end;
    heap_ready       = true;

    klog("[KHEAP] Kernel heap initialized at 0x%08X (%u KB)\n",
         KHEAP_START, KHEAP_INITIAL_SIZE / 1024u);
}

static void kheap_split_block(kheap_block_t *block, size_t size)
{
    if (block->size >= size + sizeof(kheap_block_t) + KHEAP_ALIGN) {
        uint8_t *raw = (uint8_t *)block + sizeof(kheap_block_t) + size;
        kheap_block_t *rem = (kheap_block_t *)raw;

        rem->magic   = KHEAP_MAGIC;
        rem->size    = block->size - size - sizeof(kheap_block_t);
        rem->is_free = true;
        rem->prev    = block;
        rem->next    = block->next;

        if (block->next != NULL) {
            block->next->prev = rem;
        } else {
            heap_tail = rem;
        }

        block->next = rem;
        block->size = size;
    }
}

void *kmalloc(size_t size)
{
    uint32_t flags;
    size_t aligned;
    kheap_block_t *cur;

    if (!heap_ready || size == 0u) {
        return NULL;
    }

    aligned = ALIGN_UP(size, KHEAP_ALIGN);
    flags = kheap_lock();

    for (;;) {
        cur = heap_head;
        while (cur != NULL) {
            if (cur->magic != KHEAP_MAGIC) {
                kheap_unlock(flags);
                kernel_panic("KHEAP: heap corruption detected in kmalloc", NULL);
            }
            if (cur->is_free && cur->size >= aligned) {
                kheap_split_block(cur, aligned);
                cur->is_free = false;
                kheap_unlock(flags);
                return (void *)((uint8_t *)cur + sizeof(kheap_block_t));
            }
            cur = cur->next;
        }

        /* Места не хватило — пробуем расширить кучу */
        if (!kheap_expand(aligned)) {
            kheap_unlock(flags);
            return NULL;
        }
    }
}

void *kcalloc(size_t count, size_t size)
{
    size_t total;
    void *ptr;

    if (count == 0u || size == 0u) {
        return NULL;
    }
    if (count > UINT32_MAX / size) {
        return NULL;
    }
    total = count * size;
    ptr = kmalloc(total);
    if (ptr != NULL) {
        memset(ptr, 0, total);
    }
    return ptr;
}

void kfree(void *ptr)
{
    uint32_t flags;
    kheap_block_t *block;

    if (!heap_ready || ptr == NULL) {
        return;
    }

    flags = kheap_lock();
    block = (kheap_block_t *)((uint8_t *)ptr - sizeof(kheap_block_t));

    if (block->magic != KHEAP_MAGIC) {
        kheap_unlock(flags);
        kernel_panic("KHEAP: invalid pointer or double/corrupt free", NULL);
    }

    if (block->is_free) {
        kheap_unlock(flags);
        return;
    }

    block->is_free = true;

    /* Объединяем со следующим свободным блоком (Coalescing forward) */
    if (block->next != NULL && block->next->is_free) {
        kheap_block_t *nxt = block->next;
        block->size += sizeof(kheap_block_t) + nxt->size;
        block->next  = nxt->next;
        if (nxt->next != NULL) {
            nxt->next->prev = block;
        } else {
            heap_tail = block;
        }
    }

    /* Объединяем с предыдущим свободным блоком (Coalescing backward) */
    if (block->prev != NULL && block->prev->is_free) {
        kheap_block_t *prv = block->prev;
        prv->size += sizeof(kheap_block_t) + block->size;
        prv->next  = block->next;
        if (block->next != NULL) {
            block->next->prev = prv;
        } else {
            heap_tail = prv;
        }
    }

    kheap_unlock(flags);
}

void *krealloc(void *ptr, size_t new_size)
{
    kheap_block_t *block;
    void *new_ptr;
    size_t copy_size;

    if (ptr == NULL) {
        return kmalloc(new_size);
    }
    if (new_size == 0u) {
        kfree(ptr);
        return NULL;
    }

    block = (kheap_block_t *)((uint8_t *)ptr - sizeof(kheap_block_t));
    if (block->magic != KHEAP_MAGIC) {
        kernel_panic("KHEAP: invalid pointer in krealloc", NULL);
    }

    if (block->size >= ALIGN_UP(new_size, KHEAP_ALIGN)) {
        return ptr;
    }

    new_ptr = kmalloc(new_size);
    if (new_ptr == NULL) {
        return NULL;
    }

    copy_size = (block->size < new_size) ? block->size : new_size;
    memcpy(new_ptr, ptr, copy_size);
    kfree(ptr);
    return new_ptr;
}

void kheap_get_stats(kheap_stats_t *stats)
{
    uint32_t flags;
    kheap_block_t *cur;

    if (stats == NULL) {
        return;
    }
    memset(stats, 0, sizeof(kheap_stats_t));
    if (!heap_ready) {
        return;
    }

    flags = kheap_lock();
    stats->total_size = heap_current_end - KHEAP_START;
    cur = heap_head;
    while (cur != NULL) {
        stats->block_count++;
        if (cur->is_free) {
            stats->free_block_count++;
            stats->free_size += (uint32_t)cur->size;
        } else {
            stats->used_size += (uint32_t)cur->size;
        }
        cur = cur->next;
    }
    kheap_unlock(flags);
}
