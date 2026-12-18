/* The triangles of a world sector by texture, for the mipmap K pass of a world (overrides/004bcbf0.c, and func_003db360 of the
 * mirrored P4 library through config/p4rw_fixes.txt).
 *
 * The pass runs once per texture of the dictionary and, for each, visits every world sector and tests every triangle's material
 * for that texture: 320,000 tests for about 4,000 matches on the flip a battle starts, 2.7 M guest instructions on the Vita. During
 * one pass (p4_mipmap_k_begin to p4_mipmap_k_end) the first visit of a sector splits its triangles into runs of consecutive
 * triangles whose materials have the same texture, and sorts the runs by texture, then by position. A later visit gets the runs of
 * its texture in triangle order: the triangles the scan would have found, in the order it finds them. The pass writes only its job
 * record and the textures' K values, never a sector, a material or a material's texture, so the runs stay true for the pass. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/guest.h"

/* Retail 32-bit layouts: RpWorldSector (decomp/include/rw/inc/rpworld.h) triangles at +4 (8 bytes each: three vertex indices and
 * the material index), the triangle count at +0x84; RpMaterial's texture at +0. */
#define SECTOR_TRIANGLES 0x4
#define SECTOR_COUNT 0x84
#define TRIANGLE_MATERIAL 3

typedef struct {
    uint32_t texture;
    uint16_t start, end;            /* triangles [start, end) */
} Run;

typedef struct {
    const uint8_t *sector;
    uint32_t first, count;          /* the sector's runs */
} Sector;

static int active;
static Run *runs;
static uint32_t n_runs, cap_runs;
static Sector *sectors;
static uint32_t n_sectors, cap_sectors;
static int32_t *slots;              /* open addressing, sector index + 1 (0 = empty), at most half full */
static uint32_t cap_slots;
static uint16_t *found;             /* the runs a lookup returns, as start, end pairs */
static uint32_t cap_found;

static void *grow(void *p, uint32_t *cap, uint32_t need, size_t size)
{
    uint32_t n = *cap ? *cap : 256;
    while (n < need)
        n *= 2;
    if (n == *cap)
        return p;
    p = realloc(p, (size_t)n * size);
    if (!p) {
        fprintf(stderr, "p4rw: out of memory for the mipmap K runs (%u)\n", (unsigned)n);
        abort();
    }
    *cap = n;
    return p;
}

static uint32_t slot_of(const uint8_t *sector)
{
    return (uint32_t)(((uint64_t)(uintptr_t)sector * 0x9E3779B97F4A7C15ull) >> 40) & (cap_slots - 1);
}

static void slots_put(uint32_t k)
{
    uint32_t i = slot_of(sectors[k].sector);
    while (slots[i])
        i = (i + 1) & (cap_slots - 1);
    slots[i] = (int32_t)k + 1;
}

static int run_cmp(const void *pa, const void *pb)
{
    const Run *a = pa, *b = pb;
    if (a->texture != b->texture)
        return a->texture < b->texture ? -1 : 1;
    return a->start < b->start ? -1 : a->start > b->start;
}

static uint32_t material_texture(const uint32_t *materials, const uint16_t *triangle)
{
    uint32_t texture;
    memcpy(&texture, P4_G2H(materials[triangle[TRIANGLE_MATERIAL]]), sizeof texture);
    return texture;
}

static const Sector *sector_runs(const uint8_t *sector, const uint32_t *materials)
{
    uint32_t i, count, address, first = n_runs;
    const uint16_t *triangles;
    Sector *s;

    for (i = slot_of(sector); cap_slots && slots[i]; i = (i + 1) & (cap_slots - 1))
        if (sectors[slots[i] - 1].sector == sector)
            return &sectors[slots[i] - 1];
    if ((n_sectors + 1) * 2 > cap_slots) {
        uint32_t k;
        free(slots);
        cap_slots = cap_slots ? cap_slots * 2 : 1024;
        slots = calloc(cap_slots, sizeof *slots);
        if (!slots) {
            fprintf(stderr, "p4rw: out of memory for the mipmap K sectors\n");
            abort();
        }
        for (k = 0; k < n_sectors; k++)
            slots_put(k);
    }
    count = *(const uint16_t *)(sector + SECTOR_COUNT);
    memcpy(&address, sector + SECTOR_TRIANGLES, sizeof address);
    triangles = count ? P4_G2H(address) : NULL;
    for (i = 0; i < count; i++) {
        const uint32_t texture = material_texture(materials, triangles + i * 4);
        if (n_runs > first && runs[n_runs - 1].texture == texture) {
            runs[n_runs - 1].end = (uint16_t)(i + 1);
            continue;
        }
        runs = grow(runs, &cap_runs, n_runs + 1, sizeof *runs);
        runs[n_runs].texture = texture;
        runs[n_runs].start = (uint16_t)i;
        runs[n_runs].end = (uint16_t)(i + 1);
        n_runs++;
    }
    qsort(runs + first, n_runs - first, sizeof *runs, run_cmp);
    sectors = grow(sectors, &cap_sectors, n_sectors + 1, sizeof *sectors);
    s = &sectors[n_sectors];
    s->sector = sector;
    s->first = first;
    s->count = n_runs - first;
    slots_put(n_sectors++);
    return s;
}

void p4_mipmap_k_begin(void)
{
    active = 1;
    n_runs = 0;
    n_sectors = 0;
    if (slots)
        memset(slots, 0, (size_t)cap_slots * sizeof *slots);
}

void p4_mipmap_k_end(void)
{
    active = 0;
}

/* The runs of triangles of `sector` whose material's texture is `texture`, as start, end pairs in triangle order, and their number
 * in *count; NULL outside a pass (the caller scans). `materials` is the world's material array, the one the scan indexes. */
const uint16_t *p4_mipmap_k_runs(const uint8_t *sector, const uint32_t *materials, uint32_t texture, uint32_t *count)
{
    const Sector *s;
    const Run *r;
    uint32_t lo, hi, n;

    if (!active)
        return NULL;
    s = sector_runs(sector, materials);
    r = runs + s->first;
    lo = 0;
    hi = s->count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (r[mid].texture < texture)
            lo = mid + 1;
        else
            hi = mid;
    }
    for (n = 0; lo + n < s->count && r[lo + n].texture == texture; n++) {
    }
    found = grow(found, &cap_found, 2 * n + 2, sizeof *found);     /* never NULL: NULL means outside a pass */
    for (hi = 0; hi < n; hi++) {
        found[2 * hi] = r[lo + hi].start;
        found[2 * hi + 1] = r[lo + hi].end;
    }
    *count = n;
    return found;
}
