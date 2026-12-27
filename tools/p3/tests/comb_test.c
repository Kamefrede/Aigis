/* comb.c takes the combs out of pictures that hold two moments and leaves every other picture alone. Its NEON code gives the bytes of its C code.
 *
 *   comb_test                  the made-up pictures below
 *   comb_test W H < planes     the NEON and C code on decoded 4:2:0 pictures of that size, one after the other
 *
 * comb_test.sh builds it with comb.c twice: the plain C (c_*) and the NEON code (neon_*) over the host's stand-in for arm_neon.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "comb.h"

#define SIDE(name)                                                                                                                                   \
    P4CombKind name##_test(const P4CombPicture *, const P4CombPicture *);                                                                 \
    void name##_clean(const P4CombPicture *, const P4CombPicture *, int, P4CombKind, const P4CombPicture *);
SIDE(c)
SIDE(neon)

enum { W = P4COMB_MAX_WIDTH, H = P4COMB_MAX_HEIGHT, BYTES = W * H * 3 / 2 };
typedef uint8_t Film[BYTES];

static P4CombPicture picture(uint8_t *bytes, int w, int h)
{
    return (P4CombPicture){w, h, {bytes, bytes + w * h, bytes + w * h * 5 / 4}, {w, w / 2, w / 2}};
}

static int failures;

static void expect(int right, const char *what)
{
    if (right) return;
    failures++;
    fprintf(stderr, "comb_test: FAIL %s\n", what);
}

/* Both builds judge and clean the picture; returns the verdict, with the clean picture in `out` (the picture itself when it has no combs). */
static P4CombKind run(uint8_t *now, uint8_t *before, int before_combed, uint8_t *out, int w, int h)
{
    static Film other;
    const size_t bytes = (size_t)w * h * 3 / 2;
    const P4CombPicture n = picture(now, w, h), b = picture(before, w, h), o = picture(out, w, h), o2 = picture(other, w, h);
    const P4CombKind v = c_test(&n, &b);

    expect(neon_test(&n, &b) == v, "the NEON code judges as the C code");
    memcpy(out, now, bytes);
    if (v == P4COMB_NONE) return v;
    memcpy(other, now, bytes);
    c_clean(&n, &b, before_combed, v, &o);
    neon_clean(&n, &b, before_combed, v, &o2);
    expect(memcmp(out, other, bytes) == 0, "the NEON code cleans as the C code");
    return v;
}

static uint8_t clamp(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

/* A film picture: a soft background, a tilted bar and a disc that move with `time`, and some noise of its own. */
static void draw(uint8_t *out, int time, int light)
{
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const int dx = x - 100 - time * 9, dy = y - 200 - time * 2;
            const int bar = (x + y / 3 + time * 7) % 160 < 40, disc = dx * dx + dy * dy < 60 * 60;
            out[y * W + x] = clamp((60 + x / 16 + y / 16 + bar * 70 + disc * 90 + rand() % 3) * light / 100);
        }
    for (int y = 0; y < H / 2; y++)
        for (int x = 0; x < W / 2; x++) out[W * H + y * W / 2 + x] = clamp(100 + time * 5), out[W * H * 5 / 4 + y * W / 2 + x] = clamp(150 - time * 5);
}

/* The even lines of one moment and the odd ones of another; the colours are a mix, as the films' are. */
static void two_moments(uint8_t *out, const uint8_t *even, const uint8_t *odd)
{
    for (int y = 0; y < H; y++) memcpy(out + y * W, (y % 2 ? odd : even) + y * W, W);
    for (int i = W * H; i < BYTES; i++) out[i] = (uint8_t)((even[i] + odd[i]) / 2);
}

/* 24 pictures brought to 30: A, B, B+C, C+D, D. */
static void pulldown(void)
{
    static Film a, b, c, d, bc, cd, out;

    draw(a, 0, 100), draw(b, 1, 100), draw(c, 2, 100), draw(d, 3, 100);
    two_moments(bc, b, c);
    two_moments(cd, c, d);
    expect(run(b, a, 0, out, W, H) == P4COMB_NONE, "a whole picture after a whole one is left alone");
    expect(run(bc, b, 0, out, W, H) == P4COMB_WEAVE && memcmp(out, b, BYTES) == 0, "the first combed picture is film picture B, colours too");
    expect(run(cd, bc, 1, out, W, H) == P4COMB_WEAVE && memcmp(out, c, W * H) == 0, "the second combed picture is film picture C");
    expect(run(d, cd, 1, out, W, H) == P4COMB_NONE, "the whole picture after two combed ones is left alone");
}

/* A mouth that moves in a still picture. */
static void small_motion(void)
{
    static Film a, b, ab, out;

    draw(a, 0, 100);
    memcpy(b, a, BYTES);
    for (int y = 300; y < 330; y++) memset(b + y * W + 400, 200, 40);
    two_moments(ab, a, b);
    expect(run(ab, a, 0, out, W, H) == P4COMB_WEAVE && memcmp(out, a, W * H) == 0, "a small comb in a still picture is taken out");
}

