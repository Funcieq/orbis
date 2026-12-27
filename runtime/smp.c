#include "smp.h"
#include "interrupts.h"
#include "io.h"
#include "sched.h"

static volatile uint64_t total_cpus = 1;
static volatile uint64_t online_cpus = 1;
static uint32_t bsp_lapic_id = 0;
static uint32_t cpu_lapic_ids[ORBIS_SMP_MAX_CPUS];

uint64_t orbis_smp_current_lapic_id(void) {
    uint32_t eax = 1, ebx = 0, ecx = 0, edx = 0;
    __asm__ volatile ("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    return (uint64_t)((ebx >> 24) & 0xFFu);
}

uint64_t orbis_smp_current_cpu(void) {
    uint32_t lid = (uint32_t)orbis_smp_current_lapic_id();
    uint64_t n = total_cpus;
    for (uint64_t i = 0; i < n; i++) {
        if (cpu_lapic_ids[i] == lid) {
            return i;
        }
    }
    return 0;
}

__attribute__((weak)) void orbis_user_ap_entry(uint64_t cpu_idx) {
    (void)cpu_idx;
    orbis_sched_ap_loop();
}

static void ap_entry(struct limine_mp_info *info) {
    uint64_t cpu_idx = info->extra_argument;
    orbis_interrupts_init_ap();
    orbis_sched_init_ap(cpu_idx);
    __atomic_add_fetch(&online_cpus, 1, __ATOMIC_SEQ_CST);
    orbis_user_ap_entry(cpu_idx);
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

    for (uint64_t i = 0; i < count; i++) {
        cpu_lapic_ids[i] = resp->cpus[i]->lapic_id;
    }

    /* Make sure BSP sits at cpu index 0 in our mapping. */
    for (uint64_t i = 1; i < count; i++) {
        if (cpu_lapic_ids[i] == bsp_lapic_id) {
            uint32_t tmp = cpu_lapic_ids[0];
            cpu_lapic_ids[0] = cpu_lapic_ids[i];
            cpu_lapic_ids[i] = tmp;
            break;
        }
    }

    uint64_t expected = 1;
    for (uint64_t i = 0; i < count; i++) {
        struct limine_mp_info *cpu = resp->cpus[i];
        if (cpu->lapic_id == resp->bsp_lapic_id) {
            continue;
        }
        uint64_t logical_id = 0;
        for (uint64_t k = 0; k < count; k++) {
            if (cpu_lapic_ids[k] == cpu->lapic_id) {
                logical_id = k;
                break;
            }
        }
        cpu->extra_argument = logical_id;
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
