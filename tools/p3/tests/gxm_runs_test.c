/* gxm.c cut_to_cells on lists of sprites of many alphas (gxm_runs_broken.sh builds and runs it): each run is cut at its own dead level, so
 * its cells hold every sample that gives one of its fragments a step of alpha, and are no more than that level's; a run with no cell writes
 * no corner of the strip, and a list drop_unseen thins keeps each run's own cells. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/render/gxm/gxm.c"

uint32_t p4pc_flip_count(void) { return 0; }
uint64_t p4_os_now_ns(void) { return 0; }

#define CHECK(ok, what) do { if (!(ok)) { printf("list %u: %s\n", sList, what); exit(1); } } while (0)
enum { LISTS = 1500, SPRITES = 12, SIZE = 32, ASSET = 5, GRID = 3 };
static unsigned sList;
static uint8_t sPlane[SIZE * SIZE], sTexels[SIZE * SIZE] __attribute__((aligned(16))), sIdentity[256 * 4] __attribute__((aligned(64)));

static unsigned below(unsigned n)
{
    static uint32_t x = 88172645u;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return x % n;
}

/* A blob, faint at its rim, in a texture mostly empty. */
static void texture(void)
{
    const float cx = 10.0f + (float)below(12), cy = 10.0f + (float)below(12), radius = 4.0f + (float)below(6);
    for (int y = 0; y < SIZE; y++)
        for (int x = 0; x < SIZE; x++) {
            const float dx = (float)x - cx, dy = (float)y - cy, left = 1.0f - sqrtf(dx * dx + dy * dy) / radius;
            sPlane[y * SIZE + x] = left <= 0.0f ? 0 : (uint8_t)(left * 254.0f + 1.0f);
        }
    static GxmSupportBand whole[SIZE + 1];
    for (int level = 0; sDeadBands[0] != NULL && level < 256; level++) free(sDeadBands[0]->cuts[level]); /* the last list's texture's */
    free(sDeadBands[0]), free(sAlphaPlane[0]), free(sBands[0].band);
    sDeadBands[0] = NULL;
    sIndexKey[index_home(ASSET)] = ASSET + 1u, sIndexSlot[index_home(ASSET)] = 0;
    sceGxmTextureInitLinear(&sTexture[0], sTexels, SCE_GXM_TEXTURE_FORMAT_P8_ABGR, SIZE, SIZE, 0);
    sAlphaFacts[0] = ALPHA_FACTS_BUILT;
    sAlphaPlane[0] = malloc(sizeof sPlane);
    memcpy(sAlphaPlane[0], sPlane, sizeof sPlane);
    sBandCount[0] = (uint16_t)gxm_alpha_bands(sIdentity, sPlane, 8, SIZE, SIZE, 0, whole, &sBandArea[0]);
    GxmSupportBand *all = malloc(2u * sizeof whole);
    memcpy(all, whole, sizeof whole);
    gxm_band_cuts(all, sBandCount[0], &sBands[0]);
}

static float sample(float u, float v)
{
    const float x = u * SIZE - 0.5f, y = v * SIZE - 0.5f, fx = x - floorf(x), fy = y - floorf(y);
    const int cx = (int)floorf(x) + SIZE, cy = (int)floorf(y) + SIZE;
#define TEXEL(i, j) ((float)sPlane[(cy + (j)) % SIZE * SIZE + (cx + (i)) % SIZE] / 255.0f)
    return (TEXEL(0, 0) * (1 - fx) + TEXEL(1, 0) * fx) * (1 - fy) + (TEXEL(0, 1) * (1 - fx) + TEXEL(1, 1) * fx) * fy;
}

static void check_run(const CellMap *m, float alpha, int anyAlpha)
{
    GxmSupportBand own[SIZE + 1];
    float area;
    const int dead = anyAlpha ? 0 : gxm_dead_alpha(alpha);
    const uint32_t bands = dead == 255 ? 0u : (uint32_t)gxm_alpha_bands(sIdentity, sPlane, 8, SIZE, SIZE, dead, own, &area);
    CHECK(m->bands == bands && (bands == 0 || memcmp(m->cells, own, bands * sizeof *own) == 0), "a run's cells are not those of its own level");
    for (int y = 0; y < SIZE * GRID; y++)
        for (int x = 0; x < SIZE * GRID; x++) {
            const float u = ((float)x + 0.5f) / (SIZE * GRID), v = ((float)y + 0.5f) / (SIZE * GRID), a = sample(u, v) * alpha;
            if (anyAlpha ? a <= 0.0f : gxm_gs_alpha(a) == 0.0f) continue;
            int in = 0;
            for (uint32_t k = 0; k < m->bands; k++) in |= u >= m->cells[k].u0 && u <= m->cells[k].u1 && v >= m->cells[k].v0 && v <= m->cells[k].v1;
            CHECK(in, "a fragment with alpha outside its run's cells");
            in = 0;
            for (uint32_t k = 0; k < m->strips; k++) in |= u >= m->strip[k].u0 && u <= m->strip[k].u1 && v >= m->strip[k].v0 && v <= m->strip[k].v1;
            CHECK(in, "a fragment with alpha outside the strip its run draws");
        }
}

