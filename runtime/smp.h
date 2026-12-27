#ifndef ORBIS_SMP_H
#define ORBIS_SMP_H

#include <stdint.h>
#include "limine.h"

#define ORBIS_SMP_MAX_CPUS 64

void orbis_smp_init(const struct limine_mp_response *resp);
uint64_t orbis_smp_cpu_count(void);
uint64_t orbis_smp_online_count(void);
uint64_t orbis_smp_bsp_lapic_id(void);
uint64_t orbis_smp_lapic_id_at(uint64_t idx);
uint64_t orbis_smp_current_lapic_id(void);
uint64_t orbis_smp_current_cpu(void);

#endif /* ORBIS_SMP_H */
