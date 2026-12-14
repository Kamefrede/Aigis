/* aaudio_output_test: the Android AAudio output's buffer sizing and ring (src/platform/sound/p4snd_aaudio.h) against a simulated device, no Android.
 *
 * The phone this was written for (a Realme 9 Pro, Adreno 619, Android 12) asks for sound in pairs of 962-frame callbacks every 40 ms; SDL's output kept 20 ms ready and
 * counted every pair as an underrun. The checks:
 *   - the sizes the policy picks for that device, for a phone with one 40 ms callback, and for a low-latency burst of 192 frames: never less than the stated floor, never above the
 *     stream's capacity or the ring, never shrinking;
 *   - a simulated device (a buffer, a steady drain, callbacks in pairs or singles at a fixed period, a count of underruns, a buffer size the app may set) fed by the output: the
 *     pair pattern plays without an underrun and without a gap in the samples; a device that needs more than the first guess ends up with a buffer that covers it, with no further
 *     underruns once it has grown;
 *   - a callback the ring cannot fill is silence for the rest, counted, and grows the fill; the volume applies; the ring wraps;
 *   - the stream is built the way the mode says (performance mode, float stereo, capacity request) and refused when the device does not give float stereo. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../src/platform/sound/p4snd_aaudio.h" /* (Izanagi tests/aaudio_output_test.c, 9f8123ba8; this tree has no ctest: build and run it by hand, see the header) */

#define P4SND_LATENCY_NORMAL_FOR_TEST 1

static int failures;

#define CHECK(cond, ...)                                  \
    do {                                                  \
        if (!(cond)) {                                    \
            fprintf(stderr, "aaudio_output_test: FAIL "); \
            fprintf(stderr, __VA_ARGS__);                 \
            fputc('\n', stderr);                          \
            failures++;                                   \
        }                                                 \
    } while (0)

/* ------------------------------------------------------------------ a simulated device */

typedef struct Sim {
    int32_t burst, capacity, bufsz;
    int32_t period_ms;       /* the device asks every period_ms */
    int32_t jitter_ms;       /* every 8th wake is this late */
    int32_t level;           /* frames queued in the device */
    int32_t xruns;
    int underrun_open;       /* the current dry spell is already counted */
    int32_t set_calls, last_set;
    int32_t perf_asked, capacity_asked, format, channels, rate;
    int32_t percb;           /* frames per data callback the stream reports (0 = unspecified) */
    int builder_calls, closed;
    /* what came out of the device */
    float expect_next;       /* the next ramp value (frames of music) */
    int32_t gaps;            /* frames that were silence where music was due */
    int32_t played;
} Sim;

static Sim sim;
static P4SndAa aa;
static float ringStore[P4AA_RING * 2];
static float rampNext;

static int32_t f_create(void **b) { sim.builder_calls++; *b = &sim; return P4AA_OK; }
static void f_nop1(void *b, int32_t v) { (void)b; (void)v; }
static void f_perf(void *b, int32_t v) { (void)b; sim.perf_asked = v; }
static void f_capacity(void *b, int32_t v) { (void)b; sim.capacity_asked = v; }
static void f_data(void *b, P4AaDataFn fn, void *u) { (void)b; (void)fn; (void)u; }
static void f_error(void *b, P4AaErrorFn fn, void *u) { (void)b; (void)fn; (void)u; }
static int32_t f_open(void *b, void **s) { (void)b; *s = &sim.closed; return P4AA_OK; }
static void f_delete(void *b) { (void)b; }
static int32_t f_close(void *s) { (void)s; sim.closed++; return P4AA_OK; }
static int32_t f_start(void *s) { (void)s; return P4AA_OK; }
static int32_t f_burst(void *s) { (void)s; return sim.burst; }
static int32_t f_percb(void *s) { (void)s; return sim.percb; }
static int32_t f_capacity_get(void *s) { (void)s; return sim.capacity; }
static int32_t f_buffer(void *s) { (void)s; return sim.bufsz; }
static int32_t f_set_buffer(void *s, int32_t n)
{
    (void)s;
    sim.set_calls++;
    sim.last_set = n;
    sim.bufsz = n > sim.capacity ? sim.capacity : n;
    return sim.bufsz;
}
static int32_t f_xruns(void *s) { (void)s; return sim.xruns; }
static int32_t f_rate(void *s) { (void)s; return sim.rate; }
static int32_t f_channels(void *s) { (void)s; return sim.channels; }
static int32_t f_format(void *s) { (void)s; return sim.format; }
static int32_t f_perf_get(void *s) { (void)s; return sim.perf_asked; }

