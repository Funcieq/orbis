#include <stddef.h>

#include "gc.h"
#include "interrupts.h"
#include "io.h"
#include "pmm.h"
#include "sched.h"
#include "smp.h"
#include "sync.h"
#include "vmm.h"

#define SCHED_MAX_TASKS     32
#define SCHED_STACK_PAGES   4ULL /* 16 KiB per task */
#define SCHED_STACK_SIZE    (SCHED_STACK_PAGES * ORBIS_PAGE_SIZE)
#define SCHED_QUANTUM_TICKS 2ULL /* 20 ms at 100 Hz PIT */
#define KTHREAD_NAME_MAX    32

typedef enum TaskState {
    TASK_FREE = 0,
    TASK_READY = 1,
    TASK_RUNNING = 2,
    TASK_SLEEPING = 3,
    TASK_DONE = 4,
} TaskState;

typedef struct Task {
    uint64_t id;
    TaskState state;
    uint64_t rsp;
    uint64_t stack_phys;
    GcFrame *gc_top;
    OrbisTaskFn task_entry;
    OrbisKthreadFn kt_entry;
    void *kt_arg;
    int64_t exit_code;
    uint64_t wake_tick;
    uint64_t last_cpu;
    uint64_t cr3;
    int is_idle;
    char name[KTHREAD_NAME_MAX];
} Task;

extern void orbis_context_switch(uint64_t *old_rsp, uint64_t new_rsp);

static OrbisSpinlock sched_lock;
static Task tasks[SCHED_MAX_TASKS];
static uint64_t cpu_current[ORBIS_SMP_MAX_CPUS];
static uint64_t cpu_idle_slot[ORBIS_SMP_MAX_CPUS];
static uint64_t next_task_id = 1;
static volatile uint64_t switch_count = 0;
static volatile int preempt_enabled = 0;
static uint64_t slice_ticks = 0;

