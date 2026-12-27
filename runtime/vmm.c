#include <stddef.h>

#include "pmm.h"
#include "vmm.h"

#define PAGE_ADDR_MASK 0x000FFFFFFFFFF000ULL

static uint64_t kernel_pml4_phys = 0;

static inline uint64_t read_cr3(void) {
    uint64_t val;
    __asm__ volatile ("movq %%cr3, %0" : "=r"(val));
    return val;
}

static inline void invlpg(uint64_t virt) {
    __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
}

static void zero_page(uint64_t *table) {
    for (uint64_t i = 0; i < 512; i++) {
        table[i] = 0;
    }
}

void orbis_vmm_init(void) {
    kernel_pml4_phys = read_cr3() & PAGE_ADDR_MASK;
}

uint64_t orbis_vmm_cr3(void) {
    return kernel_pml4_phys;
}

static uint64_t *get_or_alloc_next(uint64_t *table, uint64_t index, int alloc) {
    if (table[index] & ORBIS_VMM_PRESENT) {
        /* Do not descend into huge pages (PS bit = 1 << 7). */
        if (table[index] & (1ULL << 7)) {
            return NULL;
        }
        uint64_t next_phys = table[index] & PAGE_ADDR_MASK;
        return (uint64_t *)(next_phys + orbis_pmm_hhdm_offset());
    }
    if (!alloc) {
        return NULL;
    }
    uint64_t new_phys = orbis_pmm_alloc_page();
    if (new_phys == 0) {
        return NULL;
    }
    uint64_t *next_table = (uint64_t *)(new_phys + orbis_pmm_hhdm_offset());
    zero_page(next_table);
    table[index] = new_phys | ORBIS_VMM_PRESENT | ORBIS_VMM_WRITE;
    return next_table;
}

int orbis_vmm_map(uint64_t virt, uint64_t phys, uint64_t flags) {
    if (kernel_pml4_phys == 0) {
        return 0;
    }
    uint64_t pml4_i = (virt >> 39) & 0x1FFULL;
    uint64_t pdpt_i = (virt >> 30) & 0x1FFULL;
    uint64_t pd_i   = (virt >> 21) & 0x1FFULL;
    uint64_t pt_i   = (virt >> 12) & 0x1FFULL;

    uint64_t *pml4 = (uint64_t *)(kernel_pml4_phys + orbis_pmm_hhdm_offset());
    uint64_t *pdpt = get_or_alloc_next(pml4, pml4_i, 1);
    if (!pdpt) {
        return 0;
    }
    uint64_t *pd = get_or_alloc_next(pdpt, pdpt_i, 1);
    if (!pd) {
        return 0;
    }
    uint64_t *pt = get_or_alloc_next(pd, pd_i, 1);
    if (!pt) {
        return 0;
    }

    pt[pt_i] = (phys & PAGE_ADDR_MASK) | flags | ORBIS_VMM_PRESENT;
    invlpg(virt);
    return 1;
}

void orbis_vmm_unmap(uint64_t virt) {
    if (kernel_pml4_phys == 0) {
        return;
    }
    uint64_t pml4_i = (virt >> 39) & 0x1FFULL;
    uint64_t pdpt_i = (virt >> 30) & 0x1FFULL;
    uint64_t pd_i   = (virt >> 21) & 0x1FFULL;
    uint64_t pt_i   = (virt >> 12) & 0x1FFULL;

    uint64_t *pml4 = (uint64_t *)(kernel_pml4_phys + orbis_pmm_hhdm_offset());
    uint64_t *pdpt = get_or_alloc_next(pml4, pml4_i, 0);
    if (!pdpt) {
        return;
    }
    uint64_t *pd = get_or_alloc_next(pdpt, pdpt_i, 0);
    if (!pd) {
        return;
    }
    uint64_t *pt = get_or_alloc_next(pd, pd_i, 0);
    if (!pt) {
        return;
    }
    pt[pt_i] = 0;
    invlpg(virt);
}

uint64_t orbis_vmm_virt_to_phys(uint64_t virt) {
    if (kernel_pml4_phys == 0) {
        return 0;
    }
    uint64_t pml4_i = (virt >> 39) & 0x1FFULL;
    uint64_t pdpt_i = (virt >> 30) & 0x1FFULL;
    uint64_t pd_i   = (virt >> 21) & 0x1FFULL;
    uint64_t pt_i   = (virt >> 12) & 0x1FFULL;
    uint64_t offset = virt & 0xFFFULL;

    uint64_t *pml4 = (uint64_t *)(kernel_pml4_phys + orbis_pmm_hhdm_offset());
    uint64_t *pdpt = get_or_alloc_next(pml4, pml4_i, 0);
    if (!pdpt) {
        return 0;
    }
    uint64_t *pd = get_or_alloc_next(pdpt, pdpt_i, 0);
    if (!pd) {
        return 0;
    }
    uint64_t *pt = get_or_alloc_next(pd, pd_i, 0);
    if (!pt) {
        return 0;
    }
    if (!(pt[pt_i] & ORBIS_VMM_PRESENT)) {
        return 0;
    }
    return (pt[pt_i] & PAGE_ADDR_MASK) | offset;
}
