/* Clean spans of the per-core counters (pmu_span.h). */
#include <stdio.h>

#include "pmu_span.h"

#define LONGEST_SPAN_US 4000000u

static P3PmuSpan classify(const P3PmuPoint *a, const P3PmuPoint *b, uint64_t cycles, uint64_t own)
{
    const uint64_t slack = 2u * (uint64_t)b->mhz;

    if (a->pmu.cpu != b->pmu.cpu || a->moves != b->moves) {
        return P3PMU_MOVED;
    }
    if (a->pmu.epoch != b->pmu.epoch) {
        return P3PMU_RESET;
    }
    if (a->mhz != b->mhz) {
        return P3PMU_CLOCK;
    }
    if (b->wallUs < a->wallUs || b->wallUs - a->wallUs >= LONGEST_SPAN_US) {
        return P3PMU_LONG;
    }
    if (cycles * 100u > own * 105u + slack * 100u || cycles * 10u + slack * 10u < own * 9u) {
        return P3PMU_SHARED;
    }
    return P3PMU_CLEAN;
}

P3PmuSpan p3pmu_span_add(P3PmuTotals *t, const P3PmuPoint *a, const P3PmuPoint *b)
{
    const uint64_t runUs = b->runUs >= a->runUs ? b->runUs - a->runUs : 0;
    const uint64_t own = runUs * b->mhz;
    const uint64_t cycles = (uint32_t)(b->pmu.cycles - a->pmu.cycles);
    const P3PmuSpan kind = classify(a, b, cycles, own);

    t->spans[kind]++;
    t->runUs += runUs;
    if (kind != P3PMU_CLEAN) {
        return kind;
    }
    t->cleanRunUs += runUs;
    t->ownCycles += own;
    t->cycles += cycles;
    for (int i = 0; i < P3PMU_EVENTS; i++) {
        t->events[i] += (uint32_t)(b->pmu.events[i] - a->pmu.events[i]);
    }
    return kind;
}

int p3pmu_format(char *out, size_t capacity, const P3PmuTotals *t, const uint32_t events[P3PMU_EVENTS])
{
    uint32_t all = 0;
    size_t n;
    int written;

    for (int k = 0; k < P3PMU_SPAN_KINDS; k++) {
        all += t->spans[k];
    }
    written = snprintf(out, capacity, "spans=%u clean=%u moved=%u reset=%u clock=%u long=%u shared=%u cover=%.1f%% cpu_ms=%.1f ratio=%.3f cycles=%llu", (unsigned)all,
                       (unsigned)t->spans[P3PMU_CLEAN], (unsigned)t->spans[P3PMU_MOVED], (unsigned)t->spans[P3PMU_RESET], (unsigned)t->spans[P3PMU_CLOCK],
                       (unsigned)t->spans[P3PMU_LONG], (unsigned)t->spans[P3PMU_SHARED], t->runUs != 0 ? (double)t->cleanRunUs * 100.0 / (double)t->runUs : 0.0,
                       (double)t->runUs / 1000.0, t->ownCycles != 0 ? (double)t->cycles / (double)t->ownCycles : 0.0, (unsigned long long)t->cycles);
    for (int i = 0; i < P3PMU_EVENTS && written >= 0; i++) {
        n = (size_t)written;
        written += n < capacity ? snprintf(out + n, capacity - n, " ev%02x=%llu", (unsigned)events[i], (unsigned long long)t->events[i])
                                : snprintf(NULL, 0, " ev%02x=%llu", (unsigned)events[i], (unsigned long long)t->events[i]);
    }
    return written;
}
