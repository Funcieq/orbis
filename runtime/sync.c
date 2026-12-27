#include "sync.h"
#include "io.h"
#include "sched.h"

static inline uint64_t read_and_disable_irq(void) {
    uint64_t flags;
    __asm__ volatile ("pushfq; popq %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void restore_irq(uint64_t flags) {
    if (flags & (1ULL << 9)) {
        __asm__ volatile ("sti" : : : "memory");
    }
}

void orbis_spinlock_init(OrbisSpinlock *lock) {
    __atomic_store_n(&lock->locked, 0, __ATOMIC_RELEASE);
}

int orbis_spinlock_trylock(OrbisSpinlock *lock) {
    return __atomic_exchange_n(&lock->locked, 1, __ATOMIC_ACQUIRE) == 0 ? 1 : 0;
}

void orbis_spinlock_lock(OrbisSpinlock *lock) {
    for (;;) {
        if (__atomic_exchange_n(&lock->locked, 1, __ATOMIC_ACQUIRE) == 0) {
            return;
        }
        while (__atomic_load_n(&lock->locked, __ATOMIC_RELAXED)) {
            __asm__ volatile ("pause");
        }
    }
}

void orbis_spinlock_unlock(OrbisSpinlock *lock) {
    __atomic_store_n(&lock->locked, 0, __ATOMIC_RELEASE);
}

uint64_t orbis_spinlock_lock_irqsave(OrbisSpinlock *lock) {
    uint64_t flags = read_and_disable_irq();
    orbis_spinlock_lock(lock);
    return flags;
}

void orbis_spinlock_unlock_irqrestore(OrbisSpinlock *lock, uint64_t flags) {
    orbis_spinlock_unlock(lock);
    restore_irq(flags);
}

void orbis_mutex_init(OrbisMutex *m) {
    __atomic_store_n(&m->locked, 0, __ATOMIC_RELEASE);
    m->owner_id = 0;
}

int orbis_mutex_trylock(OrbisMutex *m) {
    if (__atomic_exchange_n(&m->locked, 1, __ATOMIC_ACQUIRE) == 0) {
        m->owner_id = orbis_sched_current_id();
        return 1;
    }
    return 0;
}

void orbis_mutex_lock(OrbisMutex *m) {
    while (!orbis_mutex_trylock(m)) {
        orbis_sched_yield();
    }
}

void orbis_mutex_unlock(OrbisMutex *m) {
    m->owner_id = 0;
    __atomic_store_n(&m->locked, 0, __ATOMIC_RELEASE);
}

static OrbisMutex demo_mutex;
static volatile uint64_t demo_counter = 0;

static int64_t demo_mutex_worker(void *arg) {
    (void)arg;
    for (int i = 0; i < 50; i++) {
        orbis_mutex_lock(&demo_mutex);
        uint64_t v = demo_counter;
        orbis_sched_yield();
        demo_counter = v + 1;
        orbis_mutex_unlock(&demo_mutex);
    }
    return 0;
}

void orbis_sync_demo(void) {
    OrbisSpinlock sl;
    orbis_spinlock_init(&sl);
    int spin_ok = orbis_spinlock_trylock(&sl) && !orbis_spinlock_trylock(&sl);
    orbis_spinlock_unlock(&sl);
    spin_ok = spin_ok && orbis_spinlock_trylock(&sl);
    orbis_spinlock_unlock(&sl);

    orbis_mutex_init(&demo_mutex);
    demo_counter = 0;
    uint64_t t1 = orbis_kthread_spawn("sync_1", demo_mutex_worker, 0);
    uint64_t t2 = orbis_kthread_spawn("sync_2", demo_mutex_worker, 0);
    int64_t r1 = 0;
    int64_t r2 = 0;
    orbis_kthread_join(t1, &r1);
    orbis_kthread_join(t2, &r2);

    if (spin_ok && demo_counter == 100) {
        orbis_serial_write("SYNC OK (spinlock + mutex)\n");
    } else {
        orbis_serial_write("SYNC FAIL\n");
    }
}
