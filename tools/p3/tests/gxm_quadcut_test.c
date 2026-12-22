/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_quadcut_test.c -lm -o gxm_quadcut_test && ./gxm_quadcut_test
 * quadcut.h: over random blobs and crosses, every sample outside a quad's shape has alpha 0 and each inside lies in one triangle; the shape
 * has no crack: a side of one triangle is a whole side of another or lies on the shape's edge; every triangle turns one way. And which quads
 * are worth it. Each BROKEN variant (-DBROKEN=1 to 5, gxm_quadcut_broken.sh) must fail. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../../src/render/gxm/alphatest.h"
#include "../../../src/render/gxm/quadcut.h"

#define W 64
#define H 64
static uint32_t sSeed = 1;
static int below(int n) { return (int)((sSeed = sSeed * 1664525u + 1013904223u) >> 8) % n; }

static float sample(const uint8_t *alpha, float u, float v)
{
    const float x = u * W - 0.5f, y = v * H - 0.5f, fx = x - floorf(x), fy = y - floorf(y);
    const int cx = (int)floorf(x) + W, cy = (int)floorf(y) + H;
#define TEXEL(i, j) ((float)alpha[(cy + (j)) % H * W + (cx + (i)) % W] / 255.0f)
    return (TEXEL(0, 0) * (1 - fx) + TEXEL(1, 0) * fx) * (1 - fy) + (TEXEL(0, 1) * (1 - fx) + TEXEL(1, 1) * fx) * fy;
}

/* The triangles that hold p, and those it lies on a side of. */
static void holding(const GxmQuadShape *s, const float p[2], int *in, int *near)
{
    *in = *near = 0;
    for (int t = 0; t < s->indices; t += 3) {
        const float *a = s->at[s->index[t]], *b = s->at[s->index[t + 1]], *c = s->at[s->index[t + 2]];
        const float e = gxm_support_cross(a, b, p), f = gxm_support_cross(b, c, p), g = gxm_support_cross(c, a, p);
        if (e > 1e-6f && f > 1e-6f && g > 1e-6f) ++*in;
        else if (e > -1e-6f && f > -1e-6f && g > -1e-6f) ++*near;
    }
}

/* No point of the shape lies inside a triangle's side. */
static void no_crack(const GxmQuadShape *s)
{
    for (int t = 0; t < s->indices; t++) {
        const float *a = s->at[s->index[t]], *b = s->at[s->index[t % 3 == 2 ? t - 2 : t + 1]];
        for (int k = 0; k < s->points; k++) {
            const float *p = s->at[k], along = (p[0] - a[0]) * (b[0] - a[0]) + (p[1] - a[1]) * (b[1] - a[1]);
            const float whole = (b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]);
            assert(!(fabsf(gxm_support_cross(a, b, p)) < 1e-7f && along > 1e-6f && along < whole - 1e-6f));
        }
    }
}

int main(void)
{
    static uint8_t alpha[W * H];
    static GxmSupportBand band[H + 1];
    uint8_t identity[1024];
    for (int i = 0; i < 1024; i++) identity[i] = (uint8_t)(i / 4);
    int cut = 0;
    for (int n = 0; n < 300; n++) {
        memset(alpha, 0, sizeof alpha);
        const int x0 = 16 + below(32), y0 = 16 + below(32), r = 6 + below(20), thin = 1 + below(3);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const int dx = abs(x - x0), dy = abs(y - y0);
                if (n % 2 ? (dx < thin && dy < r) || (dy < thin && dx < r) : dx * dx + dy * dy < r * r + below(r * 4)) alpha[y * W + x] = (uint8_t)(1 + below(255));
            }
        if (n % 5 == 0) alpha[below(H) * W] = 200; /* wraps to the far side */
        float area;
        const int bands = gxm_alpha_bands(identity, alpha, 8, W, H, 0, band, &area);
        const GxmSupportBand uv = n % 3 == 0 ? (GxmSupportBand){0.25f, 0.1f, 0.75f, 0.9f} : (GxmSupportBand){0.0f, 0.0f, 1.0f, 1.0f};
        GxmQuadShape s;
        gxm_quad_shape(band, bands, &uv, &s);
        assert(s.points <= GXM_QUAD_POINTS && s.indices <= GXM_QUAD_INDICES);
        if (s.indices == 0) continue;
        cut += s.share <= GXM_QUAD_MAX_SHARE;
#if BROKEN == 1
        for (int k = 0; k < s.points; k++) s.at[k][0] = 0.5f + (s.at[k][0] - 0.5f) * 0.9f; /* too narrow */
#elif BROKEN == 2
        s.indices -= 3; /* a hole */
#elif BROKEN == 3
        memcpy(&s.index[s.indices - 3], s.index, 3 * sizeof *s.index); /* a triangle twice */
#elif BROKEN == 4
        const uint16_t swap = s.index[1]; /* turned over */
        s.index[1] = s.index[2], s.index[2] = swap;
#endif
        float sum = 0.0f;
        for (int t = 0; t < s.indices; t += 3) {
            const float twice = gxm_support_cross(s.at[s.index[t]], s.at[s.index[t + 1]], s.at[s.index[t + 2]]);
            assert(twice > 0.0f);
            sum += twice * 0.5f;
        }
        assert(fabsf(sum - s.share) < 1e-4f);
        no_crack(&s);
        for (int j = 0; j < 2 * H; j++)
            for (int i = 0; i < 2 * W; i++) {
                const float p[2] = {((float)i + 0.37f) / (2 * W), ((float)j + 0.41f) / (2 * H)};
                int in, near;
                holding(&s, p, &in, &near);
                assert(in <= 1);
                if (in == 0 && near == 0) assert(sample(alpha, uv.u0 + p[0] * (uv.u1 - uv.u0), uv.v0 + p[1] * (uv.v1 - uv.v0)) == 0.0f);
            }
    }
    assert(cut > 200);

    /* a quad 2 by 2 at w = 1 over the whole of a 960 by 544 target, then farther, smaller and behind */
    float clip[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    const float at[3] = {-1, -1, 0}, across[3] = {2, 0, 0}, along[3] = {0, 2, 0};
#if BROKEN == 5
    const float fog[2] = {0.0f, INFINITY};
#else
    const float fog[2] = {2.0f, 10.0f};
#endif
    const float anywhere[2] = {0.0f, INFINITY};
    assert(gxm_quad_worth(clip, at, across, along, anywhere, 960, 544, 0.4f, 32));
    assert(!gxm_quad_worth(clip, at, across, along, anywhere, 960, 544, 0.999f, 32));
    assert(!gxm_quad_worth(clip, at, across, along, anywhere, 32, 32, 0.4f, 32));
    assert(!gxm_quad_worth(clip, at, across, along, fog, 960, 544, 0.4f, 32)); /* the fog's start lies beyond it */
    clip[0][3] = 1.995f; /* a four-hundredth of it on the target */
    assert(!gxm_quad_worth(clip, at, across, along, anywhere, 960, 544, 0.4f, 32));
    clip[0][3] = 0.0f;
    clip[3][3] = -1.0f;
    assert(!gxm_quad_worth(clip, at, across, along, anywhere, 960, 544, 0.4f, 32));
    printf("%d shapes worth cutting\n", cut);
    return 0;
}
