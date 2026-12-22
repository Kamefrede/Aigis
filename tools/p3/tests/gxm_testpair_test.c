/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_testpair_test.c -lm -o gxm_testpair_test && ./gxm_testpair_test
 * testpair.h: over random meshes, eyes and texel alphas, a mesh drawn by its groups gives every ray the colours, in order, and the depth
 * that a passing half with depth and a failing half without give it. Each BROKEN variant (-DBROKEN=1 to 7, gxm_testpair_broken.sh) must
 * fail. */
#include <assert.h>
#include <stdio.h>
#include "../../../src/render/gxm/testpair.h"

#define TRIANGLES 40u
#define TEX 32
#define FB_ONLY_AT_95 0x15fbu
static uint32_t sSeed = 1;
static int below(int n) { return (int)((sSeed = sSeed * 1664525u + 1013904223u) >> 8) % n; }
static float unit(void) { return (float)below(1 << 20) / (float)(1 << 20); }

typedef struct {
    float depth;
    int passes, hit;
} Fragment;

static uint8_t sTexel[TEX * TEX];

static float bilinear(float u, float v)
{
    const float x = u * TEX - 0.5f, y = v * TEX - 0.5f, fx = x - floorf(x), fy = y - floorf(y);
    const int cx = (int)floorf(x) + 64 * TEX, cy = (int)floorf(y) + 64 * TEX;
#define AT(i, j) ((float)sTexel[(cy + (j)) % TEX * TEX + (cx + (i)) % TEX] / 255.0f)
    return (AT(0, 0) * (1 - fx) + AT(1, 0) * fx) * (1 - fy) + (AT(0, 1) * (1 - fx) + AT(1, 1) * fx) * fy;
}

/* Triangle t along the ray from the eye: none within 1e-4 of a side, where rounding decides. *close: another decision rounding makes. */
static Fragment cast(const float *eye, const float *ray, const float (*pos)[3], const float (*uv)[2], const uint8_t *alpha, float material, uint32_t t, float threshold, int *close)
{
    const float *a = pos[t * 3], *b = pos[t * 3 + 1], *c = pos[t * 3 + 2];
    double m[3][3], rhs[3], det, s[3];
    for (int k = 0; k < 3; k++) {
        m[k][0] = b[k] - a[k];
        m[k][1] = c[k] - a[k];
        m[k][2] = -ray[k];
        rhs[k] = eye[k] - a[k];
    }
#define DET(p) (p[0][0] * (p[1][1] * p[2][2] - p[1][2] * p[2][1]) - p[0][1] * (p[1][0] * p[2][2] - p[1][2] * p[2][0]) + p[0][2] * (p[1][0] * p[2][1] - p[1][1] * p[2][0]))
    det = DET(m);
    if (fabs(det) < 1e-7) {
        *close = 1;
        return (Fragment){0};
    }
    for (int k = 0; k < 3; k++) {
        double r[3][3];
        memcpy(r, m, sizeof r);
        for (int j = 0; j < 3; j++) r[j][k] = rhs[j];
        s[k] = DET(r) / det;
    }
    const double w[3] = {1.0 - s[0] - s[1], s[0], s[1]};
    for (int k = 0; k < 3; k++) *close |= fabs(w[k]) < 1e-4;
    if (w[0] < 0 || w[1] < 0 || w[2] < 0 || s[2] <= 0) return (Fragment){0};
    float at[2] = {0, 0}, vertex = 0;
    for (uint32_t k = 0; k < 3; k++) {
        for (int j = 0; j < 2; j++) at[j] += (float)w[k] * uv[t * 3 + k][j];
        vertex += (float)w[k] * (float)alpha[t * 3 + k] / 255.0f;
    }
    const float value = bilinear(at[0], at[1]) * vertex * material;
    *close |= fabsf(value - threshold) < 1e-5f;
    return (Fragment){(float)s[2], value >= threshold, 1};
}

/* gxm_pair_pixels against the same in doubles: a triangle's area on the target, or its box's where that is less. */
static double pixels_wanted(const float clip[4][4], const float *const corner[3], double width, double height)
{
    double at[3][2], lo[2] = {1e30, 1e30}, hi[2] = {-1e30, -1e30};
    for (int c = 0; c < 3; c++) {
        double v[4];
        for (int r = 0; r < 4; r++) v[r] = (double)clip[r][0] * corner[c][0] + (double)clip[r][1] * corner[c][1] + (double)clip[r][2] * corner[c][2] + clip[r][3];
        if (v[3] <= 0.0 || v[2] < -v[3]) return 0.0;
        at[c][0] = (v[0] / v[3] + 1.0) * 0.5 * width, at[c][1] = (1.0 - v[1] / v[3]) * 0.5 * height;
        for (int a = 0; a < 2; a++) lo[a] = fmin(lo[a], at[c][a]), hi[a] = fmax(hi[a], at[c][a]);
    }
    const double box = fmax(fmin(hi[0], width) - fmax(lo[0], 0.0), 0.0) * fmax(fmin(hi[1], height) - fmax(lo[1], 0.0), 0.0);
    return fmin(box, 0.5 * fabs((at[1][0] - at[0][0]) * (at[2][1] - at[0][1]) - (at[2][0] - at[0][0]) * (at[1][1] - at[0][1])));
}

