/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_sprites_test.c -lm -o gxm_sprites_test && ./gxm_sprites_test
 * (and with -D__ARM_NEON -Itools/p3vita/gxm-host for the vectors). A list of particle sprites read once (sprites.h) against the code by
 * vertices and by triangles it stands for, to the bit; the rows a segment reaches; and the scan of a texture's dead texels by blocks
 * (support.h gxm_alpha_cells). */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../../src/render/gxm/sprites.h"

#define WIDTH 960.0f
#define HEIGHT 544.0f
#define SPRITES 40
#define SPARE 7

static uint32_t sSeed = 7;
static uint32_t any(void) { return sSeed = sSeed * 1664525u + 1013904223u, sSeed >> 8; }
static float uniform(float low, float high) { return low + (high - low) * (float)any() / 16777216.0f; }
static int below(int n) { return (int)(any() % (uint32_t)n); }
static int same(float a, float b) { return memcmp(&a, &b, sizeof a) == 0 || (a == 0.0f && b == 0.0f); }

typedef struct { float at[(SPRITES * 4 + SPARE)][GXM_SPRITE_FLOATS]; uint32_t index[SPRITES * 6]; } List;

/* Turned sprites in front of the camera, in any order in the buffer, some of its vertices in no triangle. */
static void random_list(List *l)
{
    static const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    static const uint32_t order[6] = {0, 2, 1, 0, 3, 2};
    for (int k = 0; k < SPRITES * 4 + SPARE; k++)
        for (int f = 0; f < (int)GXM_SPRITE_FLOATS; f++) l->at[k][f] = -1.0f; /* a stale vertex: alpha -1 would be told by the least alpha */
    int place[SPRITES];
    for (int s = 0; s < SPRITES; s++) place[s] = s;
    for (int s = SPRITES - 1; s > 0; s--) {
        const int other = below(s + 1), swap = place[s];
        place[s] = place[other], place[other] = swap;
    }
    for (int s = 0; s < SPRITES; s++) {
        const uint32_t first = (uint32_t)(place[s] * 4 + (place[s] > SPRITES / 2 ? SPARE : 0));
        const float w = uniform(2.0f, 900.0f), x = uniform(-1.2f, 1.2f) * w, y = uniform(-1.2f, 1.2f) * w, turn = below(3) == 0 ? 0.0f : uniform(0.0f, 6.3f);
        const float rx = uniform(0.01f, 0.8f) * w, ry = uniform(0.01f, 0.8f) * w, cosine = cosf(turn), sine = sinf(turn), z = uniform(-0.99f, 1.0f) * w;
        float colour[4];
        for (int k = 0; k < 4; k++) colour[k] = (float)below(256) / 255.0f;
        for (int k = 0; k < 4; k++) {
            const float a = (uv[k][0] * 2.0f - 1.0f) * rx, b = (uv[k][1] * 2.0f - 1.0f) * ry;
            const float v[GXM_SPRITE_FLOATS] = {x + a * cosine - b * sine, y - a * sine - b * cosine, z, w, colour[0], colour[1], colour[2], colour[3], uv[k][0], uv[k][1]};
            memcpy(l->at[first + (uint32_t)k], v, sizeof v);
        }
        for (int k = 0; k < 6; k++) l->index[s * 6 + k] = first + order[k];
    }
}

static uint32_t sKept;
static int read_list(const List *l, GxmImVertex *out, uint16_t *order, const float material[4], GxmSpriteFog fog, float *alphaMin)
{
    return gxm_sprites_read(out, order, l->at[0], SPRITES * 4 + SPARE, l->index, SPRITES, gxm_four(material[0], material[1], material[2], material[3]), fog, &sKept, alphaMin);
}

