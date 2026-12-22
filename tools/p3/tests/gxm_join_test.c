/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_join_test.c -lm -o gxm_join_test && ./gxm_join_test
 * join.h over random quads: a pixel whose centre a quad comes near is in its reach, reaches told apart share no pixel, and joined indices
 * draw the same triangles with the same winding, in order. gxm_join_broken.sh: the variants it must catch. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/render/gxm/join.h"

#define CHECK(ok, what) do { if (!(ok)) { printf("case %u: %s\n", sCase, what); exit(1); } } while (0)
enum { W = 48, H = 32, CASES = 60000 };
static unsigned sCase;

static unsigned below(unsigned n)
{
    static uint32_t x = 88172645u;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return x % n;
}

/* The pixels whose centres lie in triangle abc moved by up to the GPU's rounding (0.2 pixel, inside join.h's). */
static void cover(uint8_t hit[H][W], const float p[3][2])
{
    const float area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]), side = area < 0.0f ? -1.0f : 1.0f;
    if (area == 0.0f) return;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int in = 1;
            for (int k = 0; k < 3; k++) {
                const float *a = p[k], *b = p[(k + 1) % 3], ex = b[0] - a[0], ey = b[1] - a[1];
                in &= side * (ex * ((float)y + 0.5f - a[1]) - ey * ((float)x + 0.5f - a[0])) >= -0.2f * sqrtf(ex * ex + ey * ey);
            }
            const float cx = (float)x + 0.5f, cy = (float)y + 0.5f;
            in &= cx >= fminf(p[0][0], fminf(p[1][0], p[2][0])) - 0.2f && cx <= fmaxf(p[0][0], fmaxf(p[1][0], p[2][0])) + 0.2f;
            in &= cy >= fminf(p[0][1], fminf(p[1][1], p[2][1])) - 0.2f && cy <= fmaxf(p[0][1], fmaxf(p[1][1], p[2][1])) + 0.2f;
            hit[y][x] |= (uint8_t)in;
        }
}

static GxmReach quad(uint8_t hit[H][W])
{
    GxmImVertex v[4] = {0};
    float p[4][2];
    const float step = below(2) ? 1.0f : 1.0f / 16.0f, left = (float)below(800) * 0.0625f - 1.0f, top = (float)below(560) * 0.0625f - 1.0f;
    const float x0 = floorf(left / step) * step, y0 = floorf(top / step) * step, wide = (float)below(200) * 0.0625f, high = (float)below(160) * 0.0625f;
    const float slant = below(3) == 0 ? (float)below(64) * 0.0625f : 0.0f, w = below(3) == 0 ? 0.5f + (float)below(8) : 1.0f;
    for (int k = 0; k < 4; k++) {
        p[k][0] = x0 + (k & 1 ? wide : 0.0f) + (k & 2 ? slant : 0.0f), p[k][1] = y0 + (k & 2 ? high : 0.0f) + (k & 1 ? slant : 0.0f);
        v[k].pos[0] = (p[k][0] / W * 2.0f - 1.0f) * w, v[k].pos[1] = (1.0f - p[k][1] / H * 2.0f) * w, v[k].pos[3] = w;
    }
    memset(hit, 0, H * W);
    cover(hit, (const float (*)[2])p), cover(hit, (const float (*)[2])p + 1);
    return gxm_reach(v, 4, W, H);
}

static unsigned apart, empty;

static void check_reach(void)
{
    static uint8_t a[H][W], b[H][W];
    const GxmReach ra = quad(a), rb = quad(b);
    const int separate = gxm_reach_apart(ra, rb);
    int shared = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            CHECK(!a[y][x] || ((float)x >= ra.x0 && (float)x < ra.x1 && (float)y >= ra.y0 && (float)y < ra.y1), "a pixel outside the quad's reach");
            shared |= a[y][x] && b[y][x];
        }
    CHECK(!separate || !shared, "a pixel of two quads told apart");
    apart += (unsigned)separate, empty += (unsigned)gxm_reach_none(ra);
}

/* The triangles as GXM assembles them, each from its lowest corner on, those with no area left out. */
static unsigned triangles(int strip, const uint16_t *index, uint32_t count, uint32_t base, uint32_t (*out)[3])
{
    unsigned n = 0;
    for (uint32_t t = 0; strip ? t + 2 < count : t * 3 + 2 < count; t++) {
        const uint32_t at = strip ? t : t * 3, odd = strip && (t & 1u);
        const uint32_t c[3] = {base + index[at + odd], base + index[at + 1 - odd], base + index[at + 2]};
        if (c[0] == c[1] || c[1] == c[2] || c[0] == c[2]) continue;
        memcpy(out[n++], c, sizeof c);
    }
    return n;
}

static void check_indices(void)
{
    static uint16_t memory[1024];
    static uint32_t want[1024][3], got[1024][3];
    const int strip = (int)below(2);
    GxmJoin join = {memory, 0, 0, 0};
    unsigned wanted = 0;
    uint32_t vertices = 0, room = 0;
    for (unsigned n = 1 + below(12); n > 0; n--) {
        uint16_t index[12];
        const uint32_t own = 3 + below(6), count = strip ? 4 + 2 * below(4) : 3 + 3 * below(3);
        for (uint32_t i = 0; i < count; i++) index[i] = (uint16_t)below(own);
        wanted += triangles(strip, index, count, vertices, want + wanted);
        gxm_join(&join, strip, index, count, own);
        vertices += own, room += count + 2;
    }
    CHECK(join.count <= room && join.vertices == vertices, "the room or the vertices taken");
    CHECK(triangles(strip, memory, join.count, 0, got) == wanted, "the triangles' count");
    CHECK(memcmp(want, got, wanted * sizeof *want) == 0, "the triangles, their order or their winding");
}

int main(void)
{
    for (sCase = 0; sCase < CASES; sCase++) check_reach(), check_indices();
    CHECK(apart > CASES / 10 && empty > CASES / 100, "too few quads apart, or empty, to tell");
    GxmImVertex v[5] = {0};
    for (int k = 0; k < 5; k++) v[k].pos[3] = 1.0f;
    const GxmReach all[] = {gxm_reach(v, 5, W, H), (v[2].pos[3] = -1.0f, gxm_reach(v, 4, W, H)), (v[2].pos[3] = 1.0f, v[2].pos[0] = NAN, gxm_reach(v, 4, W, H))};
    for (unsigned k = 0; k < 3; k++) CHECK(all[k].x0 == 0.0f && all[k].y0 == 0.0f && all[k].x1 == W && all[k].y1 == H, "many vertices, or one behind the eye, reach all");
    printf("gxm_join_test: ok, %u pairs apart, %u quads empty, of %d\n", apart, empty, CASES);
    return 0;
}