static void pixels(void)
{
    unsigned some = 0, none = 0;
    for (int n = 0; n < 200000; n++) {
        float clip[4][4], p[3][3];
        for (int r = 0; r < 4; r++)
            for (int k = 0; k < 4; k++) clip[r][k] = 2.0f * unit() - 1.0f + (r == 3 && k == 3 ? 1.5f : 0.0f);
        for (int c = 0; c < 3; c++)
            for (int k = 0; k < 3; k++) p[c][k] = 2.0f * unit() - 1.0f;
        const float *const corner[3] = {p[0], p[1], p[2]};
#ifdef __ARM_NEON
        float32x4_t seen[4];
        for (int k = 0; k < 4; k++) seen[k] = vld1q_f32((const float[4]){clip[0][k], clip[1][k], clip[2][k], clip[3][k]});
#else
        const float (*seen)[4] = clip;
#endif
        const double wanted = pixels_wanted(clip, corner, 960, 544), got = gxm_pair_pixels(seen, corner, 960, 544);
        int edge = 0; /* a corner so near the eye or the near plane that rounding decides */
        for (int c = 0; c < 3; c++) {
            const float w = clip[3][0] * p[c][0] + clip[3][1] * p[c][1] + clip[3][2] * p[c][2] + clip[3][3];
            const float z = clip[2][0] * p[c][0] + clip[2][1] * p[c][1] + clip[2][2] * p[c][2] + clip[2][3];
            edge |= fabsf(w) < 0.01f || fabsf(z + w) < 1e-4f;
        }
        if (edge) continue;
        assert(fabs(got - wanted) <= 0.02 + 1e-3 * wanted);
        some += wanted > 0.0, none += wanted == 0.0;
    }
    assert(some > 10000 && none > 10000);
}

/* gxm_pair_texels against each texel of the same box read on its own: boxes of any width that wrap round the texture. */
static void texels_by_one(void)
{
    enum { W = 64, H = 32 };
    static uint8_t texel[H][W];
    for (int n = 0; n < 4000; n++) {
        for (int i = 0; i < W * H; i++) texel[i / W][i % W] = (uint8_t)(100 + below(20));
        for (int i = 0; i < 6; i++) texel[below(H)][below(W)] = (uint8_t)below(256);
        const int x = below(W * 2) - W / 2, y = below(H * 2) - H / 2, wide = 1 + below(W - 4), high = 1 + below(H - 4);
        /* corners at the texels' middles, a sample of which can read half a texel round it */
        const float a[2] = {((float)x + 0.5f) / W, ((float)y + 0.5f) / H}, b[2] = {((float)(x + wide) + 0.5f) / W, a[1]}, c[2] = {a[0], ((float)(y + high) + 0.5f) / H};
        uint8_t range[2], least = 255, most = 0;
        const uint32_t read = gxm_pair_texels(&texel[0][0], W, H, a, b, c, range);
        for (int v = y - 1; v <= y + high + 1; v++)
            for (int u = x - 1; u <= x + wide + 1; u++) {
                const uint8_t one = texel[(v + 2 * H) % H][(u + 2 * W) % W];
                if (one < least) least = one;
                if (one > most) most = one;
            }
        assert(range[0] == least && range[1] == most && read != 0);
    }
}