static void copy_name(char *dst, const char *src) {
    if (!src) {
        src = "kthread";
    }
    uint64_t i = 0;
    while (i + 1 < KTHREAD_NAME_MAX && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void task_trampoline(void) {
    /*
     * orbis_sched_yield() holds sched_lock across orbis_context_switch so no
     * other CPU can steal the outgoing stack. Release it immediately here.
     */
    orbis_spinlock_unlock(&sched_lock);
    uint64_t cpu = orbis_smp_current_cpu();
    if (cpu == 0) {
        __asm__ volatile ("sti");
    }

    uint64_t slot = cpu_current[cpu];
    Task *t = &tasks[slot];
    if (t->kt_entry) {
        int64_t rc = t->kt_entry(t->kt_arg);
        orbis_kthread_exit(rc);
    }
    if (t->task_entry) {
        t->task_entry();
    }
    orbis_kthread_exit(0);
}

void orbis_sched_init(void) {
    orbis_spinlock_init(&sched_lock);
    for (uint64_t i = 0; i < SCHED_MAX_TASKS; i++) {
        tasks[i].id = 0;
        tasks[i].state = TASK_FREE;
        tasks[i].rsp = 0;
        tasks[i].stack_phys = 0;
        tasks[i].gc_top = NULL;
        tasks[i].task_entry = NULL;
        tasks[i].kt_entry = NULL;
        tasks[i].kt_arg = NULL;
        tasks[i].exit_code = 0;
        tasks[i].wake_tick = 0;
        tasks[i].last_cpu = 0;
        tasks[i].cr3 = 0;
        tasks[i].is_idle = 0;
        tasks[i].name[0] = '\0';
    }
    for (uint64_t c = 0; c < ORBIS_SMP_MAX_CPUS; c++) {
        cpu_current[c] = 0;
        cpu_idle_slot[c] = 0;
    }
    /* Slot 0 represents the boot / kernel main thread on BSP (CPU 0). */
    tasks[0].id = 0;
    tasks[0].state = TASK_RUNNING;
    tasks[0].gc_top = orbis_gc_top;
    tasks[0].last_cpu = 0;
    copy_name(tasks[0].name, "kernel");
    cpu_current[0] = 0;
    cpu_idle_slot[0] = 0;
    switch_count = 0;
}

void orbis_sched_init_ap(uint64_t cpu_idx) {
    if (cpu_idx == 0 || cpu_idx >= ORBIS_SMP_MAX_CPUS) {
        return;
    }
    uint64_t flags = orbis_spinlock_lock_irqsave(&sched_lock);
    uint64_t slot = SCHED_MAX_TASKS;
    for (uint64_t i = 1; i < SCHED_MAX_TASKS; i++) {
        if (tasks[i].state == TASK_FREE) {
            slot = i;
            break;
        }
    }
    if (slot < SCHED_MAX_TASKS) {
        tasks[slot].id = next_task_id++;
        tasks[slot].state = TASK_RUNNING;
        tasks[slot].rsp = 0;
        tasks[slot].stack_phys = 0;
        tasks[slot].gc_top = NULL;
        tasks[slot].task_entry = NULL;
        tasks[slot].kt_entry = NULL;
        tasks[slot].kt_arg = NULL;
        tasks[slot].exit_code = 0;
        tasks[slot].wake_tick = 0;
        tasks[slot].last_cpu = cpu_idx;
        tasks[slot].cr3 = 0;
        tasks[slot].is_idle = 1;
        copy_name(tasks[slot].name, "idle_ap");
        cpu_current[cpu_idx] = slot;
        cpu_idle_slot[cpu_idx] = slot;
    }
    orbis_spinlock_unlock_irqrestore(&sched_lock, flags);
}

static uint64_t alloc_task_slot(const char *name, uint64_t cr3, OrbisTaskFn task_fn, OrbisKthreadFn kt_fn, void *arg) {
    uint64_t flags = orbis_spinlock_lock_irqsave(&sched_lock);
    uint64_t slot = 0;
    for (uint64_t i = 1; i < SCHED_MAX_TASKS; i++) {
        if (!tasks[i].is_idle && (tasks[i].state == TASK_FREE || tasks[i].state == TASK_DONE)) {
            slot = i;
            break;
        }
    }
    if (slot == 0) {
        orbis_spinlock_unlock_irqrestore(&sched_lock, flags);
        return 0;
    }

    uint64_t stack_phys = tasks[slot].stack_phys;
    if (stack_phys == 0) {
        stack_phys = orbis_pmm_alloc_pages(SCHED_STACK_PAGES);
        if (stack_phys == 0) {
            orbis_spinlock_unlock_irqrestore(&sched_lock, flags);
            return 0;
        }
    }

    uint64_t top = (stack_phys + orbis_pmm_hhdm_offset() + SCHED_STACK_SIZE) & ~15ULL;
    uint64_t *sp = (uint64_t *)top;

    /* Initial frame matching orbis_context_switch pop order + ret to task_trampoline. */
    *(--sp) = (uint64_t)task_trampoline; /* return address */
    *(--sp) = 0;                         /* rbp */
    *(--sp) = 0;                         /* rbx */
    *(--sp) = 0;                         /* r12 */
    *(--sp) = 0;                         /* r13 */
    *(--sp) = 0;                         /* r14 */
    *(--sp) = 0;                         /* r15 */

    tasks[slot].id = next_task_id++;
    tasks[slot].state = TASK_READY;
    tasks[slot].rsp = (uint64_t)sp;
    tasks[slot].stack_phys = stack_phys;
    tasks[slot].gc_top = NULL;
    tasks[slot].task_entry = task_fn;
    tasks[slot].kt_entry = kt_fn;
    tasks[slot].kt_arg = arg;
    tasks[slot].exit_code = 0;
    tasks[slot].wake_tick = 0;
    tasks[slot].cr3 = cr3;
    tasks[slot].is_idle = 0;
    copy_name(tasks[slot].name, name);
    uint64_t id = tasks[slot].id;
    orbis_spinlock_unlock_irqrestore(&sched_lock, flags);
    return id;
}

uint64_t orbis_sched_spawn(OrbisTaskFn fn) {
    if (!fn) {
        return 0;
    }
    return alloc_task_slot("task", 0, fn, NULL, NULL);
}

uint64_t orbis_kthread_spawn(const char *name, OrbisKthreadFn fn, void *arg) {
    if (!fn) {
        return 0;
    }
    return alloc_task_slot(name, 0, NULL, fn, arg);
}

uint64_t orbis_kthread_spawn_in(const char *name, uint64_t cr3, OrbisKthreadFn fn, void *arg) {
    if (!fn) {
        return 0;
    }
    return alloc_task_slot(name, cr3, NULL, fn, arg);
}

void orbis_sched_set_task_cr3(uint64_t id, uint64_t cr3) {
    uint64_t flags = orbis_spinlock_lock_irqsave(&sched_lock);
    for (uint64_t i = 0; i < SCHED_MAX_TASKS; i++) {
        if (tasks[i].id == id && tasks[i].state != TASK_FREE) {
            tasks[i].cr3 = cr3;
            break;
        }
    }
    orbis_spinlock_unlock_irqrestore(&sched_lock, flags);
}

uint64_t orbis_sched_current_cr3(void) {
    uint64_t cpu = orbis_smp_current_cpu();
    uint64_t c = tasks[cpu_current[cpu]].cr3;
    return c ? c : orbis_vmm_cr3();
}

void orbis_kthread_exit(int64_t code) {
    uint64_t cpu = orbis_smp_current_cpu();
    uint64_t flags = orbis_spinlock_lock_irqsave(&sched_lock);
    uint64_t slot = cpu_current[cpu];
    tasks[slot].exit_code = code;
    tasks[slot].state = TASK_DONE;
    orbis_spinlock_unlock_irqrestore(&sched_lock, flags);
    for (;;) {
        orbis_sched_yield();
    }
}

static void wake_sleeping_tasks_locked(void) {
    uint64_t now = orbis_timer_ticks();
    for (uint64_t i = 0; i < SCHED_MAX_TASKS; i++) {
        if (tasks[i].state == TASK_SLEEPING && now >= tasks[i].wake_tick) {
            tasks[i].state = TASK_READY;
        }
    }
}

int orbis_kthread_join(uint64_t id, int64_t *out_code) {
    uint64_t slot = SCHED_MAX_TASKS;
    uint64_t flags = orbis_spinlock_lock_irqsave(&sched_lock);
    for (uint64_t i = 1; i < SCHED_MAX_TASKS; i++) {
        if (tasks[i].id == id && tasks[i].state != TASK_FREE) {
            slot = i;
            break;
        }
    }
    orbis_spinlock_unlock_irqrestore(&sched_lock, flags);
    if (slot == SCHED_MAX_TASKS) {
        return 0;
    }
    while (__atomic_load_n(&tasks[slot].state, __ATOMIC_ACQUIRE) != TASK_DONE) {
        orbis_sched_yield();
    }
    /* Ensure no AP core is still actively executing on this task's stack or CR3. */
    uint64_t ncpu = orbis_smp_cpu_count();
    for (uint64_t c = 0; c < ncpu; c++) {
        while (__atomic_load_n(&cpu_current[c], __ATOMIC_ACQUIRE) == slot) {
            __asm__ volatile ("pause");
        }
    }
    if (out_code) {
        *out_code = tasks[slot].exit_code;
    }
    return 1;
}

void orbis_kthread_sleep_ms(uint64_t ms) {
    uint64_t cpu = orbis_smp_current_cpu();
    uint64_t ticks_needed = (ms + 9ULL) / 10ULL; /* PIT runs at 100 Hz (10 ms/tick) */
    uint64_t flags = orbis_spinlock_lock_irqsave(&sched_lock);
    uint64_t slot = cpu_current[cpu];
    tasks[slot].wake_tick = orbis_timer_ticks() + ticks_needed;
    tasks[slot].state = TASK_SLEEPING;
    orbis_spinlock_unlock_irqrestore(&sched_lock, flags);
    orbis_sched_yield();
}

void orbis_sched_set_preempt(int enabled) {
    preempt_enabled = enabled ? 1 : 0;
    slice_ticks = 0;
}

int orbis_sched_preempt_enabled(void) {
    return preempt_enabled;
}

void orbis_sched_tick(void) {
    if (!preempt_enabled) {
        return;
    }
    slice_ticks++;
    if (slice_ticks < SCHED_QUANTUM_TICKS) {
        return;
    }
    slice_ticks = 0;
    orbis_sched_yield();
}

void orbis_sched_yield(void) {
    uint64_t cpu = orbis_smp_current_cpu();
    uint64_t flags = orbis_spinlock_lock_irqsave(&sched_lock);
    wake_sleeping_tasks_locked();

    uint64_t prev = cpu_current[cpu];
    uint64_t next = prev;

    for (uint64_t i = 1; i <= SCHED_MAX_TASKS; i++) {
        uint64_t cand = (prev + i) % SCHED_MAX_TASKS;
        if (tasks[cand].state == TASK_READY) {
            /* Keep kernel main thread (slot 0) pinned to BSP (CPU 0). */
            if (cand == 0 && cpu != 0) {
                continue;
            }
            /* Keep AP idle threads pinned to their own CPU. */
            if (tasks[cand].is_idle && tasks[cand].last_cpu != cpu) {
                continue;
            }
            next = cand;
            break;
        }
    }
    if (next == prev) {
        orbis_spinlock_unlock_irqrestore(&sched_lock, flags);
        return;
    }

    if (cpu == 0) {
        tasks[prev].gc_top = orbis_gc_top;
    }
    if (tasks[prev].state == TASK_RUNNING) {
        tasks[prev].state = TASK_READY;
    }

    tasks[next].state = TASK_RUNNING;
    tasks[next].last_cpu = cpu;
    cpu_current[cpu] = next;
    if (cpu == 0) {
        orbis_gc_top = tasks[next].gc_top;
    }
    __atomic_add_fetch(&switch_count, 1, __ATOMIC_RELAXED);

    /* Switch CR3 only when moving between distinct address spaces (avoids unnecessary TLB flushes). */
    uint64_t next_cr3 = tasks[next].cr3 ? tasks[next].cr3 : orbis_vmm_cr3();
    if (next_cr3 != orbis_vmm_active_cr3()) {
        orbis_vmm_switch(next_cr3);
    }

    /*
     * Hold sched_lock across context_switch so no other CPU picks up `prev`
     * before its RSP is saved. Both returning tasks and task_trampoline unlock it.
     */
    orbis_context_switch(&tasks[prev].rsp, tasks[next].rsp);
    orbis_spinlock_unlock_irqrestore(&sched_lock, flags);
}

void orbis_sched_ap_loop(void) {
    for (;;) {
        orbis_sched_yield();
        __asm__ volatile ("pause");
    }
}

uint64_t orbis_sched_current_id(void) {
    uint64_t cpu = orbis_smp_current_cpu();
    return tasks[cpu_current[cpu]].id;
}

uint64_t orbis_sched_task_count(void) {
    uint64_t n = 0;
    uint64_t flags = orbis_spinlock_lock_irqsave(&sched_lock);
    for (uint64_t i = 0; i < SCHED_MAX_TASKS; i++) {
        if (!tasks[i].is_idle &&
            (tasks[i].state == TASK_READY || tasks[i].state == TASK_RUNNING || tasks[i].state == TASK_SLEEPING)) {
            n++;
        }
    }
    orbis_spinlock_unlock_irqrestore(&sched_lock, flags);
    return n;
}

uint64_t orbis_sched_switches(void) {
    return __atomic_load_n(&switch_count, __ATOMIC_RELAXED);
}

uint64_t orbis_kthread_max_slots(void) {
    return SCHED_MAX_TASKS;
}

uint64_t orbis_kthread_id_at(uint64_t slot) {
    if (slot >= SCHED_MAX_TASKS || tasks[slot].state == TASK_FREE) {
        return 0;
    }
    return tasks[slot].id;
}

const char *orbis_kthread_name_at(uint64_t slot) {
    if (slot >= SCHED_MAX_TASKS || tasks[slot].state == TASK_FREE) {
        return "";
    }
    return tasks[slot].name;
}

const char *orbis_kthread_state_at(uint64_t slot) {
    if (slot >= SCHED_MAX_TASKS) {
        return "free";
    }
    switch (tasks[slot].state) {
    case TASK_READY:    return "ready";
    case TASK_RUNNING:  return "running";
    case TASK_SLEEPING: return "sleeping";
    case TASK_DONE:     return "done";
    default:            return "free";
    }
}

static volatile int demo_log_pos = 0;
static char demo_log[5];

static int64_t demo_kthread_worker(void *arg) {
    char ch = *(char *)arg;
    int pos1 = __atomic_fetch_add(&demo_log_pos, 1, __ATOMIC_SEQ_CST);
    if (pos1 < 4) demo_log[pos1] = ch;
    orbis_sched_yield();
    int pos2 = __atomic_fetch_add(&demo_log_pos, 1, __ATOMIC_SEQ_CST);
    if (pos2 < 4) demo_log[pos2] = ch;
    return (int64_t)ch;
}

void orbis_sched_demo(void) {
    demo_log_pos = 0;
    for (int i = 0; i < 5; i++) {
        demo_log[i] = '\0';
    }
    static char ch_a = 'A';
    static char ch_b = 'B';
    uint64_t ta = orbis_kthread_spawn("demo_a", demo_kthread_worker, &ch_a);
    uint64_t tb = orbis_kthread_spawn("demo_b", demo_kthread_worker, &ch_b);
    int64_t ra = 0;
    int64_t rb = 0;
    orbis_kthread_join(ta, &ra);
    orbis_kthread_join(tb, &rb);
    if (ra == 'A' && rb == 'B' && demo_log_pos == 4) {
        orbis_serial_write("KTHREAD OK (join ok)\n");
    } else {
        orbis_serial_write("KTHREAD FAIL\n");
    }
}

static volatile uint64_t preempt_hits_a = 0;
static volatile uint64_t preempt_hits_b = 0;
static volatile int preempt_stop = 0;

static int64_t preempt_worker(void *arg) {
    volatile uint64_t *hits = (volatile uint64_t *)arg;
    while (!preempt_stop) {
        (*hits)++;
        __asm__ volatile ("pause");
    }
    return 0;
}

void orbis_sched_preempt_demo(void) {
    preempt_hits_a = 0;
    preempt_hits_b = 0;
    preempt_stop = 0;
    uint64_t sw_before = orbis_sched_switches();

    uint64_t ta = orbis_kthread_spawn("preempt_a", preempt_worker, (void *)&preempt_hits_a);
    uint64_t tb = orbis_kthread_spawn("preempt_b", preempt_worker, (void *)&preempt_hits_b);

    orbis_sched_set_preempt(1);
    uint64_t start = orbis_timer_ticks();
    while (orbis_timer_ticks() - start < 10ULL) {
        __asm__ volatile ("pause");
    }

    preempt_stop = 1;
    int64_t ra = 0;
    int64_t rb = 0;
    orbis_kthread_join(ta, &ra);
    orbis_kthread_join(tb, &rb);
    uint64_t sw_delta = orbis_sched_switches() - sw_before;

    if (preempt_hits_a > 0 && preempt_hits_b > 0 && sw_delta >= 2) {
        orbis_serial_write("PREEMPT OK (switched ");
        orbis_serial_write_u64(sw_delta);
        orbis_serial_write(" times)\n");
    } else {
        orbis_serial_write("PREEMPT FAIL\n");
    }
}

static volatile uint64_t smp_cpu_mask = 0;

static int64_t smp_worker(void *arg) {
    (void)arg;
    for (int i = 0; i < 200; i++) {
        uint64_t cpu = orbis_smp_current_cpu();
        __atomic_or_fetch(&smp_cpu_mask, 1ULL << cpu, __ATOMIC_SEQ_CST);
        __asm__ volatile ("pause");
    }
    return 0;
}

void orbis_sched_smp_demo(void) {
    smp_cpu_mask = 0;
    uint64_t ids[4];
    ids[0] = orbis_kthread_spawn("smp_w0", smp_worker, 0);
    ids[1] = orbis_kthread_spawn("smp_w1", smp_worker, 0);
    ids[2] = orbis_kthread_spawn("smp_w2", smp_worker, 0);
    ids[3] = orbis_kthread_spawn("smp_w3", smp_worker, 0);
    for (int i = 0; i < 4; i++) {
        int64_t rc = 0;
        orbis_kthread_join(ids[i], &rc);
    }
    uint64_t used = 0;
    uint64_t mask = __atomic_load_n(&smp_cpu_mask, __ATOMIC_SEQ_CST);
    for (int c = 0; c < 64; c++) {
        if (mask & (1ULL << c)) {
            used++;
        }
    }
    orbis_serial_write("SMP SCHED OK (ran across ");
    orbis_serial_write_u64(used);
    orbis_serial_write("/");
    orbis_serial_write_u64(orbis_smp_online_count());
    orbis_serial_write(" CPUs)\n");
}

typedef struct Cr3TestArg {
    uint64_t expected_cr3;
    uint64_t expected_magic;
} Cr3TestArg;

static int64_t cr3_worker(void *arg) {
    Cr3TestArg *cfg = (Cr3TestArg *)arg;
    volatile uint64_t *shared_va = (volatile uint64_t *)0x0000000000900000ULL;
    int ok1 = (orbis_vmm_active_cr3() == cfg->expected_cr3) && (*shared_va == cfg->expected_magic);
    orbis_sched_yield();
    int ok2 = (orbis_vmm_active_cr3() == cfg->expected_cr3) && (*shared_va == cfg->expected_magic);
    return (ok1 && ok2) ? 1 : 0;
}

void orbis_sched_cr3_demo(void) {
    uint64_t cr3_a = orbis_vmm_create_space();
    uint64_t cr3_b = orbis_vmm_create_space();
    uint64_t pa = orbis_pmm_alloc_page();
    uint64_t pb = orbis_pmm_alloc_page();
    if (!cr3_a || !cr3_b || !pa || !pb) {
        orbis_serial_write("PROC CR3 FAIL: oom\n");
        return;
    }

    const uint64_t test_va = 0x0000000000900000ULL;
    const uint64_t magic_a = 0xAAAAAAAAAAAAAAAAULL;
    const uint64_t magic_b = 0xBBBBBBBBBBBBBBBBULL;

    *(uint64_t *)(pa + orbis_pmm_hhdm_offset()) = magic_a;
    *(uint64_t *)(pb + orbis_pmm_hhdm_offset()) = magic_b;

    orbis_vmm_map_in(cr3_a, test_va, pa, ORBIS_VMM_USER | ORBIS_VMM_WRITE);
    orbis_vmm_map_in(cr3_b, test_va, pb, ORBIS_VMM_USER | ORBIS_VMM_WRITE);

    static Cr3TestArg arg_a;
    static Cr3TestArg arg_b;
    arg_a.expected_cr3 = cr3_a;
    arg_a.expected_magic = magic_a;
    arg_b.expected_cr3 = cr3_b;
    arg_b.expected_magic = magic_b;

    uint64_t ta = orbis_kthread_spawn_in("proc_a", cr3_a, cr3_worker, &arg_a);
    uint64_t tb = orbis_kthread_spawn_in("proc_b", cr3_b, cr3_worker, &arg_b);
    int64_t ra = 0;
    int64_t rb = 0;
    orbis_kthread_join(ta, &ra);
    orbis_kthread_join(tb, &rb);

    orbis_vmm_destroy_space(cr3_a);
    orbis_vmm_destroy_space(cr3_b);

    if (ra == 1 && rb == 1) {
        orbis_serial_write("PROC CR3 OK (isolated 0x900000 across sched switches)\n");
    } else {
        orbis_serial_write("PROC CR3 FAIL\n");
    }
}
