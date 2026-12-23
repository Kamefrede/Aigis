/* gxm.c fold_flashes, drop_unseen, alpha_ahead and run_box (gxm_flash_broken.sh builds and runs it).
 * Flashes: over random lists of one-colour layers added over the whole target, fused pairs that add, cut or not, and draws that keep two
 * flashes apart, the draws marked give each pixel what the list gave it, but for the roundings left out.
 * Shadows: over random lists of DATE meshes, those left out for their alpha of 0, with the stencil seed over the box of those left, leave
 * every colour as the whole list does, also when a run takes the alpha before it for 1 outside a stain (known_alphas). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/render/gxm/gxm.c"

uint32_t p4pc_flip_count(void) { return 0; }
uint64_t p4_os_now_ns(void) { return 0; }

#define CHECK(ok, what) do { if (!(ok)) { printf("list %u: %s\n", sList, what); exit(1); } } while (0)
enum { LISTS = 30000, DRAWS = 24, SIZE = 16 };
typedef uint8_t Target[SIZE][SIZE][4];
static unsigned sList;
static uint8_t sTexels[64] __attribute__((aligned(16)));
static ImVertex sVertices[DRAWS][4];
static ImVertex sPolygon[DRAWS][4];
static const uint16_t kCorners[6] = {0, 1, 2, 2, 1, 3};

static unsigned below(unsigned n)
{
    static uint32_t x = 88172645u;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return x % n;
}

static float byte(unsigned most) { return (float)below(most + 1u) / 255.0f; }

static Draw *add(uint8_t blend, const float box[4])
{
    const unsigned i = sDrawCount++;
    Draw *d = &sDraws[i];
    memset(d, 0, sizeof *d);
    const float colour[4] = {byte(255), byte(255), byte(255), byte(255)};
    for (int k = 0; k < 4; k++) {
        sVertices[i][k] = (ImVertex){.pos = {box[(k & 1) * 2] / SIZE * 2.0f - 1.0f, 1.0f - box[(k >> 1) * 2 + 1] / SIZE * 2.0f, 0.5f, 1.0f}, .fog = 1.0f};
        memcpy(sVertices[i][k].col, colour, sizeof colour);
    }
    d->kind = IM2D, d->pass = 1, d->blend = blend, d->mask = SCE_GXM_COLOR_MASK_ALL, d->fix = 1.0f, d->testMode = ALPHA_TEST_OFF, d->clip = CLIP_NONE;
    d->vertices = sVertices[i], d->vertexBytes = sizeof sVertices[i], d->indices = kCorners, d->indexCount = 6;
    d->primitive = SCE_GXM_PRIMITIVE_TRIANGLES;
    return d;
}

static void texture(Draw *d) { sceGxmTextureInitLinear(&d->texture, sTexels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 4, 4, 0); }

/* A fused pair, its texels white and its stamp's alpha 1 in the support; cut: to the rectangle support. */
static void pair(const float box[4], const float *support)
{
    Draw *stamp = add(0, box);
    stamp->mask = SCE_GXM_COLOR_MASK_A, stamp->fused = FUSED_STAMP;
    texture(stamp);
    Draw *layer = add(7, box);
    layer->fused = FUSED_LAYER;
    texture(layer);
    if (support == NULL) return;
    stamp->clip = CLIP_STAMP, layer->clip = CLIP_LAYER;
    ImVertex *p = sPolygon[stamp - sDraws];
    for (int k = 0; k < 4; k++)
        p[k] = (ImVertex){.pos = {support[k == 1 || k == 2 ? 2 : 0] / SIZE * 2.0f - 1.0f, 1.0f - support[k >= 2 ? 3 : 1] / SIZE * 2.0f, 0.0f, 1.0f}};
    stamp->supportPolygon = p, stamp->supportCount = 4;
}

static uint8_t stored(float x) { return (uint8_t)(gxm_minf(gxm_maxf(x, 0.0f), 1.0f) * 255.0f + 0.5f); }

