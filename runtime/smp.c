#include "smp.h"
#include "interrupts.h"
#include "io.h"

#define ORBIS_SMP_MAX_CPUS 64

static volatile uint64_t total_cpus = 1;
static volatile uint64_t online_cpus = 1;
static uint32_t bsp_lapic_id = 0;
static uint32_t cpu_lapic_ids[ORBIS_SMP_MAX_CPUS];

static void ap_entry(struct limine_mp_info *info) {
    (void)info;
    orbis_interrupts_init_ap();
    __atomic_add_fetch(&online_cpus, 1, __ATOMIC_SEQ_CST);

    for (;;) {
        __asm__ volatile ("cli; hlt");
    }
}

void orbis_smp_init(const struct limine_mp_response *resp) {
    if (!resp || resp->cpu_count == 0) {
        total_cpus = 1;
        online_cpus = 1;
        bsp_lapic_id = 0;
        cpu_lapic_ids[0] = 0;
        return;
    }

    uint64_t count = resp->cpu_count;
    if (count > ORBIS_SMP_MAX_CPUS) {
        count = ORBIS_SMP_MAX_CPUS;
    }

    total_cpus = count;
    bsp_lapic_id = resp->bsp_lapic_id;
    online_cpus = 1;

    uint64_t expected = 1;
    for (uint64_t i = 0; i < count; i++) {
        struct limine_mp_info *cpu = resp->cpus[i];
        cpu_lapic_ids[i] = cpu->lapic_id;
        if (cpu->lapic_id == resp->bsp_lapic_id) {
            continue;
        }
        expected++;
        __atomic_store_n(&cpu->goto_address, ap_entry, __ATOMIC_RELEASE);
    }

    /* Wait for all APs to report online (bounded spin to avoid hanging on faulty HW). */
    for (uint64_t spin = 0; spin < 50000000ULL; spin++) {
        if (__atomic_load_n(&online_cpus, __ATOMIC_SEQ_CST) >= expected) {
            break;
        }
        __asm__ volatile ("pause");
    }

    orbis_serial_write("[SMP] Online CPUs: ");
    orbis_serial_write_u64(__atomic_load_n(&online_cpus, __ATOMIC_SEQ_CST));
    orbis_serial_write("/");
    orbis_serial_write_u64(total_cpus);
    orbis_serial_write("\n");
}

uint64_t orbis_smp_cpu_count(void) {
    return total_cpus;
}

uint64_t orbis_smp_online_count(void) {
    return __atomic_load_n(&online_cpus, __ATOMIC_SEQ_CST);
}

uint64_t orbis_smp_bsp_lapic_id(void) {
    return (uint64_t)bsp_lapic_id;
}

uint64_t orbis_smp_lapic_id_at(uint64_t idx) {
    if (idx >= total_cpus) {
        return 0;
    }
    return (uint64_t)cpu_lapic_ids[idx];
}
