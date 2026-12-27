#include <stddef.h>

#include "gc.h"
#include "interrupts.h"
#include "io.h"
#include "pmm.h"
#include "sched.h"

#define SCHED_MAX_TASKS     16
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
    char name[KTHREAD_NAME_MAX];
} Task;

extern void orbis_context_switch(uint64_t *old_rsp, uint64_t new_rsp);

static Task tasks[SCHED_MAX_TASKS];
static uint64_t current_idx = 0;
static uint64_t next_task_id = 1;
static uint64_t switch_count = 0;
static volatile int preempt_enabled = 0;
static uint64_t slice_ticks = 0;

static inline uint64_t irq_save_disable(void) {
    uint64_t flags;
    __asm__ volatile ("pushfq; popq %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void irq_restore(uint64_t flags) {
    if (flags & (1ULL << 9)) {
        __asm__ volatile ("sti" : : : "memory");
    }
}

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
    /* Ensure interrupts are enabled even if first entered via IRQ0 preemption. */
    __asm__ volatile ("sti");
    Task *t = &tasks[current_idx];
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
        tasks[i].name[0] = '\0';
    }
    /* Slot 0 represents the boot / kernel main thread. */
    tasks[0].id = 0;
    tasks[0].state = TASK_RUNNING;
    tasks[0].gc_top = orbis_gc_top;
    copy_name(tasks[0].name, "kernel");
    current_idx = 0;
    switch_count = 0;
}