/* The pixel lies between two opposite corners. */
static int within(const float a[4], const float b[4], int x, int y)
{
    const float px = ((float)x + 0.5f) / SIZE * 2.0f - 1.0f, py = 1.0f - ((float)y + 0.5f) / SIZE * 2.0f;
    return px > a[0] && px < b[0] && py < a[1] && py > b[1];
}

static int inside(const Draw *d, int x, int y)
{
    const ImVertex *v = d->vertices;
    return within(v[0].pos, v[3].pos, x, y);
}

static int supported(const Draw *stamp, int x, int y)
{
    return stamp->clip != CLIP_STAMP || within(stamp->supportPolygon[0].pos, stamp->supportPolygon[2].pos, x, y);
}

/* The list as recorded (folded 0), or as gxm.c draws it with the marks fold_flashes left. Counts the roundings of each pixel. */
static void draw_list(Target t, uint8_t rounds[SIZE][SIZE], int folded)
{
    for (unsigned i = 0; i < sDrawCount; i++) {
        const Draw *d = &sDraws[i];
        if (d->fused == FUSED_STAMP || d->pass != 1 || d->mask == SCE_GXM_COLOR_MASK_NONE || (folded && wholly_unseen(d))) continue;
        const float *c = ((const ImVertex *)d->vertices)->col;
        for (int y = 0; y < SIZE; y++)
            for (int x = 0; x < SIZE; x++) {
                float flash[4] = {0};
                if (folded && d->fused == FUSED_FLASH && supported(d - 2, x, y)) continue; /* the pair before added it */
                int on = inside(d, x, y);
                if (d->fused == FUSED_LAYER) {
                    on = on && supported(d - 1, x, y);
                    if (folded && i + 1 < sDrawCount && d[1].fused == FUSED_FLASH && on) flash_colour(d + 1, flash);
                }
                if (!on) continue;
                const float scale = d->blend == 3 || d->kind == CLEAR ? 1.0f : c[3], keep = d->kind == CLEAR ? 0.0f : d->blend == 1 ? 1.0f - c[3] : 1.0f;
                for (int k = 0; k < 3; k++) t[y][x][k] = stored(c[k] * scale + flash[k] + (float)t[y][x][k] / 255.0f * keep);
                rounds[y][x]++;
            }
    }
}

static void flashes(void)
{
    static const float whole[4] = {0, 0, SIZE, SIZE};
    enum { WAYS = 14 };
    unsigned joined = 0, foldedCut = 0, foldedWhole = 0, apart[WAYS] = {0};
    for (sList = 0; sList < LISTS; sList++) {
        Target want, got;
        uint8_t rounds[2][SIZE][SIZE] = {0};
        for (size_t k = 0; k < sizeof want; k++) ((uint8_t *)want)[k] = (uint8_t)below(200);
        memcpy(got, want, sizeof got);
        sDrawCount = 0;
        const float part[4] = {(float)below(6), (float)below(6), (float)(9 + below(7)), (float)(9 + below(7))};
        const float *box = below(2) ? whole : part, *support = below(2) ? part : NULL;
        const int before = (int)below(2), between = (int)below(2), way = (int)below(WAYS) * (int)below(2);
        if (before) pair(box, support);
        Draw *first = add(2, whole);
        if (way == 0 && below(2)) {
            Draw *clear = add(0, whole);
            clear->kind = CLEAR, clear->mask = SCE_GXM_COLOR_MASK_NONE;
        }
        if (between) pair(box, support);
        switch (way) { /* what keeps the two flashes apart */
        case 1: add(1, part); break;
        case 2: add(1, whole)->kind = CLEAR; break;
        case 3: ((ImVertex *)first->vertices)[2].col[1] += 0.25f; break;
        case 4: ((ImVertex *)first->vertices)[1].pos[0] = 0.5f, ((ImVertex *)first->vertices)[3].pos[0] = 0.5f; break;
        case 5: texture(first); break;
        case 6: first->testMode = ALPHA_TEST_DISCARD; break;
        case 7: first->fog = 1; break;
        case 8: first->fix = 0.5f; break;
        case 9: first->depthTest = 1; break;
        case 10: first->mask = SCE_GXM_COLOR_MASK_A; break;
        case 11: first->blend = 1; break;
        case 12: first->pass = 0; break;
        case 13: pair(box, NULL), sDraws[sDrawCount - 1].blend = 6; break;
        default: break;
        }
        const unsigned firstAt = (unsigned)(first - sDraws);
        Draw *last = add(2, whole);
        if (way != 13) draw_list(want, rounds[0], 0);
        frame_memory_reset();
        fold_flashes();
        CHECK(wholly_unseen(&sDraws[firstAt]) == (way == 0), way == 0 ? "two flashes not joined" : "two flashes joined that must not be");
        CHECK(!wholly_unseen(last) && last->mask == SCE_GXM_COLOR_MASK_ALL, "the last flash left out");
        joined += way == 0, apart[way] += way != 0;
        if (last->fused == FUSED_FLASH) *(support != NULL ? &foldedCut : &foldedWhole) += 1;
        CHECK((last->fused == FUSED_FLASH) == (between && (way == 0 || (way >= 3 && way <= 12)) && (support != NULL ? 1 : box == whole)),
              "a flash folded into a pair that does not hold it, or not folded");
        if (way == 13 || (way >= 5 && way <= 10)) continue; /* draw_list knows no such draw */
        draw_list(got, rounds[1], 1);
        for (int y = 0; y < SIZE; y++)
            for (int x = 0; x < SIZE; x++)
                for (int k = 0; k < 3; k++)
                    CHECK(2 * abs(want[y][x][k] - got[y][x][k]) <= rounds[0][y][x] + rounds[1][y][x], "a pixel off by more than its roundings");
    }
    printf("gxm_flash_test: %u flashes joined, %u folded into a cut pair, %u into a whole one\n", joined, foldedCut, foldedWhole);
    CHECK(joined > LISTS / 4 && foldedCut > LISTS / 20 && foldedWhole > LISTS / 20, "too few cases");
    for (int way = 1; way < WAYS; way++) CHECK(apart[way] > LISTS / 100, "too few cases");
}

