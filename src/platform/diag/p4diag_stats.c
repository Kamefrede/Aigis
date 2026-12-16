/* The frame-time statistics of p4diag.h: the histogram behind the perf lines' percentiles. */
#include "p4diag.h"

enum {
    SLOW_NS = 42000000, /* 2.5 ticks of 60 Hz */
    HITCH_NS = 100000000,
    FINE_MS = 100,      /* 1 ms bins below this ... */
    COARSE_MS = 2000,   /* ... 10 ms bins below this, and one bin for the rest */
    COARSE_BIN_MS = 10
};

_Static_assert(P4DIAG_HIST == FINE_MS + (COARSE_MS - FINE_MS) / COARSE_BIN_MS + 1, "the histogram's bins");

unsigned p4diag_hist_bin(uint64_t frame_ns)
{
    const uint64_t ms = frame_ns / 1000000u;

    if (ms < FINE_MS) {
        return (unsigned)ms;
    }
    if (ms < COARSE_MS) {
        return FINE_MS + (unsigned)((ms - FINE_MS) / COARSE_BIN_MS);
    }
    return P4DIAG_HIST - 1;
}

void p4diag_stats_add(P4DiagStats *s, uint64_t frame_ns, uint64_t busy_ns)
{
    const uint64_t ticks = (frame_ns * 60u + 500000000u) / 1000000000u;

    s->frames++;
    s->sum_ns += frame_ns;
    s->busy_ns += busy_ns;
    if (frame_ns > s->max_ns) {
        s->max_ns = frame_ns;
    }
    s->hist[p4diag_hist_bin(frame_ns)]++;
    s->busy_hist[p4diag_hist_bin(busy_ns)]++;
    if (busy_ns > s->busy_max_ns) {
        s->busy_max_ns = busy_ns;
    }
    if (frame_ns >= SLOW_NS) {
        s->slow++;
    }
    if (frame_ns >= HITCH_NS) {
        s->hitch++;
    }
    s->cadence[ticks < 1 ? 0 : ticks > 4 ? 3 : ticks - 1]++;
}

static unsigned percentile_ms(const uint32_t *hist, uint32_t frames, uint64_t max_ns, unsigned percent)
{
    const unsigned max_ms = (unsigned)((max_ns + 999999u) / 1000000u);
    uint64_t want, seen = 0;
    unsigned bin, upper;

    if (frames == 0) {
        return 0;
    }
    want = ((uint64_t)frames * percent + 99u) / 100u;
    for (bin = 0; bin < P4DIAG_HIST - 1; bin++) {
        seen += hist[bin];
        if (seen >= want) {
            break;
        }
    }
    upper = bin < FINE_MS ? bin + 1 : bin < P4DIAG_HIST - 1 ? FINE_MS + (bin - FINE_MS + 1) * COARSE_BIN_MS : max_ms;
    return upper < max_ms ? upper : max_ms;
}

unsigned p4diag_stats_percentile_ms(const P4DiagStats *s, unsigned percent)
{
    return percentile_ms(s->hist, s->frames, s->max_ns, percent);
}

unsigned p4diag_stats_busy_percentile_ms(const P4DiagStats *s, unsigned percent)
{
    return percentile_ms(s->busy_hist, s->frames, s->busy_max_ns, percent);
}