int main(void)
{
    pixels();
    unsigned rays = 0, hits = 0, apart = 0, single = 0, many = 0, one = 0, tooMany = 0;
    for (int n = 0; n < 6000; n++) {
        static float pos[TRIANGLES * 3][3], uv[TRIANGLES * 3][2];
        static uint8_t alpha[TRIANGLES * 3];
        uint16_t index[TRIANGLES * 3];
        const int room = n % 3, solid = below(3);
        for (int y = 0; y < TEX; y++)
            for (int x = 0; x < TEX; x++) sTexel[y * TEX + x] = (uint8_t)(x < TEX / 2 ? 220 + below(36) : y < TEX / 2 ? below(100) : below(256));
        const uint32_t triangles = 2u + (uint32_t)below((int)TRIANGLES - 1);
        for (uint32_t i = 0; i < triangles * 3; i++) {
            index[i] = (uint16_t)i;
            if (room == 0) { /* scattered */
                for (int k = 0; k < 3; k++) pos[i][k] = unit() * 2 - 1;
            } else { /* patches of a curved wall, or of flat floors that may overlap */
                const uint32_t cell = i / 6, corner = (const uint32_t[6]){0, 1, 2, 2, 1, 3}[i % 6];
                const float s = (float)(cell % 5 + (corner & 1)) / 5, r = (float)(cell / 5 + (corner >> 1)) / 4;
                pos[i][0] = s * 2 - 1;
                pos[i][1] = r * 2 - 1;
                pos[i][2] = room == 1 ? (s - 0.5f) * (s - 0.5f) + (r - 0.5f) * (r - 0.5f) : cell % 7 == 6 ? 0.2f : 0.0f;
            }
            const float tile = solid == 0 ? 0.0f : 0.5f * (float)below(2);
            if (i % 3 == 0) uv[i][0] = tile + 0.05f + unit() * 0.4f, uv[i][1] = unit() * 0.4f;
            else for (int k = 0; k < 2; k++) uv[i][k] = uv[i - i % 3][k] + (unit() - 0.5f) * (solid == 2 ? 0.8f : 0.05f);
            alpha[i] = (uint8_t)(solid == 2 ? below(256) : 230 + below(26));
        }
        const float material = n % 5 == 0 ? 0.8f : 1.0f;
        /* a camera of its own turn and mirror */
        const float eye[3] = {unit() * 3 - 1.5f, unit() * 3 - 1.5f, (unit() * 1.5f + 0.3f) * (n % 2 ? 1.0f : -1.0f)};
        const float look = eye[2] > 0 ? -1.0f : 1.0f, mirror = n % 7 == 0 ? -1.0f : 1.0f;
        const float clip[4][4] = {{mirror, 0, 0, -mirror * eye[0]}, {0, 1, 0, -eye[1]}, {0, 0, look, -look * eye[2] - 0.1f}, {0, 0, look, -look * eye[2]}};
        float found[3];
        int turn = 0;
        assert(gxm_pair_eye(clip, found, &turn));
        for (int k = 0; k < 3; k++) assert(fabsf(found[k] - eye[k]) < 1e-5f);

        uint8_t kind[TRIANGLES];
        for (uint32_t t = 0; t < triangles; t++) {
            uint8_t range[4] = {0, 0, 255, 0};
            gxm_pair_texels(sTexel, TEX, TEX, uv[t * 3], uv[t * 3 + 1], uv[t * 3 + 2], range);
            for (uint32_t k = 0; k < 3; k++) {
                if (alpha[t * 3 + k] < range[2]) range[2] = alpha[t * 3 + k];
                if (alpha[t * 3 + k] > range[3]) range[3] = alpha[t * 3 + k];
            }
#if BROKEN == 1
            range[0] = range[1]; /* the texture's most alone */
#elif BROKEN == 2
            range[2] = range[3]; /* the vertices' most alone */
#endif
            kind[t] = gxm_pair_class(FB_ONLY_AT_95, range, material);
        }
        GxmPairHides hides = gxm_pair_hides_begin(index, triangles, &pos[0][0]);
        uint32_t compared = 0, steps = 0;
        while (hides.made < hides.triangles) compared += gxm_pair_hides_more(&hides, index, &pos[0][0], 1u + (uint32_t)below(60)), steps++;
        assert(hides.triangles == triangles && compared == triangles * (triangles - 1u) / 2u && steps >= 1u);
#if BROKEN == 3
        memset(hides.clear, 0xff, triangles * GXM_PAIR_FACTS * hides.words * sizeof *hides.clear); /* nothing hides anything */
#elif BROKEN == 4
        for (uint32_t t = 0; t < triangles; t++) /* the far side for the near one */
            for (uint32_t k = 0; k < hides.words; k++) {
                uint32_t *c = hides.clear + t * GXM_PAIR_FACTS * hides.words, x = c[k];
                c[k] = c[hides.words + k];
                c[hides.words + k] = x;
            }
#endif
        const int drawn = below(3) - 1, unproven = n % 11 == 0;
        GxmPairGroup group[GXM_PAIR_GROUPS];
#if BROKEN == 5
        turn = -turn;
#endif
        const uint32_t groups = gxm_pair_groups(unproven ? NULL : &hides, kind, triangles, unproven ? NULL : found, turn, drawn, group);
        free(hides.plane);
        if (groups == 0) {
            tooMany++;
            continue;
        }
        uint32_t next = 0;
        for (uint32_t g = 0; g < groups; g++) {
            assert(group[g].first == next && group[g].end > next);
            next = group[g].end;
            apart += group[g].kind == GXM_PAIR_APART;
            single += group[g].kind == GXM_PAIR_PASSES || group[g].kind == GXM_PAIR_FAILS;
#if BROKEN == 6
            if (group[g].kind == GXM_PAIR_FAILS) group[g].kind = GXM_PAIR_PASSES;
#elif BROKEN == 7
            if (group[g].kind == GXM_PAIR_PASSES) group[g].kind = GXM_PAIR_FAILS;
#endif
        }
        assert(next == triangles);
        one += groups == 1 && triangles > 8;
        many += groups > 1;

        const float threshold = gxm_alpha_test(FB_ONLY_AT_95, 1, -1.0f, 1.0f).threshold;
        for (int k = 0; k < 60; k++) {
            const float to[3] = {unit() * 2 - 1, unit() * 2 - 1, unit() * 0.6f - 0.1f}, ray[3] = {to[0] - eye[0], to[1] - eye[1], to[2] - eye[2]};
            Fragment f[TRIANGLES];
            int close = 0;
            for (uint32_t t = 0; t < triangles; t++) {
                f[t] = cast(eye, ray, pos, uv, alpha, material, t, threshold, &close);
                if (!f[t].hit) continue;
                const float *a = pos[t * 3], *b = pos[t * 3 + 1], *c = pos[t * 3 + 2];
                float s[3][2];
                const float *v[3] = {a, b, c};
                int behind = 0;
                for (int i = 0; i < 3; i++) {
                    const float w = look * (v[i][2] - eye[2]);
                    behind |= w <= 0;
                    s[i][0] = mirror * (v[i][0] - eye[0]) / w;
                    s[i][1] = (v[i][1] - eye[1]) / w;
                }
                if (behind) { /* the winding is the clipped part's: left to the plane's side in the code, not judged here */
                    close |= drawn != 0;
                    continue;
                }
                const float area = (s[1][0] - s[0][0]) * (s[2][1] - s[0][1]) - (s[2][0] - s[0][0]) * (s[1][1] - s[0][1]);
                if (drawn != 0 && (area > 0 ? 1 : -1) != drawn) f[t].hit = 0;
            }
            for (uint32_t t = 0; t < triangles; t++)
                for (uint32_t u = 0; u < t; u++) close |= f[t].hit && f[u].hit && fabsf(f[t].depth - f[u].depth) < 1e-4f;
            if (close) continue;
            rays++;
            float want = 100.0f, got = 100.0f;
            uint64_t wanted = 0, given = 0; /* the triangles whose colour reaches the pixel; both walk them in order */
            for (uint32_t t = 0; t < triangles; t++) {
                if (!f[t].hit || f[t].depth > want) continue;
                wanted |= 1ull << t;
                hits++;
                if (f[t].passes) want = f[t].depth;
            }
            for (uint32_t g = 0; g < groups; g++) {
                const int kindOf = group[g].kind;
                for (uint32_t t = group[g].first; t < group[g].end; t++) {
                    if (!f[t].hit || f[t].depth > got) continue;
                    given |= 1ull << t;
                    if (kindOf == GXM_PAIR_PASSES || (kindOf == GXM_PAIR_BOTH && f[t].passes)) got = f[t].depth;
                }
                for (uint32_t t = group[g].first; t < group[g].end && kindOf == GXM_PAIR_APART; t++)
                    if (f[t].hit && f[t].depth <= got && (kind[t] == GXM_PAIR_PASSES || (kind[t] == GXM_PAIR_TESTED && f[t].passes))) got = f[t].depth;
            }
            assert(wanted == given && want == got);
        }
    }
    texels_by_one();
    printf("%u rays, %u fragments; %u groups apart, %u of one kind; %u meshes of several, %u of more than 8 triangles in one, %u of too many\n", rays, hits, apart, single,
           many, one, tooMany);
    assert(rays > 100000 && hits > 100000 && apart > 1000 && single > 1000 && many > 500 && one > 200);

    /* worth: a wall over the screen pays for its draws, a sliver does not */
    const float wall[4][3] = {{-1, -1, 1}, {1, -1, 1}, {-1, 1, 1}, {1, 1, 1}}, sliver[4][3] = {{0, 0, 1}, {0.01f, 0, 1}, {0, 0.01f, 1}, {0.01f, 0.01f, 1}};
    const float clip[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, -0.1f}, {0, 0, 1, 0}};
    const uint16_t quad[6] = {0, 1, 2, 2, 1, 3};
    const uint8_t tested[2] = {GXM_PAIR_TESTED, GXM_PAIR_TESTED};
    const GxmPairGroup two[2] = {{0, 1, GXM_PAIR_APART}, {1, 2, GXM_PAIR_APART}};
    assert(gxm_pair_worth(two, 2, tested, quad, &wall[0][0], clip, 960, 544) && !gxm_pair_worth(two, 2, tested, quad, &sliver[0][0], clip, 960, 544));
    puts("gxm_testpair_test: ok");
    return 0;
}