/* Two moments that the picture before has no part of. */
static void fill(void)
{
    static Film before, a, b, ab, out;
    int far = 0;

    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            before[y * W + x] = 50;
            a[y * W + x] = (uint8_t)(80 + x / 8);
            b[y * W + x] = (uint8_t)(x > 200 && x < 500 ? 200 : 80 + x / 8);
        }
    memset(before + W * H, 128, BYTES - W * H), memset(a + W * H, 128, BYTES - W * H), memset(b + W * H, 128, BYTES - W * H);
    two_moments(ab, a, b);
    expect(run(ab, before, 0, out, W, H) == P4COMB_FILL, "a combed picture that nothing completes is filled");
    for (int y = 1; y < H - 1; y += 2)
        for (int x = 0; x < W; x++) far += abs(out[y * W + x] - a[y * W + x]) > 1;
    expect(far == 0, "a filled picture has no comb left");
    for (int y = 0; y < H; y += 2) far += memcmp(out + y * W, ab + y * W, W) != 0;
    expect(far == 0, "a filled picture keeps its even lines");
}

static void left_alone(void)
{
    static Film a, b, out;

    draw(a, 0, 100), draw(b, 40, 100);
    expect(run(b, a, 0, out, W, H) == P4COMB_NONE, "a hard cut is left alone");
    draw(b, 0, 60);
    expect(run(b, a, 0, out, W, H) == P4COMB_NONE, "a fade is left alone");
    expect(run(a, a, 0, out, W, H) == P4COMB_NONE, "a still picture is left alone");

    /* one bright line in two, still, then moved down by one line, then after a cut */
    for (int y = 0; y < H; y++) memset(a + y * W, y % 2 ? 200 : 40, W), memset(b + y * W, y % 2 ? 40 : 200, W);
    expect(run(a, a, 0, out, W, H) != P4COMB_WEAVE, "still stripes are not woven");
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) a[y * W + x] = (x + y) % 4 < 2 && y % 4 < 2 ? 210 : 90, b[y * W + x] = (x + y) % 4 < 2 && (y + 1) % 4 < 2 ? 210 : 90;
    expect(run(a, a, 0, out, W, H) == P4COMB_NONE, "a still dot screen is left alone");
    expect(run(b, a, 0, out, W, H) == P4COMB_NONE, "a moving dot screen is left alone");
    for (int y = 0; y < H; y++) memset(a + y * W, y % 6 == 0 ? 220 : 60, W);
    draw(b, 0, 100);
    expect(run(a, b, 0, out, W, H) == P4COMB_NONE, "thin horizontal lines after a cut are left alone");

    /* credits: strokes one and two lines thick, that scroll by one and by two lines a picture */
    for (int by = 1; by <= 2; by++) {
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const int letter = x / 9 % 5 != 0 && x % 9 < 7;
                const int row = y % 24, moved = (y + by) % 24;
                a[y * W + x] = letter && (row == 3 || row == 9 || row == 10 || row == 16 || (row > 3 && row < 16 && x % 9 < 2)) ? 235 : 16;
                b[y * W + x] = letter && (moved == 3 || moved == 9 || moved == 10 || moved == 16 || (moved > 3 && moved < 16 && x % 9 < 2)) ? 235 : 16;
            }
        expect(run(b, a, 0, out, W, H) == P4COMB_NONE, "credits that scroll are left alone");
    }
}

/* Noise reaches every branch of the counts, at every size a film has. */
static void noise(void)
{
    static Film a, b, out;
    static const int size[][2] = {{640, 448}, {640, 368}, {512, 448}};

    for (int i = 0; i < 60; i++) {
        const int span = 1 + rand() % 255, base = rand() % (257 - span);
        for (int k = 0; k < BYTES; k++) a[k] = (uint8_t)(base + rand() % span), b[k] = rand() % 4 ? a[k] : (uint8_t)(base + rand() % span);
        if (i % 3 == 0) /* rows of either picture, so that verdicts differ */
            for (int y = 1; y < H; y += 2) memset(a + y * W, base, W);
        run(a, b, i & 1, out, size[i % 3][0], size[i % 3][1]);
    }
}

static int film(int w, int h)
{
    static Film pictures[2], out;
    const size_t bytes = (size_t)w * h * 3 / 2;
    int n = 0, combed = 0, kinds[3] = {0};

    if (w > W || h > H || w % 2 || h % 2) return 2;
    for (; fread(pictures[n % 2], 1, bytes, stdin) == bytes; n++) {
        if (n == 0) continue;
        const P4CombKind kind = run(pictures[n % 2], pictures[(n + 1) % 2], combed, out, w, h);
        combed = kind != P4COMB_NONE;
        kinds[kind]++;
    }
    printf("comb_test: %d pictures, %d woven, %d filled, NEON and C %s\n", n, kinds[P4COMB_WEAVE], kinds[P4COMB_FILL], failures ? "DIFFER" : "equal");
    return n == 0 || failures != 0;
}

int main(int argc, char **argv)
{
    if (argc == 3) return film(atoi(argv[1]), atoi(argv[2]));
    pulldown();
    small_motion();
    fill();
    left_alone();
    noise();
    if (failures == 0) printf("comb_test: OK\n");
    return failures != 0;
}
