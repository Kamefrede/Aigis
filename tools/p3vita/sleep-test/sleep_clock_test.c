/* sleep_clock.h against a console that sleeps at made-up moments, with a process time that runs on in sleep and with one that stops (run.sh). */
#include <stdio.h>
#include <stdlib.h>

#include "sleep_clock.h"

#define STEP_US 21333u /* one buffer of the audio thread */

static _Atomic uint64_t sRaw;

static uint64_t raw(void) { return atomic_load(&sRaw); }

static void check(int ok, const char *what, uint64_t at)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s (at %llu us)\n", what, (unsigned long long)at);
        exit(1);
    }
}

/* A movie without sound shows picture floor(clock * 29.97). Each look comes 33 ms after the last, whatever the console did in between. */
static void movie(uint64_t asleep, int runsInSleep)
{
    for (unsigned at = 1; at < 200; at++) {
        SleepClock clock = {.lock = PTHREAD_MUTEX_INITIALIZER};
        uint64_t gap, start, taken = 0;
        long last = 0;

        atomic_store(&sRaw, 5000000u);
        start = sleep_clock_us(&clock, raw, &gap);
        for (unsigned look = 1; look < 300; look++) {
            uint64_t now;
            long picture;

            atomic_fetch_add(&sRaw, 33367u);
            if (look == at && runsInSleep) atomic_fetch_add(&sRaw, asleep);
            now = sleep_clock_us(&clock, raw, &gap);
            taken += gap;
            picture = (long)((double)(now - start) * 29.97002997 / 1e6);
            check(picture >= last && picture - last <= 2, "the movie skips pictures after a wake", now);
            last = picture;
        }
        check(runsInSleep ? taken >= asleep && taken < asleep + 40000u : taken == 0, "the time taken off is not the sleep", taken);
    }
}

static SleepClock sShared = {.lock = PTHREAD_MUTEX_INITIALIZER};
static atomic_int sDone;
static _Atomic uint64_t sAwake; /* the most the clock may show: set before the process's time moves */

static void *reader(void *arg)
{
    uint64_t last = 0, gap;

    (void)arg;
    while (!atomic_load(&sDone)) {
        const uint64_t now = sleep_clock_us(&sShared, raw, &gap);

        check(now >= last, "the clock runs backwards", now);
        check(now <= atomic_load(&sAwake), "a thread sees the jump", now);
        last = now;
    }
    return NULL;
}

/* Threads that read while the console sleeps again and again: none sees a jump or a step back, and each sleep is taken off once. */
static void threads(void)
{
    pthread_t thread[4];
    uint64_t gap;

    atomic_store(&sRaw, 1000u);
    atomic_store(&sAwake, sleep_clock_us(&sShared, raw, &gap));
    for (int i = 0; i < 4; i++) pthread_create(&thread[i], NULL, reader, NULL);
    for (int i = 0; i < 20000; i++) {
        atomic_fetch_add(&sAwake, STEP_US);
        atomic_fetch_add(&sRaw, STEP_US);
        sleep_clock_us(&sShared, raw, &gap);
        if (i % 7 == 0) {
            atomic_fetch_add(&sRaw, 10000000u);
            sleep_clock_us(&sShared, raw, &gap);
        }
    }
    atomic_store(&sDone, 1);
    for (int i = 0; i < 4; i++) pthread_join(thread[i], NULL);
    check(sleep_clock_us(&sShared, raw, &gap) == atomic_load(&sAwake), "the time awake is wrong", atomic_load(&sAwake));
}

int main(void)
{
    static const uint64_t sleeps[] = {1100000u, 10000000u, 3600000000u, 86400000000u};

    for (unsigned i = 0; i < sizeof sleeps / sizeof sleeps[0]; i++) {
        movie(sleeps[i], 1);
        movie(sleeps[i], 0);
    }
    threads();
    puts("sleep clock: ok");
    return 0;
}
