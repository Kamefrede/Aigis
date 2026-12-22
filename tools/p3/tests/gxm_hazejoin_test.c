/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_hazejoin_test.c -o gxm_hazejoin_test && ./gxm_hazejoin_test
 * hazejoin.h: a segment's layers drawn at its first one's place leave the frame the recorded order leaves. gxm_hazejoin_broken.sh breaks it. */
#include <assert.h>
#include <stdio.h>
#include "../../../src/render/gxm/hazejoin.h"

#define DRAWS 8

typedef struct {
    GxmHazeStep step;
    int takes; /* what it adds, takes off or blends in, in levels */
} Drawn;

static int blended(int cd, const Drawn *d)
{
    const int half = (cd + d->takes) / 2;
    if (d->step.blend == GXM_HAZE_OVER) return half;
    const int sum = d->step.blend == GXM_HAZE_ADD ? cd + d->takes : cd - d->takes;
    return sum < 0 ? 0 : sum > 255 ? 255 : sum;
}

static int recorded(const Drawn *d, int cd)
{
    for (int i = 0; i < DRAWS; i++) cd = blended(cd, &d[i]);
    return cd;
}

/* The segment each draw is a layer of, 0 for none, numbered from 1. */
static int segments(const Drawn *d, int of[DRAWS])
{
    GxmHazeRun run = {0};
    int count = 0;
    for (int i = 0; i < DRAWS; i++) {
        const int wasOpen = run.open, does = gxm_haze_step(&run, &d[i].step);
        assert(!(does & GXM_HAZE_ENDS) || wasOpen);
        const int starts = (does & GXM_HAZE_JOINS) && (!wasOpen || (does & GXM_HAZE_ENDS));
        count += starts;
        of[i] = does & GXM_HAZE_JOINS ? count : 0;
        assert(!of[i] || (run.open && !d[i].step.fullSize && run.subtracts == (d[i].step.blend == GXM_HAZE_SUBTRACT)));
    }
    return count;
}

static int summed(const Drawn *d, const int of[DRAWS], int cd)
{
    int done = 0;
    for (int i = 0; i < DRAWS; i++) {
        if (of[i] == 0) {
            cd = blended(cd, &d[i]);
        } else if (of[i] > done) {
            done = of[i];
            for (int k = i; k < DRAWS; k++)
                if (of[k] == done) cd = blended(cd, &d[k]);
        }
    }
    return cd;
}

static int count_of(const uint8_t kinds[DRAWS][3])
{
    Drawn d[DRAWS];
    int of[DRAWS];
    for (int i = 0; i < DRAWS; i++) d[i] = (Drawn){{kinds[i][0], kinds[i][1], kinds[i][2], 0}, 0};
    return segments(d, of);
}

int main(void)
{
    static const uint8_t blends[4] = {GXM_HAZE_OVER, GXM_HAZE_ADD, GXM_HAZE_SUBTRACT, 0};
    uint32_t seed = 1;
    long moved = 0;
    for (long frame = 0; frame < 2000000; frame++) {
        Drawn d[DRAWS];
        int of[DRAWS];
        for (int i = 0; i < DRAWS; i++) {
            seed = seed * 1664525u + 1013904223u;
            const uint8_t blend = blends[(seed >> 28) % 3u];
            const int kind = (int)((seed >> 24) % 4u); /* a layer, a layer finer than the target, a mesh, neither */
            const uint8_t fullSize = blend != GXM_HAZE_OVER && (kind == 1 || kind == 2);
            d[i] = (Drawn){{blend, kind < 2, fullSize, (uint8_t)((seed >> 22) & 1u)}, (int)((seed >> 12) & 0xffu)};
        }
        segments(d, of);
        for (int cd = 0; cd < 256; cd += 51) assert(summed(d, of, cd) == recorded(d, cd));
        for (int i = 1; i < DRAWS; i++) moved += of[i] != 0 && of[i - 1] == 0;
    }
    assert(moved > 0);

    /* Nyx's smoke: a layer, meshes that subtract, a fine layer, layers. One sum, not three. */
    const uint8_t s = GXM_HAZE_SUBTRACT, a = GXM_HAZE_ADD, o = GXM_HAZE_OVER;
    assert(count_of((const uint8_t[DRAWS][3]){{s, 1, 0}, {s, 0, 1}, {s, 0, 1}, {s, 1, 1}, {s, 1, 0}, {s, 1, 0}, {s, 1, 1}, {s, 0, 0}}) == 1);
    /* An added layer joins over-blended ones past a mesh that adds, an over-blended one does not. */
    assert(count_of((const uint8_t[DRAWS][3]){{o, 1, 0}, {a, 0, 1}, {a, 1, 0}, {a, 1, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}}) == 1);
    assert(count_of((const uint8_t[DRAWS][3]){{o, 1, 0}, {a, 0, 1}, {o, 1, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}}) == 2);
    /* An over-blended layer past an added one: the frame clamps the sum before it is covered (e-hanged-1919). */
    assert(count_of((const uint8_t[DRAWS][3]){{o, 1, 0}, {a, 1, 0}, {o, 1, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}}) == 2);
    /* Strega's smoke: small sharp sprites, then large soft ones. Two segments, the second with none of the first's fine area. */
    const GxmHazeStep small = {o, 1, 0, 0}, large = {o, 1, 0, 1}, sum = {a, 1, 0, 1};
    GxmHazeRun run = {0};
    assert(gxm_haze_step(&run, &small) == GXM_HAZE_JOINS && gxm_haze_step(&run, &small) == GXM_HAZE_JOINS);
    assert(gxm_haze_step(&run, &large) == (GXM_HAZE_JOINS | GXM_HAZE_ENDS) && run.open);
    assert(gxm_haze_step(&run, &sum) == (GXM_HAZE_JOINS | GXM_HAZE_ENDS) && run.added);
    const float share = 1.0f / 64.0f;
    assert(gxm_haze_apart(100.0f, 100.0f, 50.0f, 0.0f, share));
    assert(!gxm_haze_apart(100.0f, 100.0f, 50.0f, 50.0f, share)); /* the next small one stays with the small ones */
    assert(!gxm_haze_apart(100.0f, 1.0f, 50.0f, 0.0f, share));    /* boss-2921: a little fine area hides under coarse layers */
    assert(!gxm_haze_apart(100.0f, 40.0f, 50.0f, 0.0f, share));   /* bossfine-2837: one fine layer among coarse ones splits no segment */
    assert(!gxm_haze_apart(0.0f, 0.0f, 50.0f, 0.0f, share));
    puts("gxm_hazejoin_test: ok");
    return 0;
}
