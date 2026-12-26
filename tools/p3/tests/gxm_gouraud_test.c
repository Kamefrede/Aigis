/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_gouraud_test.c -lm -o gxm_gouraud_test && ./gxm_gouraud_test
 * gouraud.h against the GS's own arithmetic, over random triangles and light rays: the colour a projected mesh shows at a pixel is the plane
 * through its corners' colours on the screen, and its texture coordinates are the perspective ones. gxm_gouraud_broken.sh breaks it. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../../src/render/gxm/gouraud.h"
#include "../../../src/render/gxm/indices.h"

static uint32_t sSeed = 7;
static int sLost;
static float random_in(float lo, float hi)
{
    sSeed = sSeed * 1664525u + 1013904223u;
    return lo + (hi - lo) * (float)(sSeed >> 8) / 16777216.0f;
}

static void expect(int held, const char *what)
{
    if (held) return;
    printf("wrong: %s\n", what);
    exit(1);
}

/* Shares of three screen points at (x, y); 0 when it is outside. */
static int shares(const double p[3][2], double x, double y, double out[3])
{
    const double area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
    if (fabs(area) < 1e-3) return 0;
    out[1] = ((x - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (y - p[0][1])) / area;
    out[2] = ((p[1][0] - p[0][0]) * (y - p[0][1]) - (x - p[0][0]) * (p[1][1] - p[0][1])) / area;
    out[0] = 1.0 - out[1] - out[2];
    return out[0] >= 0.0 && out[1] >= 0.0 && out[2] >= 0.0;
}

static GxmImVertex corner(float w)
{
    GxmImVertex v = {.fog = 1.0f};
    v.pos[0] = random_in(-1, 1) * w, v.pos[1] = random_in(-1, 1) * w, v.pos[2] = w * 1.002f - 2.002f, v.pos[3] = w; /* near plane at w = 1 */
    for (int i = 0; i < 4; i++) v.col[i] = random_in(0, 1);
    for (int i = 0; i < 2; i++) v.uv[i] = random_in(-2, 2);
    return v;
}

/* What the GS shows of three corners in front of the eye at a point of the screen. */
static int gs_shows(const GxmImVertex *v, double x, double y, double colour[4], double uv[2])
{
    double p[3][2], share[3], q = 0;
    for (int k = 0; k < 3; k++) p[k][0] = v[k].pos[0] / v[k].pos[3], p[k][1] = v[k].pos[1] / v[k].pos[3];
    if (!shares(p, x, y, share)) return 0;
    for (int k = 0; k < 3; k++) q += share[k] / v[k].pos[3];
    for (int i = 0; i < 4; i++) colour[i] = share[0] * v[0].col[i] + share[1] * v[1].col[i] + share[2] * v[2].col[i];
    for (int i = 0; i < 2; i++) uv[i] = (share[0] * v[0].uv[i] / v[0].pos[3] + share[1] * v[1].uv[i] / v[1].pos[3] + share[2] * v[2].uv[i] / v[2].pos[3]) / q;
    return 1;
}

/* What a projected vertex triple shows there: every output straight across the screen (w is 1), the texture coordinates over the third. */
static int projected_shows(const GxmImVertex *v, double x, double y, double colour[4], double uv[2])
{
    double p[3][2], share[3], q = 0;
    for (int k = 0; k < 3; k++) {
        expect(v[k].pos[3] == 1.0f, "a projected vertex keeps its depth");
        p[k][0] = v[k].pos[0], p[k][1] = v[k].pos[1];
    }
    if (!shares(p, x, y, share)) return 0;
    for (int k = 0; k < 3; k++) q += share[k] * v[k].fog;
    for (int i = 0; i < 4; i++) colour[i] = share[0] * v[0].col[i] + share[1] * v[1].col[i] + share[2] * v[2].col[i];
    for (int i = 0; i < 2; i++) uv[i] = (share[0] * v[0].uv[i] + share[1] * v[1].uv[i] + share[2] * v[2].uv[i]) / q;
    return 1;
}

/* The planes a triangle's corners are outside of together, and the polygon they leave, as a list of triangles. */
static int near_cut(const GxmImVertex v[3], GxmImVertex list[6])
{
    GxmImVertex polygon[GXM_GOURAUD_CORNERS];
    unsigned crossed = 0;
    for (int k = 0; k < 3; k++) crossed |= gxm_gouraud_outside(&v[k], P4_VIEW_NEAR_BIT);
    const int corners = gxm_gouraud_cut(&v[0], &v[1], &v[2], crossed, polygon);
    expect(corners <= 4, "the corners the near plane leaves");
    int count = 0;
    for (int k = 2; k < corners; k++) list[count++] = polygon[0], list[count++] = polygon[k - 1], list[count++] = polygon[k];
    return count;
}

static void triangles(void)
{
    int compared = 0, cut = 0;
    for (int n = 0; n < 4000; n++) {
        GxmImVertex v[3], out[6];
        int behind = 0;
        for (int k = 0; k < 3; k++) {
            v[k] = corner(random_in(n % 2 ? -4.0f : 1.01f, 12.0f));
            behind += v[k].pos[2] + v[k].pos[3] < 0.0f;
        }
        const int count = near_cut(v, out);
        expect(count == (behind == 3 ? 0 : behind == 1 ? 6 : 3), "the corners a cut leaves");
        cut += behind == 1 || behind == 2;
        for (int k = 0; k < count; k++) {
            expect(out[k].pos[3] > 0.99f && out[k].pos[2] + out[k].pos[3] >= 0.0f, "a corner behind the near plane");
            /* it is a point of the triangle: its colour and coordinates go with its place (solved in x, y, w) */
            double m[3][3], s[3] = {0};
            for (int c = 0; c < 3; c++) m[0][c] = v[c].pos[0], m[1][c] = v[c].pos[1], m[2][c] = v[c].pos[3];
#define DET(a, b, c) (a[0] * (b[1] * c[2] - b[2] * c[1]) - a[1] * (b[0] * c[2] - b[2] * c[0]) + a[2] * (b[0] * c[1] - b[1] * c[0]))
            const double det = DET(m[0], m[1], m[2]), at[3] = {out[k].pos[0], out[k].pos[1], out[k].pos[3]};
            if (fabs(det) < 1.0) continue;
            for (int c = 0; c < 3; c++) {
                double r[3][3];
                for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r[i][j] = j == c ? at[i] : m[i][j];
                s[c] = DET(r[0], r[1], r[2]) / det;
            }
            for (int i = 0; i < 4; i++) expect(fabs(s[0] * v[0].col[i] + s[1] * v[1].col[i] + s[2] * v[2].col[i] - out[k].col[i]) < 1e-3, "a cut corner's colour");
            for (int i = 0; i < 2; i++) expect(fabs(s[0] * v[0].uv[i] + s[1] * v[1].uv[i] + s[2] * v[2].uv[i] - out[k].uv[i]) < 4e-3, "a cut corner's coordinates");
        }
        for (int t = 0; t < count; t += 3) {
            GxmImVertex shown[3];
            for (int k = 0; k < 3; k++) shown[k] = out[t + k], gxm_gouraud_project(&shown[k]);
            const float bend = gxm_gouraud_bend(&out[t], &out[t + 1], &out[t + 2]);
            double most = 0.0;
            for (int k = 0; k < 40; k++) {
                const double x = random_in(-1, 1), y = random_in(-1, 1);
                double gs[4], gsUv[2], own[4], ownUv[2];
                if (!gs_shows(out + t, x, y, gs, gsUv) || !projected_shows(shown, x, y, own, ownUv)) continue;
                for (int i = 0; i < 4; i++) expect(fabs(gs[i] - own[i]) * 255.0 < 0.5, "a pixel's colour");
                for (int i = 0; i < 2; i++) expect(fabs(gsUv[i] - ownUv[i]) < 5e-3, "a pixel's texture coordinates");
                compared++;
            }
            /* the bend, walked along the sides: the point a share z of the way in space is z * w1 / (...) of it on the screen */
            for (int k = 0; k < 3; k++)
                for (int z = 1; z < 64; z++) {
                    const GxmImVertex *a = &out[t + k], *b = &out[t + (k + 1) % 3];
                    const double in = z / 64.0, on = in * b->pos[3] / (a->pos[3] + in * (b->pos[3] - a->pos[3]));
                    for (int i = 0; i < 4; i++) most = fmax(most, 255.0 * fabs(on - in) * fabs(a->col[i] - b->col[i]));
                }
            expect(bend > most - 0.01 && bend < most * 1.02 + 0.1, "the bend of a triangle");
        }
    }
    assert(compared > 5000 && cut > 1000);
}

static void rays(void)
{
    int compared = 0;
    for (int n = 0; n < 3000; n++) {
        /* a parallelogram with a plain colour at t = 0 and another at t = 1, its triangles as recorded and its shape cut from it */
        const int rising = n % 2;
        GxmImVertex q[4];
        q[0] = corner(random_in(2, 10)), q[1] = corner(random_in(2, 10)), q[2] = corner(random_in(2, 10));
        for (int i = 0; i < 4; i++) q[3].pos[i] = q[1].pos[i] + q[2].pos[i] - q[0].pos[i], q[1].col[i] = q[0].col[i], q[3].col[i] = q[2].col[i];
        q[0].uv[0] = q[2].uv[0] = q[0].uv[1] = q[1].uv[1] = 0.0f, q[1].uv[0] = q[3].uv[0] = q[2].uv[1] = q[3].uv[1] = 1.0f;
        if (q[3].pos[3] < 1.5f) continue;
        const float w[4] = {q[0].pos[3], q[1].pos[3], q[2].pos[3], q[3].pos[3]};
        const GxmImVertex half[2][3] = {{q[0], q[rising ? 3 : 1], q[rising ? 1 : 2]}, {q[3], q[rising ? 0 : 1], q[2]}};
        const float at[3][2] = {{random_in(0, 1), random_in(0, 1)}, {random_in(0, 1), random_in(0, 1)}, {random_in(0, 1), random_in(0, 1)}};
        float piece[GXM_GOURAUD_RAY_CORNERS][2];
        const int count = gxm_gouraud_ray_cut(at[0], at[1], at[2], rising, piece);
        double whole = fabs((at[1][0] - at[0][0]) * (at[2][1] - at[0][1]) - (at[2][0] - at[0][0]) * (at[1][1] - at[0][1])), sum = 0.0;
        for (int t = 0; t < count; t += 3) {
            GxmImVertex shown[3];
            sum += fabs((piece[t + 1][0] - piece[t][0]) * (piece[t + 2][1] - piece[t][1]) - (piece[t + 2][0] - piece[t][0]) * (piece[t + 1][1] - piece[t][1]));
            for (int k = 0; k < 3; k++) {
                const float *p = piece[t + k], far = gxm_gouraud_ray_far(w, rising, p[0], p[1]);
                shown[k] = q[0];
                for (int i = 0; i < 4; i++) {
                    shown[k].pos[i] = q[0].pos[i] + p[0] * (q[1].pos[i] - q[0].pos[i]) + p[1] * (q[2].pos[i] - q[0].pos[i]);
                    shown[k].col[i] = q[0].col[i] + far * (q[2].col[i] - q[0].col[i]);
                }
                shown[k].uv[0] = p[0], shown[k].uv[1] = p[1];
                gxm_gouraud_project(&shown[k]);
            }
            for (int k = 0; k < 400; k++) {
                const double x = random_in(-1, 1), y = random_in(-1, 1);
                double gs[4], gsUv[2], own[4], ownUv[2];
                if (!projected_shows(shown, x, y, own, ownUv) || (!gs_shows(half[0], x, y, gs, gsUv) && !gs_shows(half[1], x, y, gs, gsUv))) continue;
                for (int i = 0; i < 4; i++) expect(fabs(gs[i] - own[i]) * 255.0 < 1.0, "a ray's colour");
                compared++;
            }
        }
        expect(fabs(whole - sum) < 1e-4, "the area of a cut ray");
    }
    assert(compared > 3000);
}

/* A split triangle in the SGX's perspective is the GS's within the levels a mesh may part by, each pixel in one piece; and the colour times w over
 * w beside it (gxm_gouraud_share_w, kProjectedSource) is the GS's itself. */
static void splits(void)
{
    static GxmImVertex out[GXM_GOURAUD_SPLIT_CORNERS];
    int split = 0, refused = 0, compared = 0;
    for (int n = 0; n < 4000; n++) {
        GxmImVertex v[3];
        const float deep = n % 4 ? 5.0f : 40.0f;
        for (int k = 0; k < 3; k++) v[k] = corner(random_in(1.01f, deep));
        uint32_t count = 0;
        const uint32_t room = n % 7 == 0 ? 12u : GXM_GOURAUD_SPLIT_CORNERS;
        const int fits = gxm_gouraud_split(&v[0], &v[1], &v[2], GXM_GOURAUD_SPLIT_DEPTH, out, &count, room);
        expect(count <= room && count % 3 == 0, "the room of a split");
        GxmImVertex shared[3] = {v[0], v[1], v[2]};
        gxm_gouraud_share_w(shared, 3);
        for (int k = 0; k < 3; k++) expect(shared[k].pos[3] > 0.0f && shared[k].pos[3] <= 1.00001f && shared[k].fog == 1.0f, "a depth's share");
        for (int k = 0; k < 60; k++) {
            const double x = random_in(-1, 1), y = random_in(-1, 1);
            double gs[4], gsUv[2], own[4], ownUv[2], p[3][2], share[3];
            if (!gs_shows(v, x, y, gs, gsUv)) continue;
            for (int c = 0; c < 3; c++) for (int i = 0; i < 2; i++) p[c][i] = shared[c].pos[i] / shared[c].pos[3];
            if (shares(p, x, y, share)) {
                double q = 0, times = 0, depth = 0;
                for (int c = 0; c < 3; c++) q += share[c] / shared[c].pos[3];
                for (int c = 0; c < 3; c++) times += share[c] / shared[c].pos[3] / q * shared[c].pos[3] * shared[c].col[0], depth += share[c] / q;
                expect(fabs(times / depth - gs[0]) * 255.0 < 0.5, "a colour over its depth");
            }
            if (!fits) continue;
            int in = 0;
            for (uint32_t t = 0; t < count; t += 3) {
                for (int c = 0; c < 3; c++) for (int i = 0; i < 2; i++) p[c][i] = out[t + (uint32_t)c].pos[i] / out[t + (uint32_t)c].pos[3];
                const double area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
                if (fabs(area) < 2e-3) { in = -1; break; } /* shares gives up on slivers */
                if (!shares(p, x, y, share)) continue;
                in++;
                double q = 0;
                for (int c = 0; c < 3; c++) q += share[c] / out[t + (uint32_t)c].pos[3];
                for (int i = 0; i < 4; i++) {
                    own[i] = 0;
                    for (int c = 0; c < 3; c++) own[i] += share[c] / out[t + (uint32_t)c].pos[3] / q * out[t + (uint32_t)c].col[i];
                    expect(fabs(own[i] - gs[i]) * 255.0 < 2.0 * GXM_GOURAUD_BEND_MOST, "a split pixel's colour");
                }
                for (int i = 0; i < 2; i++) {
                    ownUv[i] = 0;
                    for (int c = 0; c < 3; c++) ownUv[i] += share[c] / out[t + (uint32_t)c].pos[3] / q * out[t + (uint32_t)c].uv[i];
                    expect(fabs(ownUv[i] - gsUv[i]) < 5e-3, "a split pixel's texture coordinates");
                }
            }
            if (in >= 0) expect(in == 1, "a pixel in one piece"), compared++;
        }
        split += fits && count > 3, refused += !fits;
        /* a side splits at one point from both its triangles */
        const GxmImVertex one = gxm_gouraud_middle(&v[0], &v[1]), other = gxm_gouraud_middle(&v[1], &v[0]);
        expect(memcmp(&one, &other, sizeof one) == 0, "a shared side's point");
    }
    assert(split > 500 && refused > 100 && compared > 1000);
}

/* gxm_gouraud_may_bend says no only of meshes no triangle of which parts by too much, as drawn, and of most of those. */
static void may_bend(void)
{
    int bends = 0, ruledOut = 0, asked = 0, byOwn = 0;
    for (int n = 0; n < 60000; n++) {
        const float depth[4] = {random_in(-1, 1), random_in(-1, 1), random_in(-1, 1), random_in(0, 12)}, front[4] = {random_in(-1, 1), random_in(-1, 1), random_in(-1, 1), random_in(1, 14)}, scale = random_in(0.2f, 1);
        const float factor[4] = {scale, scale * 0.5f, scale, scale * 0.2f};
        const int spread = 1 + (int)random_in(0, 255), triangles = 1 + (int)random_in(0, 3);
        const float size = random_in(0.1f, 6);
        float positions[8][3];
        uint8_t prelit[8][4];
        GxmImVertex v[8];
        uint16_t index[9];
        for (int k = 0; k < 8; k++) {
            for (int i = 0; i < 3; i++) positions[k][i] = random_in(-size, size);
            for (int i = 0; i < 4; i++) prelit[k][i] = i == n % 4 ? (uint8_t)random_in(0, (float)spread) : 90;
            v[k] = corner(depth[0] * positions[k][0] + depth[1] * positions[k][1] + depth[2] * positions[k][2] + depth[3]);
            v[k].pos[2] = front[0] * positions[k][0] + front[1] * positions[k][1] + front[2] * positions[k][2] + front[3] - v[k].pos[3];
            for (int i = 0; i < 4; i++) v[k].col[i] = factor[i] * (float)prelit[k][i] / 255.0f;
        }
        for (int k = 0; k < triangles * 3; k++) index[k] = (uint16_t)random_in(0, 7.99f);
        float bend = 0.0f;
        for (int t = 0; t < triangles; t++) {
            GxmImVertex out[6];
            const int count = near_cut((const GxmImVertex[3]){v[index[t * 3]], v[index[t * 3 + 1]], v[index[t * 3 + 2]]}, out);
            for (int k = 0; k < count; k += 3) bend = gxm_maxf(bend, gxm_gouraud_bend(&out[k], &out[k + 1], &out[k + 2]));
        }
        uint8_t spans[4];
        gxm_bucket_colours(index, (uint32_t)triangles, 0, 7, prelit[0], spans);
        float range = 0.0f;
        GxmGouraudReach reach;
        for (int i = 0; i < 4; i++) reach.scale[i] = factor[i], reach.step[i] = 0.0f, range = gxm_maxf(range, factor[i] * (float)spans[i] / 255.0f);
        const int own = gxm_gouraud_may_bend(index, (uint32_t)triangles, positions[0], depth, front, range, prelit[0], &reach);
        const int without = gxm_gouraud_may_bend(index, (uint32_t)triangles, positions[0], depth, front, range, NULL, &reach);
        expect(bend <= GXM_GOURAUD_BEND_MOST || (own && without), "a mesh that bends ruled out");
        expect(without || !own, "a triangle's own colours rule out less than the mesh's");
        byOwn += without && !own;
        float nearest = INFINITY;
        for (int k = 0; k < triangles * 3; k++) nearest = gxm_minf(nearest, v[index[k]].pos[3]);
        bends += bend > GXM_GOURAUD_BEND_MOST;
        asked += bend <= GXM_GOURAUD_BEND_MOST && nearest > 0.0f;
        ruledOut += bend <= GXM_GOURAUD_BEND_MOST && nearest > 0.0f && !own;
    }
    expect(bends > 2000 && byOwn > 500 && ruledOut > asked * 9 / 10, "meshes that cannot bend are asked again");
}

/* gxm_gouraud_corners against the mesh program's arithmetic, a value at a time. */
static void corners(void)
{
#ifdef __ARM_NEON
    for (int n = 0; n < 20000; n++) {
        float at[4] = {0}, normal[4] = {0}, uv[2], bones[12], u[60];
        uint8_t prelit[4];
        GxmGouraudMesh m = {at, normal, uv, prelit, bones, u, {{0}}, {0.0f, 0.0f, 0.0f, 1.0f}};
        for (int i = 0; i < 3; i++) at[i] = random_in(-9, 9), normal[i] = random_in(-1, 1);
        for (int i = 0; i < 4; i++) prelit[i] = (uint8_t)random_in(0, 255.9f);
        for (int i = 0; i < 2; i++) uv[i] = random_in(-2, 2);
        for (int i = 0; i < 12; i++) bones[i] = random_in(-1, 1);
        for (int i = 0; i < 60; i++) u[i] = random_in(-1, 1);
        for (int i = 0; i < 16; i++) m.clip[i / 4][i % 4] = random_in(-2, 2);
        u[19] = n & 1 ? 1.0f : 0.0f;
        if (n & 4) m.prelit = NULL;
        if (n & 8) memset(u + 24, 0, 3 * sizeof *u), memset(u + 32, 0, 3 * sizeof *u);
        GxmImVertex got;
        const uint16_t which = 0;
        const int front = gxm_gouraud_corners(&m, &which, 1, &got);
        float turned[3], facing[2];
        for (int i = 0; i < 3; i++) turned[i] = bones[i * 4] * normal[0] + bones[i * 4 + 1] * normal[1] + bones[i * 4 + 2] * normal[2];
        const float unit = 1.0f / sqrtf(gxm_maxf(turned[0] * turned[0] + turned[1] * turned[1] + turned[2] * turned[2], 1e-12f));
        for (int l = 0; l < 2; l++) facing[l] = gxm_maxf(-(turned[0] * u[20 + l * 8] + turned[1] * u[21 + l * 8] + turned[2] * u[22 + l * 8]) * unit, 0.0f);
        int same = 1;
        for (int c = 0; c < 4; c++) {
            float colour = m.prelit == NULL ? m.plain[c] : (float)prelit[c] / 255.0f;
            if (c < 3 && (n & 1)) colour = gxm_minf(colour + u[16 + c] + u[24 + c] * facing[0] + u[32 + c] * facing[1], 1.0f);
            same &= got.col[c] == colour * u[36 + c] && got.pos[c] == m.clip[c][0] * at[0] + m.clip[c][1] * at[1] + m.clip[c][2] * at[2] + m.clip[c][3];
        }
        for (int i = 0; i < 2; i++) same &= got.uv[i] == u[52 + i] * uv[0] + u[54 + i] * uv[1] + u[56 + i];
        expect(same && front == (got.pos[2] + got.pos[3] >= 0.0f), "a corner other than the mesh program's");
    }
#endif
}

/* A camera at the origin looking along z, y down, its picture's edge at |x| = |y| = z. */
static void view(float rows[16], float near, float far)
{
    const float r[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, (far + near) / (far - near), -2.0f * far * near / (far - near), 0, 0, 1, 0};
    memcpy(rows, r, sizeof r);
}

/* A triangle of the street lamp's sun beam as the original has it, and the corners it hands the GS, in pixels of 640x448 (x, y, rgb, a). */
static void beam(void)
{
    static const float corner[3][5] = {{-396.8278f, 3519.2062f, 4179.0136f, 40.188f, 0.0f}, {-513.0124f, 4269.3035f, 4079.9489f, 40.188f, 0.0f},
                                       {-1594.4203f, -123.4556f, 204.8262f, 125.588f, 47.871f}};
    static const float shown[5][4] = {{289.61f, 412.63f, 40.2f, 0.0f}, {280.92f, 453.0f, 40.2f, 0.0f}, {243.96f, 453.0f, 59.7f, 10.9f},
                                      {-5.0f, 415.47f, 102.0f, 34.6f}, {-5.0f, 373.88f, 103.0f, 35.2f}};
    static const float wide[4] = {0, 0, 3000, 2.5e10f}, small[4] = {0, 0, 3000, 100};
    float rows[16];
    view(rows, 150.0f, 6000.0f);
    GxmImVertex v[3];
    for (int k = 0; k < 3; k++) {
        const float *c = corner[k];
        v[k] = (GxmImVertex){.pos = {c[0], c[1], rows[10] * c[2] + rows[11], c[2]}, .col = {c[3] / 255.0f, c[3] / 255.0f, c[3] / 255.0f, c[4] / 255.0f}, .fog = 1.0f};
    }
    for (int whole = 0; whole < 2; whole++) {
        const unsigned planes = p4_view_cut(whole ? small : wide, rows);
        GxmImVertex out[GXM_GOURAUD_CORNERS];
        unsigned crossed = 0;
        for (int k = 0; k < 3; k++) crossed |= gxm_gouraud_outside(&v[k], planes);
        const int count = gxm_gouraud_cut(&v[0], &v[1], &v[2], crossed, out);
        if (whole) {
            expect(crossed == 0 && count == 3 && memcmp(out, v, sizeof v) == 0, "a triangle cut in a mesh the original draws whole");
            continue;
        }
        expect(count == 5, "the corners of the beam");
        for (int n = 0; n < 5; n++) {
            int found = 0;
            for (int k = 0; k < count; k++) {
                const float x = 320.0f + 320.0f * out[k].pos[0] / out[k].pos[3], y = 224.0f + 224.0f * out[k].pos[1] / out[k].pos[3];
                found |= fabsf(x - shown[n][0]) < 0.02f && fabsf(y - shown[n][1]) < 0.02f && fabsf(out[k].col[0] * 255.0f - shown[n][2]) < 0.06f &&
                         fabsf(out[k].col[3] * 255.0f - shown[n][3]) < 0.06f;
            }
            expect(found, "a corner of the beam");
        }
    }
}

/* The sphere's test, plane by plane: a sphere that touches a plane from within is whole, and one a little past it is not. */
static void spheres(void)
{
    static const float reach[2] = {1727.94f / 320.0f, 1823.94f / 224.0f};
    float rows[16];
    view(rows, 150.0f, 6000.0f);
    expect(p4_view_cut((const float[4]){0, 0, 3000, 0}, rows) == P4_VIEW_NEAR_BIT, "no sphere");
    for (int n = 0; n < 6; n++)
        for (int past = 0; past < 2; past++) {
            const float r = 40.0f, off = past ? 1.0f : -1.0f, side = n & 1 ? -1.0f : 1.0f;
            float sphere[4] = {0, 0, 3000, r};
            if (n < 2) sphere[2] = n == 0 ? 150.0f + r - off : 6000.0f - r + off;
            else sphere[n / 2 - 1] = side * (reach[n / 2 - 1] * 3000.0f - r * sqrtf(1.0f + reach[n / 2 - 1] * reach[n / 2 - 1]) + off * 5.0f);
            expect(p4_view_cut(sphere, rows) == (past ? P4_VIEW_ALL_BITS : P4_VIEW_NEAR_BIT), "a sphere at a plane");
        }
}

/* Any triangle cut at the six planes: no corner past one, and every point of it that is within them all still in the polygon (but for slivers, which
 * shares gives up on). */
static void view_cuts(void)
{
    float rows[16];
    int most = 0, inView = 0;
    view(rows, 1.0f, 20.0f);
    for (int n = 0; n < 20000; n++) {
        GxmImVertex v[3], out[GXM_GOURAUD_CORNERS];
        unsigned crossed = 0;
        for (int k = 0; k < 3; k++) {
            v[k] = corner(random_in(-4, 24));
            const float spread = random_in(5, 40);
            v[k].pos[0] = random_in(-1, 1) * spread, v[k].pos[1] = random_in(-1, 1) * spread, v[k].pos[2] = rows[10] * v[k].pos[3] + rows[11];
            crossed |= gxm_gouraud_outside(&v[k], P4_VIEW_ALL_BITS);
        }
        const int count = gxm_gouraud_cut(&v[0], &v[1], &v[2], crossed, out);
        expect(count == 0 || (count >= 3 && count <= gxm_gouraud_most(crossed)), "the corners the view leaves");
        most = count > most ? count : most;
        for (int k = 0; k < count; k++)
            for (int p = 0; p < P4_VIEW_PLANES; p++) expect(gxm_gouraud_within(&out[k], p) > -1e-3f, "a corner past a plane");
        for (int s = 0; s < 8; s++) {
            const float i = random_in(0, 1), j = random_in(0, 1) * (1.0f - i), share[3] = {1.0f - i - j, i, j};
            GxmImVertex at = {.fog = 1.0f};
            float edge = INFINITY;
            for (int k = 0; k < 3; k++) for (int c = 0; c < 4; c++) at.pos[c] += share[k] * v[k].pos[c], at.col[c] += share[k] * v[k].col[c];
            for (int p = 0; p < P4_VIEW_PLANES; p++) edge = gxm_minf(edge, gxm_gouraud_within(&at, p));
            if (edge < 0.05f) continue;
            int in = 0;
            for (int k = 2; k < count; k++) {
                double p[3][2], in3[3];
                const GxmImVertex *t[3] = {&out[0], &out[k - 1], &out[k]};
                for (int c = 0; c < 3; c++) for (int a = 0; a < 2; a++) p[c][a] = t[c]->pos[a] / t[c]->pos[3];
                in |= shares(p, at.pos[0] / at.pos[3], at.pos[1] / at.pos[3], in3);
            }
            double whole[3][2], unused[3];
            for (int c = 0; c < 3; c++) for (int a = 0; a < 2; a++) whole[c][a] = v[c].pos[a] / v[c].pos[3];
            if (v[0].pos[3] > 1.0f && v[1].pos[3] > 1.0f && v[2].pos[3] > 1.0f && !shares(whole, at.pos[0] / at.pos[3], at.pos[1] / at.pos[3], unused)) continue;
            inView++;
            if (!in) sLost++;
        }
    }
    expect(most >= 7, "no triangle many planes cut");
    expect(inView > 5000 && sLost * 200 < inView, "a piece in view lost");
}

int main(void)
{
    corners();
    beam();
    spheres();
    view_cuts();
    triangles();
    may_bend();
    rays();
    splits();
    puts("gxm_gouraud_test: ok");
    return 0;
}
