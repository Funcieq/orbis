#ifndef ORBIS_SCHED_H
#define ORBIS_SCHED_H

#include <stdint.h>

typedef void (*OrbisTaskFn)(void);
typedef int64_t (*OrbisKthreadFn)(void *arg);

void orbis_sched_init(void);
void orbis_sched_init_ap(uint64_t cpu_idx);
void orbis_sched_ap_loop(void);
uint64_t orbis_sched_spawn(OrbisTaskFn fn);
void orbis_sched_yield(void);
void orbis_sched_tick(void);
void orbis_sched_set_preempt(int enabled);
int orbis_sched_preempt_enabled(void);
uint64_t orbis_sched_current_id(void);
uint64_t orbis_sched_current_cr3(void);
void orbis_sched_set_task_cr3(uint64_t id, uint64_t cr3);
uint64_t orbis_sched_task_count(void);
uint64_t orbis_sched_switches(void);
void orbis_sched_demo(void);
void orbis_sched_preempt_demo(void);
void orbis_sched_smp_demo(void);
void orbis_sched_cr3_demo(void);

/* Kernel thread (kthread) API */
uint64_t orbis_kthread_spawn(const char *name, OrbisKthreadFn fn, void *arg);
uint64_t orbis_kthread_spawn_in(const char *name, uint64_t cr3, OrbisKthreadFn fn, void *arg);
void orbis_kthread_exit(int64_t code);
int orbis_kthread_join(uint64_t id, int64_t *out_code);
void orbis_kthread_sleep_ms(uint64_t ms);
uint64_t orbis_kthread_max_slots(void);
uint64_t orbis_kthread_id_at(uint64_t slot);
const char *orbis_kthread_name_at(uint64_t slot);
const char *orbis_kthread_state_at(uint64_t slot);

#endif /* ORBIS_SCHED_H */
