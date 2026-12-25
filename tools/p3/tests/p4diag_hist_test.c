/* The perf lines' frame-time histogram (src/platform/diag/p4diag_stats.c): 1 ms bins below 100 ms, 10 ms bins below 2 s, one bin above, and percentiles
 * that never exceed the slowest flip. The Vita's title flips take ~285 ms, past the 255 ms ceiling the histogram once had.
 *
 * Build and run (from the repository root):
 *   cc -O1 -Isrc/platform/diag tools/p3/tests/p4diag_hist_test.c src/platform/diag/p4diag_stats.c -o p4diag_hist_test && ./p4diag_hist_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdio.h>
#include <string.h>

#include "p4diag.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "p4diag_hist_test: FAIL %s (line %d)\n", #c, __LINE__); fails++; } } while (0)

#define MS(x) ((uint64_t)((x) * 1000000.0))

static P4DiagStats of(const double *ms, int n)
{
    P4DiagStats s;

    memset(&s, 0, sizeof s);
    for (int i = 0; i < n; i++) {
        p4diag_stats_add(&s, MS(ms[i]), 0);
    }
    return s;
}

int main(void)
{
    CHECK(p4diag_hist_bin(MS(0.5)) == 0);
    CHECK(p4diag_hist_bin(MS(33.4)) == 33);
    CHECK(p4diag_hist_bin(MS(99.9)) == 99);
    CHECK(p4diag_hist_bin(MS(100.0)) == 100);
    CHECK(p4diag_hist_bin(MS(109.9)) == 100);
    CHECK(p4diag_hist_bin(MS(110.0)) == 101);
    CHECK(p4diag_hist_bin(MS(285.0)) == 118);
    CHECK(p4diag_hist_bin(MS(1999.0)) == 289);
    CHECK(p4diag_hist_bin(MS(2000.0)) == P4DIAG_HIST - 1);
    CHECK(p4diag_hist_bin(MS(60000.0)) == P4DIAG_HIST - 1);

    {
        const double flips[] = {33.4, 33.4, 33.4, 33.4, 50.2};
        const P4DiagStats s = of(flips, 5);

        CHECK(p4diag_stats_percentile_ms(&s, 50) == 34);
        CHECK(p4diag_stats_percentile_ms(&s, 80) == 34);
        CHECK(p4diag_stats_percentile_ms(&s, 99) == 51);
        CHECK(s.slow == 1 && s.hitch == 0);
    }
    {
        /* The title on hardware: every flip past the old ceiling, now told apart to 10 ms. */
        const double flips[] = {281.0, 284.0, 286.0, 288.0, 305.0, 312.0, 333.0, 341.0, 352.0, 470.0};
        const P4DiagStats s = of(flips, 10);

        CHECK(p4diag_stats_percentile_ms(&s, 50) == 310);
        CHECK(p4diag_stats_percentile_ms(&s, 90) == 360);
        CHECK(p4diag_stats_percentile_ms(&s, 100) == 470);
        CHECK(s.hitch == 10);
    }
    {
        /* Past 2 s the last bin answers with the slowest flip. */
        const double flips[] = {2500.0, 3100.4};
        const P4DiagStats s = of(flips, 2);

        CHECK(p4diag_stats_percentile_ms(&s, 50) == 3101);
    }
    {
        P4DiagStats s;

        memset(&s, 0, sizeof s);
        CHECK(p4diag_stats_percentile_ms(&s, 95) == 0);
        CHECK(p4diag_stats_busy_percentile_ms(&s, 95) == 0);
    }
    {
        /* The busy histogram has the frame histogram's bins and its own slowest value. */
        const double busy[] = {10.2, 10.4, 11.0, 12.5, 40.0};
        P4DiagStats s;

        memset(&s, 0, sizeof s);
        for (int i = 0; i < 5; i++) {
            p4diag_stats_add(&s, MS(33.4), MS(busy[i]));
        }
        CHECK(p4diag_stats_percentile_ms(&s, 95) == 34);
        CHECK(p4diag_stats_busy_percentile_ms(&s, 50) == 12);
        CHECK(p4diag_stats_busy_percentile_ms(&s, 80) == 13);
        CHECK(p4diag_stats_busy_percentile_ms(&s, 95) == 40);
        CHECK(s.busy_ns == MS(10.2) + MS(10.4) + MS(11.0) + MS(12.5) + MS(40.0));
    }
    if (fails == 0) {
        printf("p4diag_hist_test: pass\n");
    }
    return fails != 0;
}
