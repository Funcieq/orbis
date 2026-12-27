#include <stddef.h>

#include "gc.h"
#include "io.h"
#include "pmm.h"
#include "sched.h"

#define SCHED_MAX_TASKS   16
#define SCHED_STACK_PAGES 4ULL /* 16 KiB per task */
#define SCHED_STACK_SIZE  (SCHED_STACK_PAGES * ORBIS_PAGE_SIZE)

typedef enum TaskState {
    TASK_FREE = 0,
    TASK_READY = 1,
    TASK_RUNNING = 2,
    TASK_DONE = 3,
} TaskState;

typedef struct Task {
    uint64_t id;
    TaskState state;
    uint64_t rsp;
    uint64_t stack_phys;
    GcFrame *gc_top;
    OrbisTaskFn entry;
} Task;

extern void orbis_context_switch(uint64_t *old_rsp, uint64_t new_rsp);

static Task tasks[SCHED_MAX_TASKS];
static uint64_t current_idx = 0;
static uint64_t next_task_id = 1;
static uint64_t switch_count = 0;

static void task_trampoline(void) {
    OrbisTaskFn fn = tasks[current_idx].entry;
    if (fn) {
        fn();
    }
    tasks[current_idx].state = TASK_DONE;
    for (;;) {
        orbis_sched_yield();
    }
}

void orbis_sched_init(void) {
    for (uint64_t i = 0; i < SCHED_MAX_TASKS; i++) {
        tasks[i].id = 0;
        tasks[i].state = TASK_FREE;
        tasks[i].rsp = 0;
        tasks[i].stack_phys = 0;
        tasks[i].gc_top = NULL;
        tasks[i].entry = NULL;
    }
    /* Slot 0 represents the boot / kernel main task. */
    tasks[0].id = 0;
    tasks[0].state = TASK_RUNNING;
    tasks[0].gc_top = orbis_gc_top;
    current_idx = 0;
    switch_count = 0;
}

uint64_t orbis_sched_spawn(OrbisTaskFn fn) {
    if (!fn) {
        return 0;
    }
    uint64_t slot = 0;
    for (uint64_t i = 1; i < SCHED_MAX_TASKS; i++) {
        if (tasks[i].state == TASK_FREE || tasks[i].state == TASK_DONE) {
            slot = i;
            break;
        }
    }
    if (slot == 0) {
        return 0;
    }

    uint64_t stack_phys = tasks[slot].stack_phys;
    if (stack_phys == 0) {
        stack_phys = orbis_pmm_alloc_pages(SCHED_STACK_PAGES);
        if (stack_phys == 0) {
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
    tasks[slot].entry = fn;
    return tasks[slot].id;
}

void orbis_sched_yield(void) {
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
}

uint64_t orbis_sched_current_id(void) {
    return tasks[current_idx].id;
}

uint64_t orbis_sched_task_count(void) {
    uint64_t n = 0;
    for (uint64_t i = 0; i < SCHED_MAX_TASKS; i++) {
        if (tasks[i].state == TASK_READY || tasks[i].state == TASK_RUNNING) {
            n++;
        }
    }
    return n;
}

uint64_t orbis_sched_switches(void) {
    return switch_count;
}

static volatile int demo_log_pos = 0;
static char demo_log[5];

static void demo_task_a(void) {
    demo_log[demo_log_pos++] = 'A';
    orbis_sched_yield();
    demo_log[demo_log_pos++] = 'A';
}

static void demo_task_b(void) {
    demo_log[demo_log_pos++] = 'B';
    orbis_sched_yield();
    demo_log[demo_log_pos++] = 'B';
}

void orbis_sched_demo(void) {
    demo_log_pos = 0;
    for (int i = 0; i < 5; i++) {
        demo_log[i] = '\0';
    }
    orbis_sched_spawn(demo_task_a);
    orbis_sched_spawn(demo_task_b);
    /* Yield until both worker tasks finish cleanly. */
    while (orbis_sched_task_count() > 1) {
        orbis_sched_yield();
    }
    if (demo_log[0] == 'A' && demo_log[1] == 'B' && demo_log[2] == 'A' && demo_log[3] == 'B') {
        orbis_serial_write("SCHED OK (interleaved ABAB)\n");
    } else {
        orbis_serial_write("SCHED FAIL\n");
    }
}