static void fake_api(P4SndAaApi *a)
{
    memset(a, 0, sizeof *a);
    a->create_builder = f_create;
    a->set_direction = f_nop1;
    a->set_sharing = f_nop1;
    a->set_rate = f_nop1;
    a->set_channels = f_nop1;
    a->set_format = f_nop1;
    a->set_perf = f_perf;
    a->set_capacity = f_capacity;
    a->set_data = f_data;
    a->set_error = f_error;
    a->open_stream = f_open;
    a->delete_builder = f_delete;
    a->close = f_close;
    a->start = f_start;
    a->burst = f_burst;
    a->per_callback = f_percb;
    a->capacity = f_capacity_get;
    a->buffer = f_buffer;
    a->set_buffer = f_set_buffer;
    a->xruns = f_xruns;
    a->rate = f_rate;
    a->channels = f_channels;
    a->format = f_format;
    a->perf = f_perf_get;
}

static void render_ramp(void *ctx, float *out, int frames)
{
    (void)ctx;
    for (int i = 0; i < frames; i++) {
        out[i * 2] = rampNext;
        out[i * 2 + 1] = rampNext;
        rampNext += 1.0f;
    }
}

static void sim_reset(int32_t burst, int32_t capacity, int32_t period_ms, int mode)
{
    memset(&sim, 0, sizeof sim);
    sim.burst = burst;
    sim.capacity = capacity;
    sim.bufsz = capacity / 2;
    sim.percb = burst; /* the stream says the size of its data callbacks (as a Realme 9 Pro does: 962); the tests of an unspecified size zero it */
    sim.period_ms = period_ms;
    sim.format = P4AA_FORMAT_FLOAT;
    sim.channels = 2;
    sim.rate = 48000;
    memset(&aa, 0, sizeof aa);
    fake_api(&aa.api);
    aa.mode = mode;
    aa.rate = 48000;
    rampNext = 1.0f;
    sim.expect_next = 1.0f;
    p4snd_aa_ring_init(&aa, ringStore);
}

/* One device callback of `frames`, checked against the ramp. */
static void device_callback(int32_t frames, uint64_t now_ns)
{
    float out[4096 * 2];

    p4snd_aa_callback(&aa, &sim, out, frames, now_ns);
    for (int i = 0; i < frames; i++) {
        if (out[i * 2] == 0.0f) {
            sim.gaps++;
        } else {
            if (out[i * 2] != sim.expect_next) {
                sim.gaps++;
                sim.expect_next = out[i * 2];
            }
            sim.expect_next += 1.0f;
        }
    }
    sim.played += frames;
}

/* Runs the device for `ms` of simulated time in 1 ms steps: a steady drain of 48 frames per ms, a wake every period (the next jitter late), the output asked for what the device
 * has room for in callbacks of one burst back to back; the mixer thread pumps every step. Counts an underrun when the drain finds the device empty. */