int main(void)
{
    static ImVertex vertices[SPRITES * 4], corners[QUAD_CORNERS];
    static uint16_t indices[SPRITES * 6], seen[SPRITES * 6];
    unsigned runs = 0, empty = 0, mixed = 0, thinned = 0;
    for (int i = 0; i < 256; i++) sIdentity[i * 4 + 3] = (uint8_t)i;
    sPassSlot[0] = 0, sTargetW[0] = WIDTH, sTargetH[0] = HEIGHT;
    for (sList = 0; sList < LISTS; sList++) {
        texture();
        const unsigned count = 1u + below(SPRITES);
        const int anyAlpha = below(5) == 0, flat = below(3) != 0, thin = below(3) == 0;
        float alpha[SPRITES];
        Draw d;
        memset(&d, 0, sizeof d);
        for (unsigned s = 0; s < count; s++) {
            const unsigned kind = below(4);
            const float faint = kind == 0 ? 0.0f : kind == 1 ? (float)below(4) / 255.0f : (float)(1u + below(255)) / 255.0f;
            const float x = (float)below(10) * 0.1f - 0.9f, y = (float)below(10) * 0.1f - 0.1f;
            for (int k = 0; k < 4; k++) {
                const float a = flat || k == 3 ? faint : faint * 0.25f; /* the last vertex, of the second triangle alone, is the strongest */
                vertices[s * 4 + k] = (ImVertex){.pos = {x + (float)(k & 1) * 0.6f, y - (float)(k >> 1) * 0.7f, 0.5f, 1.0f}, .col = {1, 1, 1, a},
                                                 .uv = {(float)(k & 1), (float)(k >> 1)}, .fog = 1.0f};
            }
            static const uint16_t sprite[6] = {0, 1, 2, 2, 1, 3};
            for (int k = 0; k < 6; k++) indices[s * 6 + k] = (uint16_t)(s * 4 + sprite[k]);
            alpha[s] = faint;
        }
        d.kind = IM3D, d.blend = 1, d.mask = SCE_GXM_COLOR_MASK_ALL, d.primitive = SCE_GXM_PRIMITIVE_TRIANGLES, d.cull = SCE_GXM_CULL_NONE;
        d.testMode = ALPHA_TEST_OFF, d.texture = sTexture[0];
        d.vertices = vertices, d.vertexBytes = count * 4u * sizeof *vertices, d.indices = indices, d.indexCount = count * 6u;
        cut_to_cells(&d, ASSET, WIDTH, HEIGHT, anyAlpha);
        CHECK(d.cellRuns == count, "a list of large sprites is not cut, a run a sprite");
        if (thin) {
            unsigned kept = 0;
            for (unsigned s = 0; s < count; s++) {
                if (s + 1 < count && below(2)) continue;
                memcpy(seen + kept * 6u, indices + s * 6u, 6 * sizeof *seen);
                alpha[kept++] = alpha[s];
            }
            d.seen = seen, d.seenCount = kept * 6u;
            keep_seen_runs(&d);
            CHECK(d.cellRuns == kept, "a thinned list has another run than those it keeps");
            thinned += kept < count;
        }
        float least = 2.0f, most = -1.0f;
        for (unsigned g = 0; g < d.cellRuns; g++) {
            check_run(&d.cellMaps[g], alpha[g], anyAlpha);
            runs++, empty += d.cellMaps[g].bands == 0;
            least = gxm_minf(least, alpha[g]), most = gxm_maxf(most, alpha[g]);
        }
        mixed += gxm_dead_alpha(least) != gxm_dead_alpha(most);
        if (!flat) continue;
        CHECK(batches(&d), "flat sprites do not batch");
        const uint32_t own = haze_corners(&d);
        CHECK(own < QUAD_CORNERS, "more corners than a list can have");
        corners[own].fog = 7.0f;
        if (own != 0) corners[own - 1].fog = 7.0f;
        haze_cells(&d, corners);
        CHECK(corners[own].fog == 7.0f && (own == 0 || corners[own - 1].fog == 1.0f), "not as many corners as haze_corners says");
        const ImVertex *at = corners;
        for (unsigned g = 0; g < d.cellRuns; g++)
            for (uint32_t k = 0; d.cellMaps[g].strips != 0 && k < (d.cellMaps[g].strips + 1u) * 4u; k++, at++)
                CHECK(at->col[3] == alpha[g], "a run's cells in another's colour");
    }
    printf("gxm_runs_test: %u runs, %u with no cell; %u lists of several levels, %u thinned\n", runs, empty, mixed, thinned);
    CHECK(empty > LISTS / 4 && mixed > LISTS / 4 && thinned > LISTS / 10, "too few cases");
    return 0;
}
