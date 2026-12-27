#include <stddef.h>

#include "pmm.h"
#include "vmm.h"

#define PAGE_ADDR_MASK 0x000FFFFFFFFFF000ULL
#define CR4_LA57       (1ULL << 12)

static uint64_t kernel_root_phys = 0;
static uint64_t vmm_levels = 4;

static inline uint64_t read_cr3(void) {
    uint64_t val;
    __asm__ volatile ("movq %%cr3, %0" : "=r"(val));
    return val;
}

static inline uint64_t read_cr4(void) {
    uint64_t val;
    __asm__ volatile ("movq %%cr4, %0" : "=r"(val));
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
    kernel_root_phys = read_cr3() & PAGE_ADDR_MASK;
    vmm_levels = (read_cr4() & CR4_LA57) ? 5 : 4;
}

uint64_t orbis_vmm_cr3(void) {
    return kernel_root_phys;
}

uint64_t orbis_vmm_active_cr3(void) {
    return read_cr3() & PAGE_ADDR_MASK;
}

uint64_t orbis_vmm_levels(void) {
    return vmm_levels;
}

void orbis_vmm_switch(uint64_t cr3_phys) {
    if (cr3_phys == 0) {
        return;
    }
    __asm__ volatile ("movq %0, %%cr3" : : "r"(cr3_phys & PAGE_ADDR_MASK) : "memory");
}

uint64_t orbis_vmm_create_space(void) {
    if (kernel_root_phys == 0) {
        return 0;
    }
    uint64_t new_phys = orbis_pmm_alloc_page();
    if (new_phys == 0) {
        return 0;
    }
    uint64_t *new_root = (uint64_t *)(new_phys + orbis_pmm_hhdm_offset());
    uint64_t *kern_root = (uint64_t *)(kernel_root_phys + orbis_pmm_hhdm_offset());
    for (uint64_t i = 0; i < 256; i++) {
        new_root[i] = 0;
    }
    /* Share the kernel higher-half, HHDM, and framebuffer mappings. */
    for (uint64_t i = 256; i < 512; i++) {
        new_root[i] = kern_root[i];
    }
    return new_phys;
}

static void free_user_table(uint64_t table_phys, int level) {
    uint64_t *table = (uint64_t *)(table_phys + orbis_pmm_hhdm_offset());
    for (uint64_t i = 0; i < 512; i++) {
        uint64_t entry = table[i];
        if (!(entry & ORBIS_VMM_PRESENT)) {
            continue;
        }
        uint64_t child_phys = entry & PAGE_ADDR_MASK;
        if (level > 1 && !(entry & (1ULL << 7))) {
            free_user_table(child_phys, level - 1);
        } else if (level == 1) {
            orbis_pmm_free_page(child_phys);
        }
        table[i] = 0;
    }
    orbis_pmm_free_page(table_phys);
}

void orbis_vmm_destroy_space(uint64_t cr3_phys) {
    if (cr3_phys == 0 || cr3_phys == kernel_root_phys || cr3_phys == orbis_vmm_active_cr3()) {
        return;
    }
    uint64_t *root = (uint64_t *)(cr3_phys + orbis_pmm_hhdm_offset());
    int child_level = (vmm_levels == 5) ? 4 : 3;
    /* Only reclaim the lower-half user entries; upper-half belongs to kernel. */
    for (uint64_t i = 0; i < 256; i++) {
        uint64_t entry = root[i];
        if (!(entry & ORBIS_VMM_PRESENT)) {
            continue;
        }
        if (!(entry & (1ULL << 7))) {
            free_user_table(entry & PAGE_ADDR_MASK, child_level);
        }
        root[i] = 0;
    }
    orbis_pmm_free_page(cr3_phys);
}