static void run(int ms, int32_t wake_every_ms)
{
    static int64_t t_ms, next_wake;

    if (next_wake == 0 || t_ms > 1000000) {
        t_ms = 0;
        next_wake = 0;
    }
    for (int step = 0; step < ms; step++) {
        t_ms++;
        sim.level -= 48;
        if (sim.level <= 0) {
            sim.level = 0;
            if (!sim.underrun_open) {
                sim.xruns++;
                sim.underrun_open = 1;
            }
        }
        p4snd_aa_pump(&aa, render_ramp, NULL);
        if (t_ms >= next_wake) {
            const int32_t room = sim.bufsz - sim.level;
            int32_t asked = 0;
            uint64_t now = (uint64_t)t_ms * 1000000ull;
            int k = 0;

            while (asked + sim.burst <= room) {
                device_callback(sim.burst, now + (uint64_t)k * 20000ull);
                asked += sim.burst;
                k++;
            }
            sim.level += asked;
            if (asked > 0) {
                sim.underrun_open = 0;
            }
            next_wake = t_ms + wake_every_ms + ((t_ms / wake_every_ms) % 8 == 7 ? sim.jitter_ms : 0);
        }
    }
}

/* ------------------------------------------------------------------ the checks */

static void policy_checks(void)
{
    P4SndAaPolicy p;

    /* the Realme 9 Pro: bursts of 962 frames, asked in pairs */
    p4snd_aa_policy_init(&p, P4SND_LATENCY_NORMAL_FOR_TEST, 48000, 962, 3848);
    CHECK(p.buffer >= 2 * 962 && p.buffer >= 48000 / 25 && p.buffer <= 3848, "realme buffer %d", p.buffer);
    CHECK(p.fill >= 2 * 962 && p.fill >= 48000 * 3 / 100, "realme fill %d", p.fill);
    CHECK(p4snd_aa_policy_group(&p, 1924) == 1 || p.fill >= 1924 + 481, "group changes the fill");
    CHECK(p.fill >= 1924 + 962 / 2 && p.buffer >= 1924 + 962, "realme after a pair: fill %d buffer %d", p.fill, p.buffer);
    CHECK(p4snd_aa_policy_group(&p, 1924) == 0, "the same group again changes nothing");
    CHECK(p4snd_aa_policy_group(&p, 962) == 0, "a smaller group changes nothing");

    /* one callback of 40 ms */
    p4snd_aa_policy_init(&p, P4SND_LATENCY_NORMAL_FOR_TEST, 48000, 1920, 0);
    CHECK(p.buffer >= 2 * 1920 && p.fill >= 2 * 1920, "40 ms burst: buffer %d fill %d", p.buffer, p.fill);
    CHECK(p.fill <= P4AA_FILL_MAX, "fill %d above the cap", p.fill);

    /* a small burst still gets the floor in normal, and a short buffer in low */
    p4snd_aa_policy_init(&p, P4SND_LATENCY_NORMAL_FOR_TEST, 48000, 192, 4800);
    CHECK(p.buffer >= 48000 / 25 && p.fill >= 48000 * 3 / 100, "normal floor: buffer %d fill %d", p.buffer, p.fill);
    p4snd_aa_policy_init(&p, 0, 48000, 192, 1536);
    CHECK(p.buffer >= 2 * 192 && p.buffer < 48000 / 25, "low buffer %d", p.buffer);
    CHECK(p.fill >= 2 * 192 && p.fill <= 48000 / 50, "low fill %d", p.fill);

    /* growth: capped by the capacity and by the step count, never shrinking */
    p4snd_aa_policy_init(&p, P4SND_LATENCY_NORMAL_FOR_TEST, 48000, 962, 4000);
    {
        int32_t last_buffer = p.buffer, last_fill = p.fill;

        for (int i = 0; i < 100; i++) {
            p4snd_aa_policy_grow(&p, 1);
            CHECK(p.buffer >= last_buffer && p.fill >= last_fill, "sizes shrank");
            CHECK(p.buffer <= 4000, "buffer %d above the capacity", p.buffer);
            CHECK(p.fill <= P4AA_FILL_MAX, "fill %d above the cap", p.fill);
            last_buffer = p.buffer;
            last_fill = p.fill;
        }
        CHECK(p.steps <= P4AA_GROW_STEPS, "steps %d", p.steps);
    }

    /* a stream that says nothing (burst 0, capacity 0) still gets sane sizes */
    p4snd_aa_policy_init(&p, P4SND_LATENCY_NORMAL_FOR_TEST, 0, 0, 0);
    CHECK(p.burst == 480 && p.buffer >= 1920 && p.fill >= 1440, "unknown stream: burst %d buffer %d fill %d", p.burst, p.buffer, p.fill);
}

