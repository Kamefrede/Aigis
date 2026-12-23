/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_cover_test.c -lm -o gxm_cover_test && ./gxm_cover_test */
#include <assert.h>
#include <stdio.h>
#include "../../../src/render/gxm/cover.h"

static int corner(float x0, float y0, float x1, float y1, float x2, float y2, GxmCornerTriangle *out)
{
    const float a[4] = {x0, y0, 0.0f, 1.0f}, b[4] = {x1, y1, 0.0f, 1.0f}, c[4] = {x2, y2, 0.0f, 1.0f};
    const float *const p[3] = {a, b, c};
    return gxm_corner_triangle(p, out);
}

/* A sprite quad as two triangles sharing the diagonal 1-3, clip x and y of its corners (counter-clockwise from the lower left), at z and w 1. */
static int sprite(float x0, float y0, float x1, float y1, float z, int depthTest, GxmRunCover *out)
{
    static float v[4][4];
    const float at[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    for (int k = 0; k < 4; k++) v[k][0] = at[k][0], v[k][1] = at[k][1], v[k][2] = z, v[k][3] = 1.0f;
    const float *const p[6] = {v[0], v[1], v[3], v[1], v[2], v[3]};
    return gxm_run_cover(p, 2, 960.0f, 544.0f, depthTest, 0, out);
}

/* cover.h's gxm_boxes_cover before gxm_boxes_add, the reference gxm_boxes_add must match: 1 when every pixel of box `of` lies in one of the count boxes (pixel boxes as gxm_rect_pixels makes them, count at most 64). It splits
 * `of` at every box edge inside it and asks each cell for a box holding it; first, the boxes' areas inside `of` must add up to its own. */
static int reference_cover(const uint16_t (*box)[4], unsigned count, const uint16_t of[4])
{
    if (of[2] <= of[0] || of[3] <= of[1] || count > 64u) return 0;
    uint32_t inside = 0;
    for (unsigned i = 0; i < count; i++) {
        const int w = (box[i][2] < of[2] ? box[i][2] : of[2]) - (box[i][0] > of[0] ? box[i][0] : of[0]);
        const int h = (box[i][3] < of[3] ? box[i][3] : of[3]) - (box[i][1] > of[1] ? box[i][1] : of[1]);
        if (w > 0 && h > 0) inside += (uint32_t)w * (uint32_t)h;
    }
    if (inside < (uint32_t)(of[2] - of[0]) * (uint32_t)(of[3] - of[1])) return 0;
    uint16_t edge[2][130];
    unsigned edges[2] = {0, 0};
    for (int axis = 0; axis < 2; axis++) {
        uint16_t *e = edge[axis];
        e[edges[axis]++] = of[axis];
        e[edges[axis]++] = of[axis + 2];
        for (unsigned i = 0; i < count; i++)
            for (int side = 0; side < 4; side += 2)
                if (box[i][axis + side] > of[axis] && box[i][axis + side] < of[axis + 2]) e[edges[axis]++] = box[i][axis + side];
        unsigned kept = 0;
        for (unsigned i = 0; i < edges[axis]; i++) {
            unsigned at = kept;
            while (at > 0 && e[at - 1] > e[i]) at--;
            if (at > 0 && e[at - 1] == e[i]) continue;
            const uint16_t value = e[i];
            memmove(e + at + 1, e + at, (kept - at) * sizeof *e);
            e[at] = value;
            kept++;
        }
        edges[axis] = kept;
    }
    if ((edges[0] - 1u) * (edges[1] - 1u) > GXM_BOXES_CELLS) return 0;
    for (unsigned i = 0; i + 1 < edges[0]; i++)
        for (unsigned j = 0; j + 1 < edges[1]; j++) {
            unsigned k = 0;
            while (k < count && !(box[k][0] <= edge[0][i] && edge[0][i + 1] <= box[k][2] && box[k][1] <= edge[1][j] && edge[1][j + 1] <= box[k][3])) k++;
            if (k == count) return 0;
        }
    return 1;
}

/* gxm_boxes_add over count boxes in order, from an empty set, as alpha_ahead adds them: after each, its answer must be the reference's
 * over the boxes so far. Returns the last answer, or the first 1 (the set then holds the box and alpha_ahead starts again). */
static int add_all(const uint16_t (*box)[4], unsigned count, const uint16_t of[4])
{
    GxmBoxes set = {.count = 0};
    for (unsigned n = 1; n <= count; n++) {
        const int covers = gxm_boxes_add(&set, box[n - 1], of);
        assert(covers == reference_cover(box, n, of));
        if (covers) return 1;
    }
    return 0;
}

static uint32_t sRandom = 12345u;
static unsigned random_below(unsigned n)
{
    sRandom = sRandom * 1664525u + 1013904223u;
    return (sRandom >> 8) % n;
}

/* Random sets of up to GXM_BOXES boxes against random boxes `of`, each set's boxes added one at a time as alpha_ahead does: on a coarse
 * grid of edges (so sets often cover), a fine one (past GXM_BOXES_CELLS), a corner of 12 x 12 pixels or grid steps, and boss-1000's shape,
 * many boxes over the whole target. */
static void random_sets(void)
{
    unsigned covered = 0, total = 0;
    for (int round = 0; round < 6000; round++) {
        const unsigned step = (const unsigned[]){120, 40, 8, 1, 1}[random_below(5)];
        const int corner = random_below(5) == 0;
        const unsigned cols = corner ? 12 : 960 / step, rows = corner ? 12 : 544 / step;
        uint16_t of[4];
        if (!corner && random_below(3) == 0) {
            of[0] = 0, of[1] = 0, of[2] = 960, of[3] = 544;
        } else {
            for (int k = 0; k < 2; k++) {
                const unsigned cells = k == 0 ? cols : rows, a = random_below(cells + 1), b = random_below(cells + 1);
                of[k] = (uint16_t)((a < b ? a : b) * step);
                of[k + 2] = (uint16_t)((a < b ? b : a) * step);
            }
        }
        uint16_t box[GXM_BOXES][4];
        const unsigned count = 1 + random_below(GXM_BOXES);
        for (unsigned i = 0; i < count; i++) {
            const unsigned big = random_below(2);
            for (int k = 0; k < 2; k++) {
                const unsigned cells = k == 0 ? cols : rows;
                const unsigned a = random_below(cells), size = 1 + random_below(big ? cells : 1 + cells / 4);
                box[i][k] = (uint16_t)(a * step);
                box[i][k + 2] = (uint16_t)((a + size > cells ? cells : a + size) * step);
            }
        }
        covered += (unsigned)add_all((const uint16_t (*)[4])box, count, of);
        total++;
    }
    printf("gxm_cover_test: %u of %u random sets cover\n", covered, total);
    assert(covered > total / 20 && covered < total - total / 20);
}

static float random_in(float lo, float hi) { return lo + (hi - lo) * (float)random_below(1u << 20) / (float)(1u << 20); }

/* A bone's rows: a turn, scale or shear of random terms and a place up to `reach` away. */
static void random_rows(float rows[12], float reach)
{
    const float scale = random_in(0.01f, 3.0f);
    for (int k = 0; k < 12; k++) rows[k] = k % 4 == 3 ? random_in(-reach, reach) : random_in(-scale, scale);
}

/* The clip w the vertex programs give a vertex (gxm.c mesh_program_source): four weight slots over the palette, then the w row. */
static float vertex_w(const float at[3], const uint8_t bone[4], const float weight[4], const float *palette, const float clip[16])
{
    float world[3] = {0.0f, 0.0f, 0.0f};
    for (int k = 0; k < 4; k++)
        for (int r = 0; r < 3; r++) {
            const float *m = palette + bone[k] * 12u + r * 4;
            world[r] += weight[k] * (m[0] * at[0] + m[1] * at[1] + m[2] * at[2] + m[3]);
        }
    return clip[12] * world[0] + clip[13] * world[1] + clip[14] * world[2] + clip[15];
}

/* The vertex programs' fog factor. */
static float fog_factor(float w, float start, float end) { return gxm_minf(gxm_maxf((end - w) / gxm_maxf(end - start, 1e-3f), 0.0f), 1.0f); }

/* Random buckets and matrices, the fog's start near the farthest vertex: every vertex of a mesh called fogless has a fog factor of exactly 1,
 * and a mesh well short of the start is called so. */
static void random_fog(void)
{
    enum { VERTICES = 24, BONES = 4, ROUNDS = 200000 };
    unsigned fogless[2] = {0, 0};
    for (unsigned round = 0; round < ROUNDS; round++) {
        const int skinned = round & 1u;
        float clip[16], palette[BONES * 12], at[VERTICES * 3], weight[VERTICES * 4] = {0}, lo[3], hi[3];
        uint8_t bone[VERTICES * 4] = {0};
        const float reach = random_below(2) ? 100.0f : 10000.0f, half = random_in(0.0f, 200.0f);
        for (int k = 0; k < 16; k++) clip[k] = k % 4 == 3 ? random_in(-reach, reach) : random_in(-1.0f, 1.0f);
        for (int b = 0; b < BONES; b++) random_rows(palette + b * 12, reach);
        if (random_below(4) == 0) memset(palette + 12, 0, 12 * sizeof(float)); /* a bone the draw does not carry */
        for (int k = 0; k < 3; k++) {
            const float centre = random_in(-300.0f, 300.0f);
            lo[k] = INFINITY, hi[k] = -INFINITY;
            for (int v = 0; v < VERTICES; v++) {
                const float p = random_below(3) ? centre + random_in(-half, half) : centre + (random_below(2) ? half : -half);
                at[v * 3 + k] = p, lo[k] = gxm_minf(lo[k], p), hi[k] = gxm_maxf(hi[k], p);
            }
        }
        const int whole = random_below(2); /* a skin's weights need not sum to 1 */
        for (int v = 0; v < VERTICES; v++) {
            weight[v * 4] = 1.0f;
            if (!skinned) continue;
            const float sum = whole ? 1.0f : random_in(0.5f, 1.5f), first = random_in(0.0f, sum);
            weight[v * 4] = first, weight[v * 4 + 1] = sum - first;
            for (int k = 0; k < 2; k++) bone[v * 4 + k] = (uint8_t)random_below(BONES);
        }
        float farthest, most = -INFINITY;
        if (skinned) {
            GxmBucketBones b = gxm_bucket_bones(at, bone, weight, BONES, 0, VERTICES);
            farthest = gxm_spheres_farthest(&b, palette, clip);
            free(b.sphere);
        } else {
            farthest = gxm_box_farthest(lo, hi, palette, clip);
        }
        for (int v = 0; v < VERTICES; v++) most = gxm_maxf(most, vertex_w(at + v * 3, bone + v * 4, weight + v * 4, palette, clip));
        assert(farthest >= most);
        const float start = random_below(2) ? farthest : most + random_in(-1.0f, 1.0f) * (farthest - most), end = start + random_in(0.0f, 20000.0f);
        if (!gxm_before_fog(farthest, start, end)) continue;
        fogless[skinned]++;
        for (int v = 0; v < VERTICES; v++) assert(fog_factor(vertex_w(at + v * 3, bone + v * 4, weight + v * 4, palette, clip), start, end) == 1.0f);
    }
    printf("gxm_cover_test: %u rigid and %u skinned random meshes before the fog\n", fogless[0], fogless[1]);
    assert(fogless[0] > ROUNDS / 8 && fogless[1] > ROUNDS / 8);

    /* The bound is no looser than it must be: a box's is its farthest corner, one vertex's sphere the vertex. A fog with no depth is kept. */
    const float clip[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0}, ahead[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 10};
    const float lo[3] = {-1, -1, -1}, hi[3] = {1, 1, 1}, weight[4] = {1, 0, 0, 0};
    const uint8_t bone[4] = {0};
    assert(fabsf(gxm_box_farthest(lo, hi, ahead, clip) - 11.0f) < 1e-3f);
    GxmBucketBones one = gxm_bucket_bones(hi, bone, weight, 1, 0, 1);
    assert(fabsf(gxm_spheres_farthest(&one, ahead, clip) - 11.0f) < 1e-3f);
    one.weightMin = -1.0f;
    assert(gxm_spheres_farthest(&one, ahead, clip) == INFINITY);
    free(one.sphere);
    assert(gxm_before_fog(5.0f, 5.0f, 9.0f) && !gxm_before_fog(5.1f, 5.0f, 9.0f) && !gxm_before_fog(4.0f, 5.0f, 5.0f));
}

/* Random draws over an 8 x 8 target's alphas: a box said to hold alpha 1 does, at every pixel. Each draw is a full rectangle, or leaves
 * pixels of its rectangle out. */
static void random_full(void)
{
    enum { SIZE = 8, ROUNDS = 200000 };
    uint8_t one[SIZE][SIZE] = {{0}};
    uint16_t full[4] = {0, 0, 0, 0}, stain[4] = {0, 0, 0, 0};
    unsigned held = 0, bare = 0, split = 0;
    for (unsigned round = 0; round < ROUNDS; round++) {
        if (round % 16 == 0) { /* a new frame: once the box is the whole target it stays so */
            memset(one, 0, sizeof one);
            memset(full, 0, sizeof full);
            memset(stain, 0, sizeof stain);
        }
        uint16_t box[2][4];
        for (int b = 0; b < 2; b++)
            for (int k = 0; k < 2; k++) {
                box[b][k] = (uint16_t)(rand() % SIZE);
                box[b][k + 2] = (uint16_t)(box[b][k] + 1 + rand() % (SIZE - box[b][k]));
            }
        const int kind = rand() % 8, whole = kind != 1;
        if (kind == 2 && rand() % 4 == 0) memcpy(box[0], (const uint16_t[4]){0, 0, SIZE, SIZE}, sizeof box[0]); /* a frame's own: a full-screen alpha write */
        const float least = kind == 0 ? (rand() % 2 ? -1.0f : 254.0f / 255.0f) : 1.0f;
        for (int y = box[0][1]; y < box[0][3]; y++)
            for (int x = box[0][0]; x < box[0][2]; x++)
                if (whole || rand() % 2) one[y][x] = least >= 1.0f;
        gxm_full_after(full, stain, least, whole ? box[0] : NULL, box[0]);
        uint16_t part[4][4], rest[4];
        const uint32_t worth = (uint32_t)(rand() % 12), parts = gxm_full_parts(full, stain, box[1], worth, part, rest);
        if (parts == 0) {
            bare++;
            assert(memcmp(rest, box[1], sizeof rest) == 0 && "random_full");
            continue;
        }
        held++;
        split += rest[2] > rest[0];
        /* Each pixel of the box is in one part, where it holds alpha 1, or in the rest. */
        uint8_t in[SIZE][SIZE] = {{0}};
        uint32_t pixels = 0;
        for (uint32_t p = 0; p < parts; p++)
            for (int y = part[p][1]; y < part[p][3]; y++)
                for (int x = part[p][0]; x < part[p][2]; x++, pixels++) {
                    assert(one[y][x] && "random_full");
                    in[y][x]++;
                }
        assert((pixels >= worth || rest[2] <= rest[0]) && "random_full");
        for (int y = rest[1]; y < rest[3]; y++)
            for (int x = rest[0]; x < rest[2]; x++) in[y][x]++;
        for (int y = 0; y < SIZE; y++)
            for (int x = 0; x < SIZE; x++)
                assert(in[y][x] == (x >= box[1][0] && x < box[1][2] && y >= box[1][1] && y < box[1][3]) && "random_full");
    }
    assert(held > ROUNDS / 50 && bare > ROUNDS / 50 && split > ROUNDS / 200 && "random_full");
    /* A smaller rectangle does not take a larger one's place. */
    uint16_t kept[4] = {0, 0, 0, 0}, clean[4] = {0, 0, 0, 0}, part[4][4], rest[4];
    gxm_full_after(kept, clean, 1.0f, (const uint16_t[4]){0, 0, 8, 8}, NULL);
    gxm_full_after(kept, clean, 1.0f, (const uint16_t[4]){2, 2, 4, 4}, NULL);
    assert(gxm_full_parts(kept, clean, (const uint16_t[4]){0, 0, 8, 8}, 0, part, rest) == 1 && "random_full");
}

/* Random boxes and skins against the points they hold, placed one by one in double: nothing with a point inside a side of the view is outside it, what
 * lies clear of a side is, and the bounds on clip x, y and w hold every point, a box's no looser than its corners. */
static void bounds_hold(void)
{
    unsigned out[2] = {0, 0}, clear[2] = {0, 0}, ahead = 0;
    for (int round = 0; round < 60000; round++) {
        float clip[16], palette[3 * 12], box[6];
        for (int k = 0; k < 16; k++) clip[k] = random_in(-1.0f, 1.0f);
        clip[15] = random_in(-4.0f, 4.0f);
        for (int k = 0; k < 36; k++) palette[k] = k % 4 == 3 ? random_in(-6.0f, 6.0f) : random_in(-1.0f, 1.0f);
        for (int k = 0; k < 3; k++) box[k] = random_in(-3.0f, 3.0f), box[k + 3] = box[k] + random_in(0.0f, 2.0f);
        const int skinned = round & 1;
        GxmBoneSphere sphere[3];
        for (int b = 0; b < 3; b++) sphere[b] = (GxmBoneSphere){{random_in(-2.0f, 2.0f), random_in(-2.0f, 2.0f), random_in(-2.0f, 2.0f)}, random_in(0.0f, 1.0f), (uint32_t)b};
        float around[3][6]; /* a bone's box: what its sphere is around */
        for (int b = 0; b < 3; b++)
            for (int k = 0; k < 3; k++) around[b][k] = sphere[b].centre[k] - sphere[b].radius, around[b][k + 3] = sphere[b].centre[k] + sphere[b].radius;
        const GxmBucketBones skin = {sphere, around, 3, random_in(0.5f, 1.0f), random_in(1.0f, 1.5f), 3};
        float least[4], most[4];
        double low[3] = {INFINITY, INFINITY, INFINITY}, high[3] = {-INFINITY, -INFINITY, -INFINITY}, side[4] = {INFINITY, INFINITY, INFINITY, INFINITY};
        double ndc[4] = {INFINITY, INFINITY, -INFINITY, -INFINITY};
        for (int i = 0; i < (skinned ? 60 : 8); i++) {
            double world[3] = {0, 0, 0};
            const double sum = skinned ? (i & 1 ? skin.weightMin : skin.weightMax) : 1.0;
            double share[3] = {1, 0, 0};
            if (skinned) {
                const double a = random_in(0.0f, 1.0f), b = random_in(0.0f, 1.0f);
                if (i < 30) share[0] = i % 3 == 0, share[1] = i % 3 == 1, share[2] = i % 3 == 2;
                else share[0] = a, share[1] = (1 - a) * b, share[2] = (1 - a) * (1 - b);
            }
            for (int b = 0; b < (skinned ? 3 : 1); b++) {
                double g[3];
                if (skinned) {
                    double way[3] = {random_in(-1.0f, 1.0f), random_in(-1.0f, 1.0f), random_in(-1.0f, 1.0f)};
                    const double length = sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]) + 1e-9;
                    for (int k = 0; k < 3; k++) g[k] = sphere[b].centre[k] + way[k] / length * sphere[b].radius;
                } else {
                    for (int k = 0; k < 3; k++) g[k] = box[i >> k & 1 ? k + 3 : k];
                }
                const float *m = palette + b * 12;
                for (int r = 0; r < 3; r++) world[r] += sum * share[b] * (m[r * 4] * g[0] + m[r * 4 + 1] * g[1] + m[r * 4 + 2] * g[2] + m[r * 4 + 3]);
            }
            double at[3];
            for (int a = 0; a < 3; a++) {
                const float *row = clip + (a == 2 ? 12 : a * 4);
                at[a] = row[0] * world[0] + row[1] * world[1] + row[2] * world[2] + row[3];
                low[a] = fmin(low[a], at[a]), high[a] = fmax(high[a], at[a]);
            }
            for (int a = 0; a < 2; a++) ndc[a] = fmin(ndc[a], at[a] / at[2]), ndc[a + 2] = fmax(ndc[a + 2], at[a] / at[2]);
            side[0] = fmin(side[0], at[0] - at[2]), side[1] = fmin(side[1], -at[0] - at[2]);
            side[2] = fmin(side[2], at[1] - at[2]), side[3] = fmin(side[3], -at[1] - at[2]);
        }
        const double farthest = fmax(fmax(side[0], side[1]), fmax(side[2], side[3]));
        const int outside = skinned ? gxm_spheres_outside(&skin, palette, clip) : gxm_box_outside(box, box + 3, palette, clip);
        if (farthest <= 0.0) assert(!outside);
        if (!skinned && farthest > 0.01) assert(outside);
        out[skinned] += outside != 0, clear[skinned] += farthest > 0.0;
        if (skinned) {
            float view[4];
            if (!gxm_skin_seen(&skin, palette, clip, view)) continue;
            ahead++;
            assert(low[2] > 0.0 && "skin_seen");
            for (int a = 0; a < 2; a++) assert(view[a] <= ndc[a] + 1e-4 && view[a + 2] >= ndc[a + 2] - 1e-4 && "skin_seen");
            continue;
        }
        gxm_box_ends(box, box + 3, palette, clip, least, most);
        for (int a = 0; a < 3; a++) {
            const double loose = skinned ? 0.0 : 1e-4;
            assert(least[a] <= low[a] + loose && most[a] >= high[a] - loose);
            if (!skinned) assert(least[a] >= low[a] - loose && most[a] <= high[a] + loose);
        }
    }
    assert(ahead > 1000);
    assert(out[0] > 1000 && out[1] > 1000 && out[1] * 2 > clear[1]);
    const float one[16] = {1, 2, 3}, other[16] = {1, 2, 3, [15] = 1};
    assert(gxm_same_clip(one, one) && !gxm_same_clip(one, other));
}