static void reads_as_vertices(void)
{
    static List l;
    static GxmImVertex out[SPRITES * 4];
    uint16_t order[SPRITES * 6];
    for (int round = 0; round < 300; round++) {
        random_list(&l);
        const float material[4] = {uniform(0, 1), uniform(0, 1), uniform(0, 1), uniform(0.1f, 1)};
        const GxmSpriteFog fog = {uniform(300.0f, 900.0f), round % 2 ? uniform(10.0f, 600.0f) : 0.0f};
        float alphaMin = 5.0f, least = 1.0f;
        assert(read_list(&l, out, order, material, fog, &alphaMin));
        for (int k = 0; k < SPRITES * 6; k++) {
            const float *v = l.at[l.index[k]];
            assert(order[k] / 4 == k / 6);
            const GxmImVertex *o = &out[order[k]];
            for (int f = 0; f < 4; f++) assert(same(o->pos[f], v[f]) && same(o->col[f], v[4 + f] * material[f]));
            assert(same(o->uv[0], v[8]) && same(o->uv[1], v[9]));
            const float factor = fog.span != 0.0f ? gxm_minf(gxm_maxf((fog.farPlane - v[3]) / fog.span, 0.0f), 1.0f) : 1.0f;
            assert(same(o->fog, factor));
            least = gxm_alpha_min(least, o->col[3]);
        }
        assert(same(alphaMin, least));
    }
}

/* Anything that is not such a list is left to the code by triangles. */
static void refuses_others(void)
{
    static List l;
    static GxmImVertex out[SPRITES * 4];
    uint16_t order[SPRITES * 6];
    const float material[4] = {1, 1, 1, 1};
    const GxmSpriteFog none = {0};
    float alphaMin;
    for (int sprite = 0; sprite < SPRITES; sprite++) {
        for (int corner = 0; corner < 4; corner++)
            for (int f = 2; f < (int)GXM_SPRITE_FLOATS; f++) {
                random_list(&l);
                assert(read_list(&l, out, order, material, none, &alphaMin));
                l.at[l.index[sprite * 6] + (uint32_t)corner][f] += 0.25f;
                assert(!read_list(&l, out, order, material, none, &alphaMin));
            }
        for (int k = 0; k < 6; k++) {
            random_list(&l);
            l.index[sprite * 6 + k] ^= 1u;
            assert(!read_list(&l, out, order, material, none, &alphaMin));
        }
        random_list(&l);
        l.index[sprite * 6 + 1] ^= 1u, l.index[sprite * 6 + 5] ^= 1u; /* the corner both triangles share */
        assert(!read_list(&l, out, order, material, none, &alphaMin));
        for (int f = 2; f < 4; f++) {
            random_list(&l);
            l.at[l.index[sprite * 6] + 1][f] += 0.25f, l.at[l.index[sprite * 6] + 3][f] += 0.25f; /* a side nearer than the other */
            assert(!read_list(&l, out, order, material, none, &alphaMin));
        }
        random_list(&l);
        uint32_t last = 0;
        for (int s = 0; s < SPRITES; s++) last = l.index[s * 6] > last ? l.index[s * 6] : last;
        const GxmFour white = gxm_four(1, 1, 1, 1);
        assert(gxm_sprites_read(out, order, l.at[0], last + 4, l.index, SPRITES, white, none, &sKept, &alphaMin));
        assert(!gxm_sprites_read(out, order, l.at[0], last + 3, l.index, SPRITES, white, none, &sKept, &alphaMin));
        random_list(&l);
        for (int k = 0; k < 6; k++) l.index[sprite * 6 + k] += SPRITES * 4 + SPARE - 3 - l.index[sprite * 6]; /* one corner past the end */
        assert(!read_list(&l, out, order, material, none, &alphaMin));
    }
}