/* The colours a list of DATE meshes leaves, as gxm.c draws it: a run's seed over run_box where the alpha has GS bit 7, then each draw where
 * the seed is left. A draw writes its alpha where it passes. */
static void draw_shadows(Target t, int leaveOut)
{
    uint8_t seed[SIZE][SIZE];
    int seeded = 0;
    for (unsigned i = 0; i < sDrawCount; i++) {
        const Draw *d = &sDraws[i];
        if (!d->date) seeded = 0;
        if (leaveOut && wholly_unseen(d)) continue;
        if (d->date && !seeded) {
            uint16_t box[4] = {0, 0, SIZE, SIZE};
            if (leaveOut) {
                uint16_t kept[4] = {0};
                for (unsigned k = i; k < sDrawCount && sDraws[k].date; k++)
                    if (!wholly_unseen(&sDraws[k])) box_union(kept, sDraws[k].box);
                run_box(i, 1, 0, box);
                CHECK(memcmp(box, kept, sizeof box) == 0, "a seed not over the shadows drawn alone");
            }
            for (int y = 0; y < SIZE; y++)
                for (int x = 0; x < SIZE; x++) {
                    const int in = x >= box[0] && y >= box[1] && x < box[2] && y < box[3];
                    const int stained = x >= d->alphaStain[0] && y >= d->alphaStain[1] && x < d->alphaStain[2] && y < d->alphaStain[3];
                    seed[y][x] = in && ((leaveOut && d->alphaKnown && !stained) || t[y][x][3] == 255);
                }
            seeded = 1;
        }
        const float a = d->alphaMin;
        for (int y = d->box[1]; y < d->box[3]; y++)
            for (int x = d->box[0]; x < d->box[2]; x++) {
                if (d->date && !seed[y][x]) continue;
                if (d->date) seed[y][x] = 0;
                for (int k = 0; k < 3; k++) t[y][x][k] = stored((d->blend == 1 ? (float)t[y][x][k] / 255.0f * (1.0f - a) : (float)t[y][x][k] / 255.0f) + 0.6f * a);
                t[y][x][3] = stored(a);
            }
    }
}