/* gxm_same_words sees a bit changed in any of the words asked about, and none past them. */
static void same_words(void)
{
    uint32_t a[9], b[9];
    for (uint32_t k = 0; k < 9; k++) a[k] = b[k] = k * 0x01010101u;
    for (uint32_t bit = 0; bit < 9 * 32; bit++) {
        b[bit / 32] ^= 1u << bit % 32;
        assert(gxm_same_words(a, b, 8) == (bit / 32 == 8));
        b[bit / 32] ^= 1u << bit % 32;
    }
    assert(gxm_same_words(a, b, 9) && gxm_same_words(a, a + 1, 0));
}

/* Bones' bounds and weights over runs of vertices, against a vertex and a slot at a time. */
static void bone_runs(void)
{
    enum { COUNT = 60, BONE = 5 };
    for (int round = 0; round < 3000; round++) {
        float at[COUNT * 3 + 1], weight[COUNT * 4], box[BONE][6], least = INFINITY, most = -INFINITY;
        uint8_t bone[COUNT * 4];
        for (int b = 0; b < BONE; b++) for (int k = 0; k < 6; k++) box[b][k] = k < 3 ? INFINITY : -INFINITY;
        for (int v = 0; v < COUNT; v++) {
            const int single = rand() % 8 != 0, same = v > 0 && rand() % 4 != 0;
            float sum = 0.0f;
            for (int k = 0; k < 3; k++) at[v * 3 + k] = random_in(-9.0f, 9.0f);
            for (int k = 0; k < 4; k++) {
                bone[v * 4 + k] = same ? bone[v * 4 - 4 + k] : (uint8_t)(rand() % (BONE + 1));
                weight[v * 4 + k] = k == 0 || (!single && rand() % 2) ? random_in(0.1f, 1.0f) : 0.0f;
                const int b = bone[v * 4 + k];
                if (weight[v * 4 + k] == 0.0f || b == BONE) continue;
                sum += weight[v * 4 + k];
                for (int c = 0; c < 3; c++) box[b][c] = gxm_minf(box[b][c], at[v * 3 + c]), box[b][c + 3] = gxm_maxf(box[b][c + 3], at[v * 3 + c]);
            }
            least = gxm_minf(least, sum), most = gxm_maxf(most, sum);
        }
        at[COUNT * 3] = 0.0f;
        GxmBucketBones got = gxm_bucket_bones(at, bone, weight, BONE, 0, COUNT);
        assert(got.weightMin == least && got.weightMax == most);
        for (uint32_t i = 0; i < got.count; i++) assert(memcmp(got.box[i], box[got.sphere[i].bone], sizeof *box) == 0);
        uint32_t moving = 0;
        for (int b = 0; b < BONE; b++) moving += box[b][0] <= box[b][3];
        assert(got.count == moving);
        free(got.sphere);
    }
}