/* A sprite in front of the near plane shows nowhere: it is left out, and the others are read as if the list never had it. */
static void leaves_out_behind(void)
{
    static List l;
    static GxmImVertex all[SPRITES * 4], out[SPRITES * 4];
    uint16_t order[SPRITES * 6], allOrder[SPRITES * 6];
    const float material[4] = {1, 1, 1, 1};
    const GxmSpriteFog none = {0};
    for (int round = 0; round < 300; round++) {
        random_list(&l);
        float alphaMin, least = 1.0f;
        assert(read_list(&l, all, allOrder, material, none, &alphaMin) && sKept == SPRITES);
        int gone[SPRITES], left = 0;
        for (int s = 0; s < SPRITES; s++) {
            gone[s] = round == 0 || below(3) == 0;
            const int how = below(3);
            for (int k = 0; k < 4 && gone[s]; k++) {
                float *v = l.at[l.index[s * 6] + (uint32_t)k];
                if (how == 0) v[2] = -1.01f * v[3];
                else v[3] = how == 1 ? 0.0f : -5.0f;
            }
        }
        assert(read_list(&l, out, order, material, none, &alphaMin));
        for (int s = 0; s < SPRITES; s++) {
            if (gone[s]) continue;
            assert(memcmp(&out[left * 4], &all[s * 4], 4 * sizeof *out) == 0);
            for (int k = 0; k < 6; k++) assert(order[left * 6 + k] == allOrder[s * 6 + k] - (s - left) * 4);
            least = gxm_alpha_min(least, all[s * 4].col[3]);
            left++;
        }
        assert(sKept == (uint32_t)left && same(alphaMin, least));
    }
}

static void maps_as_triangles(void)
{
    static List l;
    static GxmImVertex out[SPRITES * 4];
    uint16_t order[SPRITES * 6];
    const float material[4] = {1, 1, 1, 1};
    int second = 0;
    for (int round = 0; round < 500; round++) {
        random_list(&l);
        float alphaMin;
        assert(read_list(&l, out, order, material, (GxmSpriteFog){0}, &alphaMin));
        for (int s = 0; s < SPRITES; s++) {
            GxmImVertex *corner = &out[s * 4];
            if (round % 4 == 0) corner[1 + below(3)].pos[below(2)] += uniform(-0.006f, 0.006f) * corner[0].pos[3]; /* no parallelogram: the map strays */
            float screen[6][2], uv[6][2], box[4] = {INFINITY, INFINITY, -INFINITY, -INFINITY};
            const uint16_t local[2][3] = {{0, 1, 2}, {3, 4, 5}};
            for (int k = 0; k < 6; k++) {
                const GxmImVertex *p = &out[order[s * 6 + k]];
                screen[k][0] = (p->pos[0] / p->pos[3] + 1.0f) * 0.5f * WIDTH;
                screen[k][1] = (1.0f - p->pos[1] / p->pos[3]) * 0.5f * HEIGHT;
                uv[k][0] = p->uv[0], uv[k][1] = p->uv[1];
                for (int a = 0; a < 2; a++) box[a] = gxm_minf(box[a], screen[k][a]), box[a + 2] = gxm_maxf(box[a + 2], screen[k][a]);
            }
            const GxmSprite placed = gxm_sprite_place(corner, WIDTH, HEIGHT);
            float map[6], a, b, ownMap[6], ownA, ownB, ownBox[4];
            for (int t = 0; t < 2; t++) {
                assert(same(placed.twice[t], fabsf(gxm_support_cross(screen[t * 3], screen[t * 3 + 1], screen[t * 3 + 2]))));
                float half[4], whole[4] = {INFINITY, INFINITY, -INFINITY, -INFINITY}, slope[4];
                for (int k = t * 3; k < t * 3 + 3; k++)
                    for (int c = 0; c < 2; c++) whole[c] = gxm_minf(whole[c], screen[k][c]), whole[c + 2] = gxm_maxf(whole[c + 2], screen[k][c]);
                gxm_sprite_half_box(&placed, t, half);
                for (int k = 0; k < 4; k++) assert(same(half[k], whole[k]));
                assert(gxm_support_map(128, 128, (const float (*)[2])screen, (const float (*)[2])uv, &local[t], 1, 0.5f, map, &a, &b));
                gxm_sprite_slopes(&placed, t, slope);
                assert(same(slope[0], map[1]) && same(slope[1], map[2]) && same(slope[2], map[4]) && same(slope[3], map[5]));
            }
            second += placed.twice[1] > placed.twice[0];
            const int fits = gxm_support_map(128, 128, (const float (*)[2])screen, (const float (*)[2])uv, local, 2, 0.5f, map, &a, &b);
            assert(gxm_sprite_map(&placed, 0.5f, ownMap, &ownA, &ownB) == fits);
            gxm_sprite_box(&placed, ownBox);
            for (int k = 0; k < 4; k++) assert(same(ownBox[k], box[k]));
            if (!fits) continue;
            for (int k = 0; k < 6; k++) assert(same(ownMap[k], map[k]));
            assert(same(ownA, a) && same(ownB, b));
        }
    }
    assert(second > 100);
    GxmSprite flat = {0};
    float map[6], a, b;
    assert(!gxm_sprite_map(&flat, 0.5f, map, &a, &b));
}