static void realme_pairs(void)
{
    sim_reset(962, 3848 * 2, 40, P4SND_LATENCY_NORMAL_FOR_TEST);
    CHECK(p4snd_aa_open_stream(&aa, NULL, NULL, NULL) == 0, "open");
    sim.level = 0;
    sim.underrun_open = 0;
    p4snd_aa_pump_to(&aa, aa.pol.buffer + aa.pol.burst / 2, render_ramp, NULL); /* what the output does before it starts the stream */
    run(10000, 40);
    /* the first guess leaves the simulated device 4 frames over each 40 ms: it may underrun while the sizes settle (the first wake finds it empty too), then not again */
    CHECK(sim.xruns <= 3, "the pair pattern underran the device %d times", sim.xruns);
    CHECK(aa.starved == 0, "the ring ran short %llu times on the pair pattern", (unsigned long long)aa.starved);
    {
        const int32_t settled = sim.xruns, gaps = sim.gaps;

        run(10000, 40);
        CHECK(sim.xruns == settled && aa.starved == 0, "underruns after it settled: device %d, ring %llu", sim.xruns - settled, (unsigned long long)aa.starved);
        CHECK(sim.gaps == gaps, "gaps in the samples after it settled: %d frames", sim.gaps - gaps);
    }
    CHECK(sim.gaps <= 962 * 3, "gaps in the samples: %d frames", sim.gaps);
    CHECK(aa.pol.group >= 1924, "the pair was not seen as one request (group %d)", aa.pol.group);
    CHECK(aa.pol.fill >= 1924 + 481, "ring fill %d does not cover a pair", aa.pol.fill);
}

static void hungry_device(void)
{
    /* a device that wakes every 80 ms with a jitter of 30 ms: the first guess is too short, so it underruns; the buffer grows until it does not */
    int32_t before;

    sim_reset(960, 9600, 80, P4SND_LATENCY_NORMAL_FOR_TEST);
    sim.jitter_ms = 30;
    CHECK(p4snd_aa_open_stream(&aa, NULL, NULL, NULL) == 0, "open");
    run(4000, 80);
    CHECK(aa.grown > 0, "the output never grew for a device that underran (xruns %d)", sim.xruns);
    CHECK(aa.pol.buffer >= 3840, "buffer %d does not cover the 80 ms the device drains between wakes", aa.pol.buffer);
    CHECK(aa.pol.buffer <= 9600, "buffer %d above the capacity", aa.pol.buffer);
    CHECK(sim.last_set == aa.pol.buffer, "the stream was told %d, policy says %d", sim.last_set, aa.pol.buffer);
    before = sim.xruns;
    run(20000, 80);
    CHECK(sim.xruns - before <= 2, "still underrunning after it grew: %d more in 20 s (buffer %d)", sim.xruns - before, aa.pol.buffer);
}

static void unspecified_callback(void)
{
    /* a stream that does not say its callback size: the unit is the burst, but not above 20 ms (a Galaxy S20+ with a big capacity says 2730) */
    sim_reset(2730, 8192, 40, P4SND_LATENCY_NORMAL_FOR_TEST);
    sim.percb = 0;
    CHECK(p4snd_aa_open_stream(&aa, NULL, NULL, NULL) == 0, "open unspecified");
    CHECK(aa.pol.burst == 960, "unit %d", aa.pol.burst);
    CHECK(aa.pol.buffer == 1920 && aa.pol.fill == 1920, "sizes buffer %d fill %d", aa.pol.buffer, aa.pol.fill);
    sim_reset(192, 1536, 4, 0);
    sim.percb = 0;
    CHECK(p4snd_aa_open_stream(&aa, NULL, NULL, NULL) == 0, "open low unspecified");
    CHECK(aa.pol.burst == 192 && aa.pol.buffer == 960, "low unit %d buffer %d", aa.pol.burst, aa.pol.buffer);
}

