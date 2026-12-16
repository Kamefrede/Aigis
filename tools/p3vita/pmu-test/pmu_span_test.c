/* The clean-span rules of pmu_span.h, run on the host (run.sh). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pmu_span.h"

static int sFailures;

#define CHECK(cond)                                                                                                                                  \
    do {                                                                                                                                             \
        if (!(cond)) {                                                                                                                               \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                                               \
            sFailures++;                                                                                                                             \
        }                                                                                                                                            \
    } while (0)

static const uint32_t EVENTS[P3PMU_EVENTS] = {0x68, 0x03, 0x01, 0x61, 0x60, 0x10};

/* A point at `runUs` of thread time and `wallUs` of wall time on core 1 at 333 MHz, with `cycles` on the cycle counter and `instructions` on 0x68. */
static P3PmuPoint at(uint64_t runUs, uint64_t wallUs, uint32_t cycles, uint32_t instructions)
{
    P3PmuPoint p;

    memset(&p, 0, sizeof p);
    p.pmu.cpu = 1;
    p.pmu.epoch = 3;
    p.pmu.cycles = cycles;
    p.pmu.events[0] = instructions;
    p.pmu.events[1] = (uint32_t)(runUs / 10u);
    p.runUs = runUs;
    p.moves = 7;
    p.mhz = 333;
    p.wallUs = wallUs;
    return p;
}

static P3PmuSpan one(const P3PmuPoint *a, const P3PmuPoint *b)
{
    P3PmuTotals t;

    memset(&t, 0, sizeof t);
    return p3pmu_span_add(&t, a, b);
}

static void test_clean_spans(void)
{
    const P3PmuPoint a = at(1000, 5000, 1000000, 50);
    P3PmuPoint b = at(2000, 6000, 1000000 + 333000, 50 + 300000);
    P3PmuTotals t;

    memset(&t, 0, sizeof t);
    CHECK(p3pmu_span_add(&t, &a, &b) == P3PMU_CLEAN);
    CHECK(t.spans[P3PMU_CLEAN] == 1);
    CHECK(t.cycles == 333000);
    CHECK(t.ownCycles == 333000);
    CHECK(t.events[0] == 300000);
    CHECK(t.events[1] == 100);
    CHECK(t.runUs == 1000 && t.cleanRunUs == 1000);

    /* The thread waited 30 ms in the span while its core idled: the counters stopped with the core, so the span still counts. */
    b = at(2000, 36000, 1000000 + 333000, 0);
    CHECK(one(&a, &b) == P3PMU_CLEAN);

    /* A cycle counter that wrapped in between. */
    {
        const P3PmuPoint w0 = at(1000, 5000, 0xffffff00u, 0xfffffff0u);
        const P3PmuPoint w1 = at(2000, 6000, 333000u - 0x100u, 0x10u);

        memset(&t, 0, sizeof t);
        CHECK(p3pmu_span_add(&t, &w0, &w1) == P3PMU_CLEAN);
        CHECK(t.cycles == 333000);
        CHECK(t.events[0] == 0x20);
    }

    /* The margins: 1.05x and 0.9x of the thread's own cycles, give or take 2 us of the clock, still count. */
    b = at(2000, 6000, 1000000 + 349650 + 666, 0);
    CHECK(one(&a, &b) == P3PMU_CLEAN);
    b = at(2000, 6000, 1000000 + 299700 - 666, 0);
    CHECK(one(&a, &b) == P3PMU_CLEAN);
}

static void test_dropped_spans(void)
{
    const P3PmuPoint a = at(1000, 5000, 1000000, 0);
    const P3PmuPoint good = at(2000, 6000, 1000000 + 333000, 0);
    P3PmuPoint b;
    P3PmuTotals t;

    b = good;
    b.pmu.cpu = 2;
    CHECK(one(&a, &b) == P3PMU_MOVED);
    b = good;
    b.moves = 8;
    CHECK(one(&a, &b) == P3PMU_MOVED);
    b = good;
    b.pmu.epoch = 4;
    CHECK(one(&a, &b) == P3PMU_RESET);
    b = good;
    b.mhz = 444;
    CHECK(one(&a, &b) == P3PMU_CLOCK);
    b = good;
    b.wallUs = a.wallUs + 4000000u;
    CHECK(one(&a, &b) == P3PMU_LONG);
    b = good;
    b.wallUs = a.wallUs - 1u;
    CHECK(one(&a, &b) == P3PMU_LONG);
    /* Another thread ran on the core: more cycles than the thread's own time explains. */
    b = at(2000, 6000, 1000000 + 400000, 0);
    CHECK(one(&a, &b) == P3PMU_SHARED);
    /* Fewer cycles than the clock says: the clock was not what the reader saw. */
    b = at(2000, 6000, 1000000 + 250000, 0);
    CHECK(one(&a, &b) == P3PMU_SHARED);

    /* A dropped span counts in the thread's time, so in `cover`, but not in the counts. */
    memset(&t, 0, sizeof t);
    p3pmu_span_add(&t, &a, &good);
    b = at(3000, 7000, 1000000 + 333000 + 500000, 0);
    CHECK(p3pmu_span_add(&t, &good, &b) == P3PMU_SHARED);
    CHECK(t.runUs == 2000 && t.cleanRunUs == 1000);
    CHECK(t.cycles == 333000);
}

static void test_format(void)
{
    static const char EXPECTED[] = "spans=2 clean=1 moved=0 reset=0 clock=0 long=0 shared=1 cover=33.3% cpu_ms=3.0 ratio=1.000 cycles=333000 ev68=400000 "
                                   "ev03=100 ev01=0 ev61=0 ev60=0 ev10=0";
    const P3PmuPoint a = at(1000, 5000, 1000000, 0);
    const P3PmuPoint b = at(2000, 6000, 1000000 + 333000, 400000);
    const P3PmuPoint c = at(4000, 8000, 1000000 + 333000 + 900000, 400000);
    P3PmuTotals t;
    char line[512];
    int n;

    memset(&t, 0, sizeof t);
    p3pmu_span_add(&t, &a, &b);
    p3pmu_span_add(&t, &b, &c);
    n = p3pmu_format(line, sizeof line, &t, EVENTS);
    CHECK(n > 0 && (size_t)n < sizeof line);
    CHECK(strcmp(line, EXPECTED) == 0);
    if (strcmp(line, EXPECTED) != 0) {
        fprintf(stderr, "got:      %s\nexpected: %s\n", line, EXPECTED);
    }
    /* A short buffer truncates and still reports the full length. */
    CHECK(p3pmu_format(line, 16, &t, EVENTS) == n);
    CHECK(strlen(line) == 15);
}

int main(void)
{
    test_clean_spans();
    test_dropped_spans();
    test_format();
    if (sFailures != 0) {
        fprintf(stderr, "pmu_span_test: %d failures\n", sFailures);
        return 1;
    }
    printf("pmu_span_test: all passed\n");
    return 0;
}
