#ifndef ORBIS_SYNC_H
#define ORBIS_SYNC_H

#include <stdint.h>

typedef struct OrbisSpinlock {
    volatile uint32_t locked;
} OrbisSpinlock;

typedef struct OrbisMutex {
    volatile uint32_t locked;
    uint64_t owner_id;
} OrbisMutex;

void orbis_spinlock_init(OrbisSpinlock *lock);
void orbis_spinlock_lock(OrbisSpinlock *lock);
int orbis_spinlock_trylock(OrbisSpinlock *lock);
void orbis_spinlock_unlock(OrbisSpinlock *lock);
uint64_t orbis_spinlock_lock_irqsave(OrbisSpinlock *lock);
void orbis_spinlock_unlock_irqrestore(OrbisSpinlock *lock, uint64_t flags);

void orbis_mutex_init(OrbisMutex *m);
void orbis_mutex_lock(OrbisMutex *m);
int orbis_mutex_trylock(OrbisMutex *m);
void orbis_mutex_unlock(OrbisMutex *m);

void orbis_sync_demo(void);

#endif /* ORBIS_SYNC_H */