static void forced_small_start(void)
{
    /* the test knobs (P4PC_AAUDIO_BUFFER / P4PC_AAUDIO_FILL) start the sizes small; the growth must still find the device's needs */
    sim_reset(962, 3848 * 2, 40, P4SND_LATENCY_NORMAL_FOR_TEST);
    aa.force_buffer = 962;
    aa.force_fill = 500;
    CHECK(p4snd_aa_open_stream(&aa, NULL, NULL, NULL) == 0, "open forced");
    CHECK(aa.pol.buffer == 962 && aa.pol.fill == 500, "forced sizes buffer %d fill %d", aa.pol.buffer, aa.pol.fill);
    CHECK(sim.last_set == 962, "the stream was told %d", sim.last_set);
    sim.level = 0;
    p4snd_aa_pump_to(&aa, 1000, render_ramp, NULL);
    run(10000, 40);
    CHECK(aa.grown >= 1, "the output did not grow from a small start");
    CHECK(aa.pol.buffer >= 1924 + 962 && aa.pol.fill >= 1924 + 481, "after the pair pattern: buffer %d fill %d", aa.pol.buffer, aa.pol.fill);
    {
        const int32_t before = sim.xruns;
        const uint64_t starved = aa.starved;

        run(10000, 40);
        CHECK(sim.xruns == before && aa.starved == starved, "underruns after it had grown: device %d, ring %llu", sim.xruns - before,
              (unsigned long long)(aa.starved - starved));
    }
}

static void starved_callback(void)
{
    float out[2048 * 2];
    int32_t fill0;

    sim_reset(960, 9600, 40, P4SND_LATENCY_NORMAL_FOR_TEST);
    CHECK(p4snd_aa_open_stream(&aa, NULL, NULL, NULL) == 0, "open");
    fill0 = aa.pol.fill;
    for (int i = 0; i < 2048 * 2; i++) {
        out[i] = 9.0f;
    }
    CHECK(p4snd_aa_callback(&aa, &sim, out, 960, 1000000000ull) == 960, "an empty ring fills nothing");
    CHECK(out[0] == 0.0f && out[959 * 2 + 1] == 0.0f, "the unfilled frames are silence");
    CHECK(aa.starved == 1 && aa.starved_frames == 960, "starved %llu frames %llu", (unsigned long long)aa.starved, (unsigned long long)aa.starved_frames);
    CHECK(aa.pol.fill > fill0, "the fill did not grow after a starved callback (%d)", aa.pol.fill);

    /* the volume applies and the ring wraps */
    sim_reset(960, 9600, 40, P4SND_LATENCY_NORMAL_FOR_TEST);
    CHECK(p4snd_aa_open_stream(&aa, NULL, NULL, NULL) == 0, "open");
    atomic_store(&aa.gain, 0.5f);
    atomic_store(&aa.fill, 3000);
    {
        float next = 1.0f;
        int wrapped_ok = 1;

        for (int round = 0; round < 40; round++) {
            p4snd_aa_pump(&aa, render_ramp, NULL);
            CHECK(p4snd_aa_ready(&aa) >= 1500, "ready %d", p4snd_aa_ready(&aa));
            p4snd_aa_callback(&aa, &sim, out, 1500, 2000000000ull + (uint64_t)round * 50000000ull);
            for (int i = 0; i < 1500; i++) {
                if (out[i * 2] != next * 0.5f || out[i * 2 + 1] != next * 0.5f) {
                    wrapped_ok = 0;
                }
                next += 1.0f;
            }
        }
        CHECK(wrapped_ok, "samples out of order or wrong volume across the ring wrap (40 x 1500 frames through a ring of %d)", P4AA_RING);
        CHECK(next > P4AA_RING, "the test did not wrap the ring");
    }
}

