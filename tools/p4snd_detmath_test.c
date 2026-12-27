/* Host test of the audio mixer's deterministic math (src/platform/sound/p4snd_detmath.c, hd_bank.c's ADSR converter).
 *
 * It prints an FNV-1a hash over every value the mixer can ask for, so the same program built for Linux i386, Linux x86-64, win32 and win64
 * (run under Wine) can be compared with `diff`:
 *   gain    p4snd_db10_amp, and the two gains of p4snd_cri_gains for every pan -20..20, for vol_db10 -1100..+10 (clamped to 0..-959; 0.0 below)
 *   adsr    p4hd_adsr_to_env over a1 = 0..65535 with a2 = 0, and a2 = 0..65535 with every sustain level (a1 = 0..15): each of the six float
 *           fields depends on separable register bits, so this covers every distinct output
 *   decay   p4snd_decay_factor for the distinct decay / sustain-decay / release times the converter produced
 *   limiter p4snd_soft_limit (the output stage's tanh knee) over about 3,000 float bit patterns from 0.85 to 12, both signs, and a grid of 80,001 decimals
 * It also checks p4snd_cri_gains against levels the retail CRI_ADXI.IRX computes (its pan routine at IOP 0x27e4 run in an R3000 interpreter) and exits 1 on a difference.
 * `--list` prints the distinct times (float bits) with their decay factors (float bits) for tools/p4snd_detmath_check.py, which compares them with the
 * exactly rounded value of 0.001f^(1/(seconds*48000)). `--rtz` runs everything with the SSE rounding mode set to round-toward-zero (the EE mode of the game
 * thread) to show that the functions are independent of it. `--old` adds `O` lines: the host's powf(0.001f, 1 / (seconds * 48000)) of the old mixer, and
 * `OS` lines: the old limiter with the host's tanhf.
 *
 * Build (from the repo root; any of clang -m32 / clang x86_64 / i686-w64-mingw32-clang / x86_64-w64-mingw32-clang):
 *   cc -O2 -ffp-contract=off -msse2 -mfpmath=sse(32-bit only) -Iinclude -Isrc/platform/sound tools/p4snd_detmath_test.c -o detmath_test
 */
#include "../src/platform/sound/p4snd_detmath.c"
#include "../src/platform/sound/hd_bank.c"

#include <math.h>
#include <stdio.h>
#include <string.h>

static uint64_t fnv(uint64_t h, uint64_t v)
{
    int i;

    for (i = 0; i < 8; i++) {
        h = (h ^ (v & 0xff)) * 1099511628211ULL;
        v >>= 8;
    }
    return h;
}

static uint64_t dbits(double d)
{
    uint64_t u;

    memcpy(&u, &d, 8);
    return u;
}

static uint32_t fbits(float f)
{
    uint32_t u;

    memcpy(&u, &f, 4);
    return u;
}

static int cmp32(const void *a, const void *b)
{
    const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;

    return x < y ? -1 : x > y;
}

#define MAXT 4000000
static uint32_t times[MAXT];
static int ntimes;

static void add_time(float seconds)
{
    if (seconds > 0.0005f && ntimes < MAXT) {
        times[ntimes++] = fbits(seconds);
    }
}

static void adsr_one(uint16_t a1, uint16_t a2, uint64_t *h)
{
    P4SndEnv e;

    p4hd_adsr_to_env(a1, a2, &e);
    *h = fnv(*h, fbits(e.attack));
    *h = fnv(*h, fbits(e.decay));
    *h = fnv(*h, fbits(e.sustain));
    *h = fnv(*h, fbits(e.sustain_decay));
    *h = fnv(*h, fbits(e.release));
    add_time(e.decay);
    add_time(e.sustain_decay);
    add_time(e.release);
}

static float old_soft_limit(float x) /* the limiter of the mixer before p4snd_detmath: the host's tanhf */
{
    const float ax = x < 0.0f ? -x : x;
    float y;

    if (!(ax > 0.9f)) {
        return x;
    }
    y = 0.9f + (1.0f - 0.9f) * tanhf((ax - 0.9f) / (1.0f - 0.9f));
    if (y > 1.0f) {
        y = 1.0f;
    }
    return x < 0.0f ? -y : y;
}

static float grid[80001]; /* i / 10000 for i = -40000..40000, made before the rounding mode is changed (a float divide would differ in round-toward-zero) */