static void rows_as_one_by_one(void)
{
    enum { ROWS = 17 };
    for (int round = 0; round < 2000; round++) {
        GxmRows rows;
        gxm_rows_clear(&rows);
        float expect[ROWS][2] = {{0}}, span[ROWS][2];
        int reached[ROWS] = {0};
        for (int k = below(6); k-- > 0;) {
            const int first = below(ROWS), end = first + 1 + below(ROWS - first);
            const float x0 = uniform(0.0f, 900.0f), x1 = x0 + uniform(0.1f, 60.0f);
            gxm_rows_widen(&rows, first, end, x0, x1);
            for (int r = first; r < end; r++) {
                expect[r][0] = reached[r] ? gxm_minf(expect[r][0], x0) : x0;
                expect[r][1] = reached[r] ? gxm_maxf(expect[r][1], x1) : x1;
                reached[r] = 1;
            }
        }
        gxm_rows_spans(&rows, ROWS, span);
        for (int r = 0; r < ROWS; r++) assert(same(span[r][0], expect[r][0]) && same(span[r][1], expect[r][1]));
    }
}

/* gxm_alpha_cells' rows, texel by texel. */
static void cells_as_texels(void)
{
    enum { H = 6 };
    static uint8_t palette[256 * 4], texels[256 * H];
    for (int round = 0; round < 4000; round++) {
        const int depth = round % 2 ? 8 : 4, w = 8 << below(6), dead = below(3) == 0 ? 0 : below(200), values = depth == 8 ? 256 : 16;
        const int from = below(values), to = from + below(values - from), some = below(4);
        const int noDead = below(8) == 0;
        for (int k = 0; k < values; k++) palette[k * 4 + 3] = (uint8_t)(!noDead && ((k >= from && k <= to) || below(4) < some) ? below(dead + 1) : dead + 1 + below(255 - dead));
        for (int k = 0; k < w * H; k++) texels[k] = 0;
        for (int y = 0; y < H; y++) {
            const int alive = below(4) == 0 ? 0 : below(w), start = below(w);
            for (int x = 0; x < w; x++) {
                const int value = x >= start && x < start + alive && below(3) ? below(values) : from + below(to - from + 1);
                if (depth == 8) texels[y * w + x] = (uint8_t)value;
                else texels[(y * w + x) / 2] |= (uint8_t)(value << (x % 2 * 4));
            }
        }
        int lo[H + 1], hi[H + 1];
        gxm_alpha_cells(palette, texels, depth, w, H, dead, lo, hi);
        for (int cy = -1; cy < H; cy++) {
            int l = w, r = -1;
            for (int y = 0; y < H; y++) {
                if (y != cy && y != cy + 1 && !((cy < 0 || cy == H - 1) && (y == 0 || y == H - 1))) continue;
                for (int x = 0; x < w; x++) {
                    const int value = depth == 8 ? texels[y * w + x] : texels[(y * w + x) / 2] >> (x % 2 * 4) & 15;
                    if (palette[value * 4 + 3] <= dead) continue;
                    if (x < l) l = x;
                    if (x > r) r = x;
                }
            }
            assert(lo[cy + 1] == (r < 0 ? 0 : r == w - 1 ? -1 : l - 1) && hi[cy + 1] == (r < 0 ? -2 : l == 0 ? w - 1 : r));
        }
    }
}

int main(void)
{
    reads_as_vertices();
    refuses_others();
    leaves_out_behind();
    maps_as_triangles();
    rows_as_one_by_one();
    cells_as_texels();
    puts("gxm_sprites_test: ok");
    return 0;
}
