/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_raycut_test.c -lm -o gxm_raycut_test && ./gxm_raycut_test
 * raycut.h: over random beams, every sample outside a ray's shape gives a fragment the GS's alpha 0, and each sample lies in at most one of
 * the shape's triangles, points on a shared side aside. Each BROKEN variant (-DBROKEN=1 to 5, gxm_raycut_broken.sh) must fail. */
#include <assert.h>
#include <stdio.h>
#include "../../../src/render/gxm/alphatest.h"
#include "../../../src/render/gxm/raycut.h"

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

int main(void)
{
    static uint8_t alpha[W * H];
    int cut = 0, strips = 0;
    for (int n = 0; n < 300; n++) {
        memset(alpha, 0, sizeof alpha);
        for (int beam = 0; beam < 2; beam++) {
            const int top = 2 + below(14), bottom = 1 + below(8), middle = beam * 32 + 16 + below(5) - 2;
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++)
                    if (abs(x - middle) <= top + (bottom - top) * y / H) alpha[y * W + x] = (uint8_t)(2 + 2 * below(127));
        }
        const int fades = n % 2, side = n / 2 % 2;
        const GxmSupportBand uv = {side * 0.5f, 0.0f, side * 0.5f + 0.5f, 1.0f};
        GxmRayShape s;
        gxm_ray_shape(alpha, W, H, &uv, fades, &s);
        assert(s.points <= GXM_RAY_POINTS && s.indices <= GXM_RAY_INDICES);
        if (s.share > GXM_RAY_MAX_SHARE) continue;
        cut++;
        strips += s.points > GXM_RAY_CORNERS;
#if BROKEN == 1
        for (int k = 0; k < s.points; k++) s.at[k][0] = 0.5f + (s.at[k][0] - 0.5f) * 0.85f; /* too narrow */
#elif BROKEN == 2
        if (s.points > GXM_RAY_CORNERS) s.indices -= 9; /* no strip */
#elif BROKEN == 3
        for (int k = 0; k < 3; k++) s.index[s.indices + k - 3] = s.index[k]; /* a triangle twice */
#endif
        for (int j = 0; j < 4 * H; j++)
            for (int i = 0; i < 2 * W; i++) {
                const float p[2] = {((float)i + 0.37f) / (2 * W), ((float)j + 0.41f) / (4 * H)};
                int in = 0;
                for (int t = 0; t < s.indices; t += 3) {
                    const float *a = s.at[s.index[t]], *b = s.at[s.index[t + 1]], *c = s.at[s.index[t + 2]];
                    const float e = gxm_support_cross(a, b, p), f = gxm_support_cross(b, c, p), g = gxm_support_cross(c, a, p);
                    in += (e > 1e-6f && f > 1e-6f && g > 1e-6f) || (e < -1e-6f && f < -1e-6f && g < -1e-6f);
                }
                assert(in <= 1);
                const float a = sample(alpha, uv.u0 + p[0] * 0.5f, p[1]) * (fades ? p[1] : 1.0f);
                int near = 0; /* on a shared side: in neither by the margin above */
                for (int t = 0; t < s.indices && !in; t++) {
                    const float *q = s.at[s.index[t]], *r = s.at[s.index[t % 3 == 2 ? t - 2 : t + 1]];
                    near |= fabsf(gxm_support_cross(q, r, p)) <= 2e-6f;
                }
                assert(in || near || gxm_gs_alpha(a) == 0.0f);
            }
    }
    assert(cut > 100 && strips > 20);
    const float pos[8][3] = {{0, 0, 0}, {1, 0, 0}, {0, 2, 0}, {1, 2, 0}, {2, 0, 0}, {2, 2, 0}, {5, 0, 0}, {5, 2, 0}};
    const float uv[4][2] = {{0, 0}, {0.5f, 0}, {0, 1}, {0.5f, 1}};
    const uint8_t colour[4][4] = {{9, 9, 9, 0}, {9, 9, 9, 0}, {1, 2, 3, 255}, {1, 2, 3, 255}}, uneven[4][4] = {{9, 9, 9, 0}, {8, 9, 9, 0}};
    const uint16_t a[3] = {0, 1, 3}, b[3] = {0, 3, 2}, sideways[3] = {0, 1, 2};
    uint16_t corner[4];
    GxmSupportBand rect;
    assert(gxm_ray_quad(a, b, pos, uv, colour, H, corner, &rect) && corner[1] == 1 && corner[2] == 2 && rect.u1 == 0.5f);
    assert(!gxm_ray_quad(a, b, pos, uv, uneven, H, corner, &rect) && !gxm_ray_quad(a, sideways, pos, uv, colour, H, corner, &rect));
    static GxmRaySides sides;
    assert(!gxm_ray_joined(&sides, pos[0], pos[1], pos[3], pos[2]));
#if BROKEN == 4
    memset(&sides, 0, sizeof sides);
#endif
    assert(gxm_ray_joined(&sides, pos[1], pos[4], pos[5], pos[3]));
    /* Two unlit rays on one point, then two lit ones apart: the mesh is cut. A lit one beside a lit one: whole. */
    const uint8_t unlit[4][4] = {{0}};
    const float point[4][3] = {{0}};
    const uint16_t whole[4] = {0, 1, 2, 3}, beside[4] = {1, 4, 3, 5};
    memset(&sides, 0, sizeof sides);
    for (int k = 0; k < 2; k++) {
#if BROKEN == 5
        assert(!gxm_ray_joined(&sides, point[0], point[1], point[3], point[2])); /* the sides added before the light is looked at */
#endif
        assert(gxm_ray_next(&sides, point, unlit, whole) == GXM_RAY_UNLIT);
    }
    const uint8_t lit[6][4] = {{0}, {0}, {9, 9, 9, 255}, {9, 9, 9, 255}, {0}, {9, 9, 9, 255}};
    assert(gxm_ray_next(&sides, pos, lit, whole) == GXM_RAY_LIT && gxm_ray_next(&sides, pos, lit, beside) == GXM_RAY_JOINED);
    printf("gxm_raycut_test: %d shapes, %d with a strip\n", cut, strips);
}