static void shadows(void)
{
    unsigned left = 0, kept = 0;
    for (sList = 0; sList < LISTS; sList++) {
        Target want, got;
        for (size_t k = 0; k < sizeof want; k++) ((uint8_t *)want)[k] = (uint8_t)(k % 4 == 3 ? (below(4) ? 255 : 0) : below(256));
        const int known = below(2);
        uint16_t stain[4] = {(uint16_t)below(8), (uint16_t)below(8), 0, 0};
        stain[2] = (uint16_t)(stain[0] + below(8)), stain[3] = (uint16_t)(stain[1] + 1 + below(8));
        for (int y = 0; y < SIZE && known; y++)
            for (int x = 0; x < SIZE; x++)
                if (x < stain[0] || y < stain[1] || x >= stain[2] || y >= stain[3]) want[y][x][3] = 255;
        memcpy(got, want, sizeof got);
        sDrawCount = 1 + below(8);
        for (unsigned i = 0; i < sDrawCount; i++) {
            Draw *d = &sDraws[i];
            memset(d, 0, sizeof *d);
            d->kind = MESH, d->pass = 1, d->date = below(5) != 0, d->blend = (uint8_t)(1 + below(2)), d->mask = SCE_GXM_COLOR_MASK_ALL, d->clip = CLIP_NONE;
            if (below(8) == 0) d->blend = 3;
            d->indices = kCorners, d->indexCount = 6, d->noAlpha = below(2);
            d->alphaMin = d->noAlpha ? 0.0f : below(2) ? 1.0f : 0.4f;
            d->box[0] = (uint16_t)below(10), d->box[1] = (uint16_t)below(10), d->box[2] = (uint16_t)(d->box[0] + 1 + below(6)), d->box[3] = (uint16_t)(d->box[1] + 1 + below(6));
            if (d->blend == 3) d->noAlpha = 0, d->alphaMin = 1.0f;
        }
        for (unsigned i = 0; i < sDrawCount && known; i++) {
            Draw *d = &sDraws[i];
            const Draw *before = i > 0 && sDraws[i - 1].date ? &sDraws[i - 1] : NULL;
            if (d->date) d->alphaKnown = 1, memcpy(d->alphaStain, before != NULL ? before->alphaStain : stain, sizeof stain);
            uint16_t full[4] = {0, 0, SIZE, SIZE};
            gxm_full_after(full, stain, d->alphaMin, NULL, d->box);
        }
        const int readAfter = below(8) == 0; /* as a camera-texture target's alpha */
        AlphaAhead ahead = {0}, beforeRun = {0};
        if (readAfter) ahead.read[2] = ahead.read[3] = SIZE;
        for (unsigned i = sDrawCount; i-- > 0;) {
            Draw *d = &sDraws[i];
            if (ahead.inRun && !d->date) ahead = beforeRun;
            if (ahead.read[2] <= ahead.read[0] || ahead.read[3] <= ahead.read[1]) drop_unseen(d);
            alpha_ahead(&ahead, &beforeRun, d);
        }
        for (unsigned i = 0; i < sDrawCount; i++) left += sDraws[i].date && wholly_unseen(&sDraws[i]), kept += sDraws[i].date && sDraws[i].noAlpha && !wholly_unseen(&sDraws[i]);
        const Draw *end = &sDraws[sDrawCount - 1];
        CHECK(readAfter || !end->noAlpha || wholly_unseen(end), "a last shadow with alpha 0 drawn");
        draw_shadows(want, 0);
        draw_shadows(got, 1);
        for (int y = 0; y < SIZE; y++)
            for (int x = 0; x < SIZE; x++) {
                CHECK(memcmp(want[y][x], got[y][x], 3) == 0, "a colour changed by the shadows left out");
                CHECK(!readAfter || want[y][x][3] == got[y][x][3], "an alpha read later changed by the shadows left out");
            }
    }
    printf("gxm_flash_test: %u shadows left out, %u with alpha 0 kept for the alpha they write\n", left, kept);
    CHECK(left > LISTS / 2 && kept > LISTS / 4, "too few cases");
}

int main(void)
{
    sPassSlot[1] = 0, sTargetW[0] = SIZE, sTargetH[0] = SIZE;
    flashes();
    shadows();
    return 0;
}
