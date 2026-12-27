/* The port's clock with the console's sleep left out.
 *
 * Every clock of the game's side is p4_os_now_ns: the frame pacing, the kernel's timers, a movie without sound, the mixer. It reads the process's time, and
 * VitaSDK does not say whether that stops while the console sleeps. The audio thread alone reads the clock about 50 times a second, so a second in which no
 * thread read it is a second in which no thread ran: the console slept, or the system held the game. That time is taken off, and the clock goes on from
 * its last reading. When the process's time stops in sleep there is no such second and nothing changes. No power callback is used: threads run before one
 * arrives, and would see the jump. Apart from sleep_vita.c so that a host test reaches it (tools/p3vita/sleep-test). */
#ifndef P4PC_VITA_SLEEP_CLOCK_H
#define P4PC_VITA_SLEEP_CLOCK_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

#define SLEEP_CLOCK_GAP_US 1000000u

typedef struct {
    pthread_mutex_t lock;   /* held to take a gap off, once */
    _Atomic uint64_t last;  /* the newest reading of the process's time; 0 before the first */
    _Atomic uint64_t slept; /* the time taken off so far */
} SleepClock;

/* `raw` reads the process's time in microseconds. *gap is the time this call took off, else 0. */
static inline uint64_t sleep_clock_us(SleepClock *c, uint64_t (*raw)(void), uint64_t *gap)
{
    *gap = 0;
    for (;;) {
        const uint64_t slept = atomic_load(&c->slept);
        uint64_t last = atomic_load(&c->last);
        const uint64_t now = raw();

        if (last != 0 && now > last && now - last > SLEEP_CLOCK_GAP_US) {
            pthread_mutex_lock(&c->lock);
            if (atomic_load(&c->last) == last) {
                *gap = now - last;
                atomic_fetch_add(&c->slept, *gap); /* before `last`: whoever sees the new `last` sees this too */
                atomic_store(&c->last, now);
            }
            pthread_mutex_unlock(&c->lock);
            continue;
        }
        if (now > last && !atomic_compare_exchange_strong(&c->last, &last, now)) {
            continue; /* another thread read the clock in between, maybe on the other side of a sleep */
        }
        if (atomic_load(&c->slept) == slept) {
            return now - slept;
        }
    }
}

#endif