static uint64_t limiter_hash(int list, int old)
{
    uint64_t h = 1469598103934665603ULL;
    uint32_t b;
    int i;

    /* every float from 0.85 to 12 in steps of 4093 bit patterns (about 3,000 values, both signs), and a decimal grid */
    for (b = 0x3f59999au; b < 0x41400000u; b += 4093u) {
        float x, y, ny;

        memcpy(&x, &b, 4);
        y = p4snd_soft_limit(x);
        ny = p4snd_soft_limit(-x);
        h = fnv(fnv(fnv(h, b), fbits(y)), fbits(ny));
        if (list && x > 0.9f) {
            printf("S %08x %08x\n", (unsigned)b, (unsigned)fbits(y));
            if (old) {
                printf("OS %08x %08x\n", (unsigned)b, (unsigned)fbits(old_soft_limit(x)));
            }
        }
    }
    for (i = 0; i <= 80000; i++) {
        h = fnv(h, fbits(p4snd_soft_limit(grid[i])));
    }
    h = fnv(h, fbits(p4snd_soft_limit(1000.0f)));
    return h;
}

/* The two 8-bit levels of the retail module; 255 is a gain of 1, any other level is level / 256. */
static int check_gains(void)
{
    static const struct {
        int vol, pan, left, right;
    } want[] = {
        {0, 0, 180, 180}, {0, -15, 255, 0}, {0, 15, 0, 255}, {0, -5, 220, 127}, {0, 10, 65, 246}, {0, 20, 0, 255}, {-60, -15, 128, 0}, {-999, 0, 0, 0},
    };
    int bad = 0;
    size_t i;

    for (i = 0; i < sizeof want / sizeof want[0]; i++) {
        const float wl = want[i].left == 255 ? 1.0f : (float)want[i].left / 256.0f;
        const float wr = want[i].right == 255 ? 1.0f : (float)want[i].right / 256.0f;
        float l, r;

        p4snd_cri_gains(want[i].vol, want[i].pan, &l, &r);
        if (l != wl || r != wr) {
            printf("FAIL gains(%d, %d) = %f %f, retail %f %f\n", want[i].vol, want[i].pan, l, r, wl, wr);
            bad++;
        }
    }
    return bad;
}

int main(int argc, char **argv)
{
    int list = 0, rtz = 0, old = 0, i, n = 0;
    uint64_t hg = 1469598103934665603ULL, ha = hg, hd = hg;
    uint32_t last = 0;
    uint32_t a1, a2;

    for (i = 0; i <= 80000; i++) {
        grid[i] = (float)(i - 40000) / 10000.0f;
    }
    for (i = 1; i < argc; i++) {
        list |= strcmp(argv[i], "--list") == 0;
        rtz |= strcmp(argv[i], "--rtz") == 0;
        old |= strcmp(argv[i], "--old") == 0;
    }
#if defined(__SSE2__)
    if (rtz) {
        _mm_setcsr(_mm_getcsr() | 0x6000u | 0x8000u | 0x0040u); /* round toward zero, flush-to-zero, denormals-are-zero: the EE mode */
    }
#endif
    for (i = -1100; i <= 10; i++) {
        int pan;

        hg = fnv(hg, dbits(p4snd_db10_amp(i)));
        for (pan = -20; pan <= 20; pan++) {
            float l, r;

            p4snd_cri_gains(i, pan, &l, &r);
            hg = fnv(fnv(hg, fbits(l)), fbits(r));
        }
    }
    for (a1 = 0; a1 < 65536; a1++) {
        adsr_one((uint16_t)a1, 0, &ha);
    }
    for (a2 = 0; a2 < 65536; a2++) {
        for (a1 = 0; a1 < 16; a1++) {
            adsr_one((uint16_t)a1, (uint16_t)a2, &ha);
        }
    }
    qsort(times, (size_t)ntimes, sizeof times[0], cmp32);
    for (i = 0; i < ntimes; i++) {
        if (i == 0 || times[i] != times[i - 1]) {
            float s;
            float f;

            memcpy(&s, &times[i], 4);
            f = p4snd_decay_factor(s, 48000.0);
            hd = fnv(fnv(hd, times[i]), fbits(f));
            n++;
            if (list) {
                printf("T %08x %08x\n", (unsigned)times[i], (unsigned)fbits(f));
            }
            if (old) { /* what the mixer computed before: the host's powf (the factor of one frame, in float) */
                printf("O %08x %08x\n", (unsigned)times[i], (unsigned)fbits(powf(0.001f, 1.0f / (s * 48000.0f))));
            }
            last = times[i];
        }
    }
    (void)last;
    printf("gain %016llx\nadsr %016llx\ndecay %016llx (%d distinct times of %d)\nlimiter %016llx\n", (unsigned long long)hg, (unsigned long long)ha,
           (unsigned long long)hd, n, ntimes, (unsigned long long)limiter_hash(list, old));
    printf("db10_amp(-624) = %016llx, db10_amp(-508) = %016llx, decay_factor(66 ms) = %08x\n", (unsigned long long)dbits(p4snd_db10_amp(-624)),
           (unsigned long long)dbits(p4snd_db10_amp(-508)), (unsigned)fbits(p4snd_decay_factor(0.066f, 48000.0)));
    return check_gains() != 0;
}