static void open_checks(void)
{
    sim_reset(962, 3848, 40, P4SND_LATENCY_NORMAL_FOR_TEST);
    CHECK(p4snd_aa_open_stream(&aa, NULL, NULL, NULL) == 0, "open normal");
    CHECK(sim.perf_asked == P4AA_PERF_NONE, "normal asked performance mode %d", sim.perf_asked);
    CHECK(sim.capacity_asked == P4AA_CAPACITY_ASK, "normal asked for capacity %d", sim.capacity_asked);
    CHECK(sim.set_calls >= 1 && sim.last_set == aa.pol.buffer, "buffer size set %d (policy %d)", sim.last_set, aa.pol.buffer);
    CHECK(aa.fill == aa.pol.fill && aa.buffer_now >= 962 * 2, "fill %d buffer_now %d", aa.fill, aa.buffer_now);

    /* a legacy stream whose "burst" is about its buffer (a Galaxy S20+: 2730) but whose data callbacks are 1920 frames: the callback is the unit, not the burst */
    sim_reset(2730, 8192, 40, P4SND_LATENCY_NORMAL_FOR_TEST);
    sim.percb = 1920;
    CHECK(p4snd_aa_open_stream(&aa, NULL, NULL, NULL) == 0, "open legacy");
    CHECK(aa.burst_now == 2730 && aa.pol.burst == 1920 && aa.pol.buffer == 3840 && aa.pol.fill == 3840, "legacy sizes unit %d buffer %d fill %d", aa.pol.burst, aa.pol.buffer, aa.pol.fill);
    CHECK(aa.burst_now == 2730 && aa.per_callback_now == 1920, "the stream's numbers are kept for the log (%d, %d)", aa.burst_now, aa.per_callback_now);
    sim.level = 0;
    p4snd_aa_pump_to(&aa, aa.pol.buffer + aa.pol.burst / 2, render_ramp, NULL);
    sim.burst = 1920; /* the simulated device asks in callbacks of the callback size */
    run(8000, 40);
    CHECK(sim.xruns <= 1 && aa.starved == 0, "legacy stream underran: device %d, ring %llu", sim.xruns, (unsigned long long)aa.starved);
    CHECK(aa.group_now == 1920 || aa.group_now == 3840, "request group %d", aa.group_now);
    CHECK(aa.frames_max_now == 1920, "longest callback %d", aa.frames_max_now);
    CHECK(aa.pol.buffer < 8000, "the buffer was inflated to the capacity: %d", aa.pol.buffer);

    sim_reset(192, 1536, 4, 0);
    CHECK(p4snd_aa_open_stream(&aa, NULL, NULL, NULL) == 0, "open low");
    CHECK(sim.perf_asked == P4AA_PERF_LOW_LATENCY, "low asked performance mode %d", sim.perf_asked);
    CHECK(sim.capacity_asked == 0, "low must not ask for a bigger capacity (%d)", sim.capacity_asked);
    CHECK(aa.pol.buffer < 48000 / 25, "low buffer %d is not short", aa.pol.buffer);

    sim_reset(962, 3848, 40, P4SND_LATENCY_NORMAL_FOR_TEST);
    sim.format = 1; /* 16-bit PCM: not what was asked */
    CHECK(p4snd_aa_open_stream(&aa, NULL, NULL, NULL) != 0, "a stream that is not float must be refused");
    CHECK(sim.closed == 1, "the refused stream was not closed");
    sim_reset(962, 3848, 40, P4SND_LATENCY_NORMAL_FOR_TEST);
    sim.channels = 1;
    CHECK(p4snd_aa_open_stream(&aa, NULL, NULL, NULL) != 0, "a mono stream must be refused");
}

int main(void)
{
    policy_checks();
    realme_pairs();
    hungry_device();
    unspecified_callback();
    forced_small_start();
    starved_callback();
    open_checks();
    if (failures != 0) {
        fprintf(stderr, "aaudio_output_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("aaudio_output_test: ok\n");
    return 0;
}
