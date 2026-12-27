#ifndef ORBIS_PMM_H
#define ORBIS_PMM_H

#include <stdint.h>

#include "limine.h"

#define ORBIS_PAGE_SIZE 4096ULL

void orbis_pmm_init(const struct limine_memmap_response *memmap, uint64_t hhdm_offset);
uint64_t orbis_pmm_alloc_page(void);
uint64_t orbis_pmm_alloc_pages(uint64_t count);
void orbis_pmm_free_page(uint64_t phys);
uint64_t orbis_pmm_total_bytes(void);
uint64_t orbis_pmm_free_bytes(void);
uint64_t orbis_pmm_used_bytes(void);
uint64_t orbis_pmm_hhdm_offset(void);

#endif /* ORBIS_PMM_H */
