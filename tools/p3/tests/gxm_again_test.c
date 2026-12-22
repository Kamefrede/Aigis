/* gxm.c fold_again (gxm_again_broken.sh builds and runs it): over random lists of textured rectangles, blended and then added again, whole
 * or as two triangles, the draws marked give each pixel what the list gave it, to one level. The list is drawn in order on a small target of
 * bytes, a triangle's pixels by the sign of its sides, with each blend rounded as the target stores it; the marked list by kTwiceSource's
 * formula. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/render/gxm/gxm.c"

uint32_t p4pc_flip_count(void) { return 0; }
uint64_t p4_os_now_ns(void) { return 0; }

#define CHECK(ok, what) do { if (!(ok)) { printf("list %u: %s\n", sList, what); exit(1); } } while (0)
enum { LISTS = 30000, DRAWS = 12, SIZE = 16, WAYS = 14 };
static unsigned sList;
static uint8_t sTexels[64] __attribute__((aligned(16)));
static ImVertex sVertices[DRAWS][4];
static uint16_t sIndices[DRAWS][6];

static unsigned below(unsigned n)
{
    static uint32_t x = 88172645u;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return x % n;
}

/* Half `half` (2: both) of a rectangle, in one colour. */
static Draw *layer(uint8_t blend, int half, const float box[4], const float colour[4])
{
    static const uint16_t corner[6] = {0, 1, 2, 2, 1, 3};
    const unsigned i = sDrawCount++;
    Draw *d = &sDraws[i];
    memset(d, 0, sizeof *d);
    for (int k = 0; k < 4; k++)
        sVertices[i][k] = (ImVertex){.pos = {box[(k & 1) * 2] / SIZE * 2.0f - 1.0f, 1.0f - box[(k >> 1) * 2 + 1] / SIZE * 2.0f, 0.5f, 1.0f},
                                     .col = {colour[0], colour[1], colour[2], colour[3]}, .uv = {(float)(k & 1), (float)(k >> 1)}, .fog = 1.0f};
    d->indexCount = half == 2 ? 6 : 3;
    for (unsigned k = 0; k < d->indexCount; k++) sIndices[i][k] = corner[(half == 1 ? 3u : 0u) + k];
    d->kind = IM2D, d->blend = blend, d->mask = SCE_GXM_COLOR_MASK_ALL, d->fix = 1.0f, d->testMode = ALPHA_TEST_OFF, d->clip = CLIP_NONE;
    d->vertices = sVertices[i], d->vertexBytes = sizeof sVertices[i], d->indices = sIndices[i], d->primitive = SCE_GXM_PRIMITIVE_TRIANGLES;
    sceGxmTextureInitLinear(&d->texture, sTexels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 4, 4, 0);
    return d;
}

static uint8_t stored(float x) { return (uint8_t)(gxm_minf(gxm_maxf(x, 0.0f), 1.0f) * 255.0f + 0.5f); }

static void draw(uint8_t target[SIZE][SIZE][4], const Draw *d, int twice)
{
    const ImVertex *v = d->vertices;
    for (uint32_t t = 0; t + 2 < d->indexCount; t += 3)
        for (int y = 0; y < SIZE; y++)
            for (int x = 0; x < SIZE; x++) {
                /* off the centre, so none lies on the diagonal of a rectangle */
                const float p[2] = {((float)x + 0.503f) / SIZE * 2.0f - 1.0f, 1.0f - ((float)y + 0.5071f) / SIZE * 2.0f};
                int positive = 0;
                for (int k = 0; k < 3; k++)
                    positive += gxm_support_cross(v[d->indices[t + k]].pos, v[d->indices[t + (k + 1) % 3]].pos, p) > 0.0f;
                if (positive % 3 != 0) continue;
                const float *c = v[d->indices[t]].col, a = c[3];
                for (int k = 0; k < 3; k++) {
                    const float under = (float)target[y][x][k] / 255.0f;
                    target[y][x][k] = stored(twice ? gxm_minf(1.0f, c[k] * (2.0f * a)) + under * (1.0f - a)
                                                   : d->blend == 1 ? c[k] * a + under * (1.0f - a) : c[k] * a + under);
                }
                target[y][x][3] = stored(a);
            }
}

