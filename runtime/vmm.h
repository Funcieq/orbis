#ifndef ORBIS_VMM_H
#define ORBIS_VMM_H

#include <stdint.h>

#define ORBIS_VMM_PRESENT (1ULL << 0)
#define ORBIS_VMM_WRITE   (1ULL << 1)
#define ORBIS_VMM_USER    (1ULL << 2)
#define ORBIS_VMM_NO_EXEC (1ULL << 63)

void orbis_vmm_init(void);
uint64_t orbis_vmm_cr3(void);
uint64_t orbis_vmm_active_cr3(void);
uint64_t orbis_vmm_levels(void);
uint64_t orbis_vmm_create_space(void);
void orbis_vmm_switch(uint64_t cr3_phys);
void orbis_vmm_destroy_space(uint64_t cr3_phys);
int orbis_vmm_map(uint64_t virt, uint64_t phys, uint64_t flags);
int orbis_vmm_map_in(uint64_t cr3_phys, uint64_t virt, uint64_t phys, uint64_t flags);
void orbis_vmm_unmap(uint64_t virt);
uint64_t orbis_vmm_virt_to_phys(uint64_t virt);
uint64_t orbis_vmm_virt_to_phys_in(uint64_t cr3_phys, uint64_t virt);

#endif /* ORBIS_VMM_H */