static uint64_t *get_or_alloc_next(uint64_t *table, uint64_t index, int alloc, uint64_t extra_flags) {
    if (table[index] & ORBIS_VMM_PRESENT) {
        /* Do not descend into huge pages (PS bit = 1 << 7). */
        if (table[index] & (1ULL << 7)) {
            return NULL;
        }
        if (alloc && (extra_flags & ORBIS_VMM_USER)) {
            table[index] |= ORBIS_VMM_USER;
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
    table[index] = new_phys | ORBIS_VMM_PRESENT | ORBIS_VMM_WRITE | (extra_flags & ORBIS_VMM_USER);
    return next_table;
}

static uint64_t *get_pml4_in(uint64_t root_phys, uint64_t virt, int alloc, uint64_t extra_flags) {
    uint64_t *root = (uint64_t *)(root_phys + orbis_pmm_hhdm_offset());
    if (vmm_levels == 5) {
        uint64_t pml5_i = (virt >> 48) & 0x1FFULL;
        return get_or_alloc_next(root, pml5_i, alloc, extra_flags);
    }
    return root;
}

int orbis_vmm_map_in(uint64_t cr3_phys, uint64_t virt, uint64_t phys, uint64_t flags) {
    if (cr3_phys == 0) {
        return 0;
    }
    uint64_t pml4_i = (virt >> 39) & 0x1FFULL;
    uint64_t pdpt_i = (virt >> 30) & 0x1FFULL;
    uint64_t pd_i   = (virt >> 21) & 0x1FFULL;
    uint64_t pt_i   = (virt >> 12) & 0x1FFULL;

    uint64_t *pml4 = get_pml4_in(cr3_phys, virt, 1, flags);
    if (!pml4) {
        return 0;
    }
    uint64_t *pdpt = get_or_alloc_next(pml4, pml4_i, 1, flags);
    if (!pdpt) {
        return 0;
    }
    uint64_t *pd = get_or_alloc_next(pdpt, pdpt_i, 1, flags);
    if (!pd) {
        return 0;
    }
    uint64_t *pt = get_or_alloc_next(pd, pd_i, 1, flags);
    if (!pt) {
        return 0;
    }

    pt[pt_i] = (phys & PAGE_ADDR_MASK) | flags | ORBIS_VMM_PRESENT;
    if (cr3_phys == orbis_vmm_active_cr3()) {
        invlpg(virt);
    }
    return 1;
}

int orbis_vmm_map(uint64_t virt, uint64_t phys, uint64_t flags) {
    return orbis_vmm_map_in(kernel_root_phys, virt, phys, flags);
}

void orbis_vmm_unmap(uint64_t virt) {
    if (kernel_root_phys == 0) {
        return;
    }
    uint64_t pml4_i = (virt >> 39) & 0x1FFULL;
    uint64_t pdpt_i = (virt >> 30) & 0x1FFULL;
    uint64_t pd_i   = (virt >> 21) & 0x1FFULL;
    uint64_t pt_i   = (virt >> 12) & 0x1FFULL;

    uint64_t *pml4 = get_pml4_in(kernel_root_phys, virt, 0, 0);
    if (!pml4) {
        return;
    }
    uint64_t *pdpt = get_or_alloc_next(pml4, pml4_i, 0, 0);
    if (!pdpt) {
        return;
    }
    uint64_t *pd = get_or_alloc_next(pdpt, pdpt_i, 0, 0);
    if (!pd) {
        return;
    }
    uint64_t *pt = get_or_alloc_next(pd, pd_i, 0, 0);
    if (!pt) {
        return;
    }
    pt[pt_i] = 0;
    invlpg(virt);
}

uint64_t orbis_vmm_virt_to_phys_in(uint64_t cr3_phys, uint64_t virt) {
    if (cr3_phys == 0) {
        return 0;
    }
    uint64_t pml4_i = (virt >> 39) & 0x1FFULL;
    uint64_t pdpt_i = (virt >> 30) & 0x1FFULL;
    uint64_t pd_i   = (virt >> 21) & 0x1FFULL;
    uint64_t pt_i   = (virt >> 12) & 0x1FFULL;
    uint64_t offset = virt & 0xFFFULL;

    uint64_t *pml4 = get_pml4_in(cr3_phys, virt, 0, 0);
    if (!pml4) {
        return 0;
    }
    uint64_t *pdpt = get_or_alloc_next(pml4, pml4_i, 0, 0);
    if (!pdpt) {
        return 0;
    }
    uint64_t *pd = get_or_alloc_next(pdpt, pdpt_i, 0, 0);
    if (!pd) {
        return 0;
    }
    uint64_t *pt = get_or_alloc_next(pd, pd_i, 0, 0);
    if (!pt) {
        return 0;
    }
    if (!(pt[pt_i] & ORBIS_VMM_PRESENT)) {
        return 0;
    }
    return (pt[pt_i] & PAGE_ADDR_MASK) | offset;
}

uint64_t orbis_vmm_virt_to_phys(uint64_t virt) {
    return orbis_vmm_virt_to_phys_in(kernel_root_phys, virt);
}