int main(void)
{
    unsigned folded[2] = {0, 0}, kept[WAYS] = {0};
    static const uint16_t other[3] = {0, 1, 3};
    sPassSlot[1] = 0, sTargetW[0] = SIZE, sTargetH[0] = SIZE;
    for (sList = 0; sList < LISTS; sList++) {
        uint8_t want[SIZE][SIZE][4], got[SIZE][SIZE][4];
        for (size_t k = 0; k < sizeof want; k++) ((uint8_t *)want)[k] = (uint8_t)below(256);
        memcpy(got, want, sizeof got);
        sDrawCount = 0;
        const float box[4] = {(float)below(8), (float)below(8), (float)(9 + below(7)), (float)(9 + below(7))};
        const float colour[4] = {(float)below(256) / 255.0f, (float)below(256) / 255.0f, (float)below(256) / 255.0f, (float)below(256) / 255.0f};
        const int halves = (int)below(2), way = (int)below(WAYS) * (int)below(2);
        const float at[4] = {(float)below(8), (float)below(8), 15.0f, 15.0f};
        if (below(2)) layer((uint8_t)(1 + below(2)), 2, at, colour);
        const unsigned first = sDrawCount;
        for (uint8_t blend = 1; blend <= 2; blend++)
            for (int half = 0; half <= halves; half++) layer(blend, halves ? half : 2, box, colour);
        const unsigned second = first + (unsigned)halves + 1u, last = sDrawCount - 1u;
        /* One thing that keeps the rectangle's two passes apart. */
        int folds = 0;
        switch (way) {
        case 1: sVertices[last][0].col[1] += 0.25f; break;
        case 2: sceGxmTextureInitLinear(&sDraws[last].texture, sTexels + 16, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 4, 4, 0); break;
        case 3: sDraws[last].blend = 1; break;
        case 4: sDraws[first].blend = 2; break;
        case 5: sDraws[last].testMode = ALPHA_TEST_DISCARD; break;
        case 6: sDraws[last].fog = 1; break;
        case 7: sDraws[last].fix = 0.5f; break;
        case 8: sDraws[last].depthTest = 1; break;
        case 9: sDraws[last].pass = 1; break;
        case 10: sDraws[last].mask = SCE_GXM_COLOR_MASK_A; break;
        case 11: sDraws[last].fused = FUSED_STAMP; break;
        case 12: /* the second half over the first: not a rectangle's */
            if (halves) memcpy(sIndices[first + 1], other, sizeof other), memcpy(sIndices[last], other, sizeof other);
            else folds = 1;
            break;
        case 13: sIndices[second][0] = sIndices[second][1]; break;
        default: folds = 1;
        }
        if (below(2)) layer(1, 2, at, colour);
        fold_again();
        const int marked = sDraws[first].fused == FUSED_TWICE;
        for (unsigned i = 0; i < sDrawCount; i++) {
            const int in = marked && i >= first && i <= last;
            if (way != 11 || i != last)
                CHECK(sDraws[i].fused == (!in ? FUSED_NONE : i < second ? FUSED_TWICE : FUSED_AGAIN), "a draw marked outside a pair, or half a pair");
        }
        CHECK(marked == folds, folds ? "a rectangle's two passes not folded" : "two passes folded that differ");
        for (unsigned i = 0; i < sDrawCount; i++) {
            draw(want, &sDraws[i], 0);
            if (sDraws[i].fused != FUSED_AGAIN) draw(got, &sDraws[i], sDraws[i].fused == FUSED_TWICE);
        }
        folded[halves] += marked, kept[way] += !marked;
        if (!marked || sDrawCount - 1u != last) continue; /* a draw after it may widen the level */
        for (int y = 0; y < SIZE; y++)
            for (int x = 0; x < SIZE; x++)
                for (int k = 0; k < 4; k++) CHECK(abs(want[y][x][k] - got[y][x][k]) <= (k < 3), "a pixel more than a level off");
    }
    for (int way = 1; way < WAYS; way++) CHECK(kept[way] > LISTS / 200, "too few cases");
    printf("gxm_again_test: %u rectangles folded, %u as two halves\n", folded[0] + folded[1], folded[1]);
    CHECK(folded[0] > LISTS / 10 && folded[1] > LISTS / 10, "too few cases");
    return 0;
}