static uint64_t alloc_task_slot(const char *name, OrbisTaskFn task_fn, OrbisKthreadFn kt_fn, void *arg) {
    uint64_t flags = irq_save_disable();
    uint64_t slot = 0;
    for (uint64_t i = 1; i < SCHED_MAX_TASKS; i++) {
        if (tasks[i].state == TASK_FREE || tasks[i].state == TASK_DONE) {
            slot = i;
            break;
        }
    }
    if (slot == 0) {
        irq_restore(flags);
        return 0;
    }

    uint64_t stack_phys = tasks[slot].stack_phys;
    if (stack_phys == 0) {
        stack_phys = orbis_pmm_alloc_pages(SCHED_STACK_PAGES);
        if (stack_phys == 0) {
            irq_restore(flags);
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
    copy_name(tasks[slot].name, name);
    uint64_t id = tasks[slot].id;
    irq_restore(flags);
    return id;
}

uint64_t orbis_sched_spawn(OrbisTaskFn fn) {
    if (!fn) {
        return 0;
    }
    return alloc_task_slot("task", fn, NULL, NULL);
}

uint64_t orbis_kthread_spawn(const char *name, OrbisKthreadFn fn, void *arg) {
    if (!fn) {
        return 0;
    }
    return alloc_task_slot(name, NULL, fn, arg);
}

void orbis_kthread_exit(int64_t code) {
    tasks[current_idx].exit_code = code;
    tasks[current_idx].state = TASK_DONE;
    for (;;) {
        orbis_sched_yield();
    }
}

static void wake_sleeping_tasks(void) {
    uint64_t now = orbis_timer_ticks();
    for (uint64_t i = 0; i < SCHED_MAX_TASKS; i++) {
        if (tasks[i].state == TASK_SLEEPING && now >= tasks[i].wake_tick) {
            tasks[i].state = TASK_READY;
        }
    }
}

int orbis_kthread_join(uint64_t id, int64_t *out_code) {
    uint64_t slot = SCHED_MAX_TASKS;
    for (uint64_t i = 1; i < SCHED_MAX_TASKS; i++) {
        if (tasks[i].id == id && tasks[i].state != TASK_FREE) {
            slot = i;
            break;
        }
    }
    if (slot == SCHED_MAX_TASKS) {
        return 0;
    }
    while (tasks[slot].state != TASK_DONE) {
        orbis_sched_yield();
    }
    if (out_code) {
        *out_code = tasks[slot].exit_code;
    }
    return 1;
}

void orbis_kthread_sleep_ms(uint64_t ms) {
    uint64_t ticks_needed = (ms + 9ULL) / 10ULL; /* PIT runs at 100 Hz (10 ms/tick) */
    tasks[current_idx].wake_tick = orbis_timer_ticks() + ticks_needed;
    tasks[current_idx].state = TASK_SLEEPING;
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
    uint64_t flags = irq_save_disable();
    wake_sleeping_tasks();

    uint64_t prev = current_idx;
    uint64_t next = prev;

    for (uint64_t i = 1; i <= SCHED_MAX_TASKS; i++) {
        uint64_t cand = (prev + i) % SCHED_MAX_TASKS;
        if (tasks[cand].state == TASK_READY) {
            next = cand;
            break;
        }
    }
    if (next == prev) {
        irq_restore(flags);
        return;
    }

    tasks[prev].gc_top = orbis_gc_top;
    if (tasks[prev].state == TASK_RUNNING) {
        tasks[prev].state = TASK_READY;
    }

    tasks[next].state = TASK_RUNNING;
    current_idx = next;
    orbis_gc_top = tasks[next].gc_top;
    switch_count++;

    orbis_context_switch(&tasks[prev].rsp, tasks[next].rsp);
    irq_restore(flags);
}

uint64_t orbis_sched_current_id(void) {
    return tasks[current_idx].id;
}

uint64_t orbis_sched_task_count(void) {
    uint64_t n = 0;
    for (uint64_t i = 0; i < SCHED_MAX_TASKS; i++) {
        if (tasks[i].state == TASK_READY || tasks[i].state == TASK_RUNNING || tasks[i].state == TASK_SLEEPING) {
            n++;
        }
    }
    return n;
}

uint64_t orbis_sched_switches(void) {
    return switch_count;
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
    demo_log[demo_log_pos++] = ch;
    orbis_sched_yield();
    demo_log[demo_log_pos++] = ch;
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
    if (demo_log[0] == 'A' && demo_log[1] == 'B' && demo_log[2] == 'A' && demo_log[3] == 'B' &&
        ra == 'A' && rb == 'B') {
        orbis_serial_write("KTHREAD OK (interleaved ABAB, join ok)\n");
    } else {
        orbis_serial_write("KTHREAD FAIL\n");
    }
}

static volatile uint64_t preempt_hits_a = 0;
static volatile uint64_t preempt_hits_b = 0;
static volatile int preempt_stop = 0;

static int64_t preempt_worker(void *arg) {
    volatile uint64_t *hits = (volatile uint64_t *)arg;
    /* Deliberately never calls yield() — relies solely on IRQ0 preemption. */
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
    uint64_t sw_before = switch_count;

    uint64_t ta = orbis_kthread_spawn("preempt_a", preempt_worker, (void *)&preempt_hits_a);
    uint64_t tb = orbis_kthread_spawn("preempt_b", preempt_worker, (void *)&preempt_hits_b);

    orbis_sched_set_preempt(1);
    /* Busy-wait for a few timer slices so IRQ0 preempts across kernel + workers. */
    uint64_t start = orbis_timer_ticks();
    while (orbis_timer_ticks() - start < 10ULL) {
        __asm__ volatile ("pause");
    }

    preempt_stop = 1;
    int64_t ra = 0;
    int64_t rb = 0;
    orbis_kthread_join(ta, &ra);
    orbis_kthread_join(tb, &rb);
    uint64_t sw_delta = switch_count - sw_before;

    if (preempt_hits_a > 0 && preempt_hits_b > 0 && sw_delta >= 2) {
        orbis_serial_write("PREEMPT OK (IRQ0 switched ");
        orbis_serial_write_u64(sw_delta);
        orbis_serial_write(" times)\n");
    } else {
        orbis_serial_write("PREEMPT FAIL\n");
    }
}