int main(void)
{
    bone_runs();
    bounds_hold();
    same_words();
    random_fog();
    random_full();

    /* Two halves of a full-target quad, in two draws: together they cover it, alone neither does. */
    GxmCornerTriangle upper, lower, other;
    assert(corner(-1, 1, 1, 1, 1, -1, &upper) && upper.missing == 0u);
    assert(corner(-1, 1, 1, -1, -1, -1, &lower) && lower.missing == 3u);
    assert(gxm_corner_triangles_cover(&upper, &lower) && gxm_corner_triangles_cover(&lower, &upper));
    assert(!gxm_corner_triangles_cover(&upper, &upper));

    /* Vertices past the corners still cover; a diagonal that is not shared vertex for vertex may leave a sliver. */
    assert(corner(-1.5f, 1.5f, 1.5f, 1.5f, 1.5f, -1.5f, &other) && other.missing == 0u);
    assert(!gxm_corner_triangles_cover(&other, &lower));
    assert(corner(-1.5f, 1.5f, 1.5f, -1.5f, -1.5f, -1.5f, &other) && gxm_corner_triangles_cover(&upper, &other) == 0);

    /* The other diagonal, and halves that miss neighbouring corners (they overlap and leave a corner bare). */
    GxmCornerTriangle a, b;
    assert(corner(-1, -1, 1, -1, 1, 1, &a) && a.missing == 2u);
    assert(corner(-1, -1, 1, 1, -1, 1, &b) && b.missing == 1u);
    assert(gxm_corner_triangles_cover(&a, &b));
    assert(!gxm_corner_triangles_cover(&a, &upper));

    /* Not corner triangles: a vertex inside the target on either axis, a w other than 1, two vertices at one corner. */
    assert(!corner(0.5f, 1, 1, 1, 1, -1, &other));
    assert(!corner(-1, 0.0f, 1, 1, 1, -1, &other));
    assert(!corner(1, 1, 1.5f, 1.5f, -1, -1, &other));
    const float w2[4] = {-2, 2, 0, 2}, b2[4] = {1, 1, 0, 1}, c2[4] = {1, -1, 0, 1};
    const float *const q[3] = {w2, b2, c2};
    assert(!gxm_corner_triangle(q, &other));

    /* A box placed by a world translation, seen through a plain clip matrix (x, y, z, w = z): beyond +x, beyond -y, and straddling. */
    const float clip[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0};
    const float lo[3] = {-1, -1, -1}, hi[3] = {1, 1, 1};
    const float right[12] = {1, 0, 0, 30, 0, 1, 0, 0, 0, 0, 1, 10};  /* x 29..31 at z 9..11: past w everywhere */
    const float below[12] = {1, 0, 0, 0, 0, 1, 0, -30, 0, 0, 1, 10};
    const float ahead[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 10};
    const float edge[12] = {1, 0, 0, 10, 0, 1, 0, 0, 0, 0, 1, 10};   /* x 9..11 at z 9..11: a corner at x = w */
    assert(gxm_box_outside(lo, hi, right, clip));
    assert(gxm_box_outside(lo, hi, below, clip));
    assert(!gxm_box_outside(lo, hi, ahead, clip));
    assert(!gxm_box_outside(lo, hi, edge, clip));
    /* Behind the camera (w < 0) with x > w at every corner: still beyond the x = w plane, as homogeneous clipping sees it. */
    const float behind[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -10};
    assert(gxm_box_outside(lo, hi, behind, clip));

    /* A skinned bucket: the cube's eight corners on bone 0 (weight 1), and a vertex on bone 1 that only the second bucket names. Bone 2
     * past the skin's two bones counts as weight 0. */
    const float corners[9 * 3] = {-1, -1, -1, 1, -1, -1, -1, 1, -1, 1, 1, -1, -1, -1, 1, 1, -1, 1, -1, 1, 1, 1, 1, 1, 0, 0, 0};
    uint8_t boneIndex[9 * 4] = {0};
    float boneWeight[9 * 4] = {0};
    for (int v = 0; v < 8; v++) boneWeight[v * 4] = 1.0f, boneIndex[v * 4 + 1] = 2, boneWeight[v * 4 + 1] = 5.0f;
    boneIndex[8 * 4] = 1, boneWeight[8 * 4] = 1.0f;
    GxmBucketBones bones = gxm_bucket_bones(corners, boneIndex, boneWeight, 2, 0, 8);
    assert(bones.count == 1 && bones.sphere[0].bone == 0 && bones.weightMin == 1.0f && bones.weightMax == 1.0f);
    assert(bones.sphere[0].radius >= sqrtf(3.0f));
    float palette[24] = {0};
    memcpy(palette, right, sizeof right);
    assert(gxm_spheres_outside(&bones, palette, clip));
    memcpy(palette, below, sizeof below);
    assert(gxm_spheres_outside(&bones, palette, clip));
    memcpy(palette, ahead, sizeof ahead);
    assert(!gxm_spheres_outside(&bones, palette, clip));
    memcpy(palette, edge, sizeof edge);
    assert(!gxm_spheres_outside(&bones, palette, clip));
    /* Bone 1 not carried (zero rows) puts its vertex at the world origin, w 0: on every side plane, so never past one. */
    GxmBucketBones both = gxm_bucket_bones(corners, boneIndex, boneWeight, 2, 0, 9);
    assert(both.count == 2);
    memcpy(palette, right, sizeof right);
    assert(!gxm_spheres_outside(&both, palette, clip));
    /* The weight slots a bucket uses: the highest slot of any vertex with a weight other than 0, at least 1. The cube's slot 1 names bone 2,
     * past the skin's bones, so weight 0; a weight in slot 2 makes 3 slots, and a carried bone of weight 0 in slot 3 adds none. */
    assert(bones.weights == 1 && both.weights == 1);
    boneWeight[8 * 4 + 2] = 0.25f, boneIndex[8 * 4 + 3] = 1;
    GxmBucketBones three = gxm_bucket_bones(corners, boneIndex, boneWeight, 2, 0, 9);
    assert(three.weights == 3);
    /* Buckets' bounds together are the bounds over all their vertices, whatever bucket holds a bone; an empty bucket adds nothing. */
    const GxmBucketBones parts[4] = {gxm_bucket_bones(corners, boneIndex, boneWeight, 2, 0, 3), gxm_bucket_bones(corners, boneIndex, boneWeight, 2, 3, 0),
                                     gxm_bucket_bones(corners, boneIndex, boneWeight, 2, 3, 4), gxm_bucket_bones(corners, boneIndex, boneWeight, 2, 7, 2)};
    GxmBucketBones together = gxm_bones_union(parts, 4, 2);
    assert(together.count == three.count && together.weights == three.weights);
    assert(together.weightMin == three.weightMin && together.weightMax == three.weightMax);
    assert(memcmp(together.sphere, three.sphere, three.count * sizeof *three.sphere) == 0);
    free(together.sphere);
    for (int i = 0; i < 4; i++) free(parts[i].sphere);
    free(three.sphere);

    /* A weight sum below 1 pulls a vertex toward the world origin: through clip x = 2x - 10, w = z, the cube at (12, 0, 10) lies past +x at
     * weight 1 (x 12..16, w 9..11) and not at weight 0.5 (x 1..3, w 4.5..5.5). */
    const float scaled[16] = {2, 0, 0, -10, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0};
    const float far[12] = {1, 0, 0, 12, 0, 1, 0, 0, 0, 0, 1, 10};
    memcpy(palette, far, sizeof far);
    assert(gxm_spheres_outside(&bones, palette, scaled));
    boneWeight[0] = 0.5f;
    GxmBucketBones half = gxm_bucket_bones(corners, boneIndex, boneWeight, 2, 0, 8);
    assert(half.weightMin == 0.5f && half.weightMax == 1.0f);
    assert(!gxm_spheres_outside(&half, palette, scaled));
    /* A negative weight: no bound. */
    boneWeight[0] = -0.5f;
    GxmBucketBones negative = gxm_bucket_bones(corners, boneIndex, boneWeight, 2, 0, 8);
    memcpy(palette, right, sizeof right);
    assert(negative.weightMin < 0.0f && !gxm_spheres_outside(&negative, palette, clip));
    free(bones.sphere);
    free(both.sphere);
    free(half.sphere);
    free(negative.sphere);

    {
        /* Restore runs: a nearer sprite over the whole target hides a farther one wholly behind it, not a nearer one or one at its depth. */
        GxmRunCover big, small, near, same, edge, off, flat;
        assert(sprite(-2, -2, 2, 2, 0.5f, 1, &big) && big.corners == 4 && big.count == 4 && big.covers);
        assert(sprite(-0.5f, -0.5f, 0.5f, 0.5f, 0.6f, 1, &small) && small.count == 4);
        assert(gxm_run_hides(&big, &small) && !gxm_run_hides(&small, &big));
        assert(sprite(-0.5f, -0.5f, 0.5f, 0.5f, 0.4f, 1, &near) && !gxm_run_hides(&big, &near));
        assert(sprite(-0.5f, -0.5f, 0.5f, 0.5f, 0.5f, 1, &same) && !gxm_run_hides(&big, &same));
        /* Past the target's edge only the part on it counts: a sprite over the right half and beyond hides one inside its on-target part... */
        GxmRunCover right, inside;
        assert(sprite(0, -2, 3, 2, 0.5f, 1, &right) && right.count == 4);
        assert(sprite(0.1f, -0.5f, 5, 0.5f, 0.6f, 1, &inside) && gxm_run_hides(&right, &inside));
        /* ...but not one that reaches within a pixel of its edge on the target. */
        assert(sprite(0.001f, -0.5f, 0.5f, 0.5f, 0.6f, 1, &edge) && !gxm_run_hides(&right, &edge));
        /* A sprite off the target has no pixel to cut. */
        assert(sprite(1.5f, 1.5f, 2, 2, 0.6f, 1, &off) && off.count == 0);
        /* With its depth test off a front run hides any run inside it; a back run without one is hidden only by such a run. */
        GxmRunCover always, back;
        assert(sprite(-2, -2, 2, 2, 0.9f, 0, &always) && gxm_run_hides(&always, &near));
        assert(sprite(-0.5f, -0.5f, 0.5f, 0.5f, 0.6f, 0, &back) && !gxm_run_hides(&big, &back) && gxm_run_hides(&always, &back));
        /* Outside (-1, 1) in z / w, or culled, a run covers nothing for sure. */
        assert(sprite(-2, -2, 2, 2, 1.5f, 1, &flat) && !flat.covers);
        /* Two triangles that do not share an edge, or make a concave quad, are not a run it knows. */
        const float a[4] = {-1, -1, 0, 1}, b[4] = {1, -1, 0, 1}, c[4] = {1, 1, 0, 1}, d[4] = {-1, 1, 0, 1}, e[4] = {0, 0.9f, 0, 1};
        const float *const square[6] = {a, b, c, a, c, d};
        GxmRunCover run;
        assert(gxm_run_cover(square, 2, 960, 544, 1, 0, &run) && run.count == 4);
        const float *const notShared[6] = {a, b, c, d, e, a};
        assert(!gxm_run_cover(notShared, 2, 960, 544, 1, 0, &run));
        const float f[4] = {0.2f, -0.5f, 0, 1};
        const float *const concave[6] = {a, b, f, b, c, f};
        assert(!gxm_run_cover(concave, 2, 960, 544, 1, 0, &run));
        const float behind[4] = {0, 0, 0, -1};
        const float *const back3[6] = {a, b, behind, NULL, NULL, NULL};
        assert(!gxm_run_cover(back3, 1, 960, 544, 1, 0, &run));
        GxmRunCover culled;
        assert(gxm_run_cover(square, 2, 960, 544, 1, 1, &culled) && !culled.covers && !gxm_run_hides(&culled, &small));
    }
    /* gxm_floorf and gxm_ceilf are libm's bit for bit on every float (a NaN on any NaN). */
    for (uint64_t bits = 0; bits <= UINT32_MAX; bits++) {
        const uint32_t word = (uint32_t)bits;
        float x;
        memcpy(&x, &word, sizeof x);
        const float want[2] = {floorf(x), ceilf(x)}, got[2] = {gxm_floorf(x), gxm_ceilf(x)};
        for (int k = 0; k < 2; k++) assert(x != x ? got[k] != got[k] : memcmp(&want[k], &got[k], sizeof x) == 0);
    }

    {
        /* boss-2916's darkening: 8 x 7 tiles from pixel -1 to 961 and 545, each a strip of four vertices. Together they hold the target;
         * less one tile, or a tile that misses a column, they do not. */
        const float xs[9] = {-1, 120, 240, 360, 480, 600, 720, 840, 961}, ys[8] = {-1, 78, 155, 233, 311, 389, 466, 545};
        uint16_t box[56][4];
        unsigned n = 0;
        for (int j = 0; j < 7; j++)
            for (int i = 0; i < 8; i++, n++) {
                float v[4][4];
                const float at[4][2] = {{xs[i], ys[j]}, {xs[i + 1], ys[j]}, {xs[i], ys[j + 1]}, {xs[i + 1], ys[j + 1]}};
                for (int k = 0; k < 4; k++) v[k][0] = at[k][0] / 480.0f - 1.0f, v[k][1] = 1.0f - at[k][1] / 272.0f, v[k][2] = 0.0f, v[k][3] = 1.0f;
                const float *const p[6] = {v[0], v[1], v[2], v[1], v[2], v[3]};
                assert(gxm_rect_pixels(p, 960, 544, box[n]));
            }
        assert(box[0][0] == 0 && box[0][1] == 0 && box[0][2] == 120 && box[1][0] == 120 && box[55][2] == 960 && box[55][3] == 544);
        const uint16_t whole[4] = {0, 0, 960, 544}, part[4] = {100, 70, 300, 200}, none[4] = {0, 0, 0, 0};
        assert(add_all((const uint16_t (*)[4])box, 56, whole) && add_all((const uint16_t (*)[4])box, 56, part));
        assert(!add_all((const uint16_t (*)[4])box, 55, whole) && !add_all((const uint16_t (*)[4])box, 56, none));
        uint16_t reversed[56][4];
        for (unsigned k = 0; k < 56; k++) memcpy(reversed[k], box[55 - k], sizeof reversed[k]);
        assert(add_all((const uint16_t (*)[4])reversed, 56, whole));
        box[9][2]--;
        assert(!add_all((const uint16_t (*)[4])box, 56, whole));
        /* Not a rectangle: a diagonal not shared, or a slanted side. */
        float v[4][4] = {{-1, 1, 0, 1}, {1, 1, 0, 1}, {-1, -1, 0, 1}, {1, -1, 0, 1}};
        const float *const apart[6] = {v[0], v[1], v[2], v[0], v[2], v[3]};
        uint16_t b[4];
        assert(!gxm_rect_pixels(apart, 960, 544, b));
        v[3][0] = 0.5f;
        const float *const slanted[6] = {v[0], v[1], v[2], v[1], v[2], v[3]};
        assert(!gxm_rect_pixels(slanted, 960, 544, b));
    }
    random_sets();
    puts("gxm_cover_test: ok");
    return 0;
}
