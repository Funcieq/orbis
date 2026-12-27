#ifndef ORBIS_SCHED_H
#define ORBIS_SCHED_H

#include <stdint.h>

typedef void (*OrbisTaskFn)(void);

void orbis_sched_init(void);
uint64_t orbis_sched_spawn(OrbisTaskFn fn);
void orbis_sched_yield(void);
uint64_t orbis_sched_current_id(void);
uint64_t orbis_sched_task_count(void);
uint64_t orbis_sched_switches(void);
void orbis_sched_demo(void);

#endif /* ORBIS_SCHED_H */
