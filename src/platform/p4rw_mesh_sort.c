/* The material sort of RenderWare's triangle-list mesh builder (_rpTriListMeshGenerate, bameshop.c in the mirrored P4 library;
 * config/p4rw_fixes.txt calls this in place of its qsort).
 *
 * Retail sorts the build mesh's triangle pointers with the C library's qsort (func_005225f8) and SortPolygons, which follows four
 * guest pointers of each triangle on every comparison to find whether its material is transparent. In the port each of those reads
 * is a guest address translation, and each comparison an indirect call through p4_fn_for_site: about 220 guest instructions a
 * comparison on the Vita, 2.1 M on battle flip 3060, where a clump's geometries are unlocked as it loads. Here each triangle's
 * material, transparency and four indices are read once into a key (the materials do not change during the sort), and a copy of
 * retail's qsort specialised to the keys sorts them with SortPolygons's comparison inline. The qsort's permutation depends only on
 * the comparison's results and the element count, so the triangle pointers come out in the order retail's sort leaves them
 * (tools/p3/tests/rw_mesh_sort_test.c checks it against retail's qsort and SortPolygons). */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/guest.h"

/* Retail 32-bit layouts (decomp/include/rw: world/bamesh.h, inc/rpworld.h, inc/rwcore.h). */
#define TRIANGLE_MATERIAL 8         /* RpBuildMeshTriangle.material, after RwUInt16 vertIndex[3] */
#define TRIANGLE_MAT_INDEX 12
#define TRIANGLE_TEXTURE_INDEX 14
#define TRIANGLE_RASTER_INDEX 16
#define TRIANGLE_PIPELINE_INDEX 18
#define MATERIAL_TEXTURE 0
#define MATERIAL_ALPHA 7            /* RpMaterial.color.alpha */
#define TEXTURE_RASTER 0
#define RASTER_FORMAT 35            /* RwRaster.cFormat: rwRASTERFORMAT >> 8 */

#define TRANSPARENT_BIT 16u

typedef struct {
    uint32_t material;
    uint32_t triangle;
    uint16_t mat_index, texture_index, raster_index, pipeline_index;
    uint32_t transparent;
} TriangleKey;

static uint32_t guest_u32(uint32_t a)
{
    uint32_t v;
    memcpy(&v, P4_G2H(a), sizeof v);
    return v;
}

static uint8_t guest_u8(uint32_t a)
{
    return *(const uint8_t *)P4_G2H(a);
}

/* SortPolygons's transparency: a texture whose raster has an alpha pixel format (1555, 4444, 8888), or a colour that is not opaque */
static uint32_t material_transparent(uint32_t material)
{
    uint32_t texture, format, order = 0;
    if (!material)
        return 0;
    texture = guest_u32(material + MATERIAL_TEXTURE);
    if (texture) {
        format = guest_u8(guest_u32(texture + TEXTURE_RASTER) + RASTER_FORMAT) & 0x0Fu;
        if (format == 0x1u || format == 0x3u || format == 0x5u)
            order |= TRANSPARENT_BIT;
    }
    if (guest_u8(material + MATERIAL_ALPHA) != 0xFFu)
        order |= TRANSPARENT_BIT;
    return order;
}

/* SortPolygons on two keys: transparency, then raster, pipeline, texture and material index; 0 for the same material */
static inline int key_cmp(const TriangleKey *a, const TriangleKey *b)
{
    uint32_t order_a = a->transparent, order_b = b->transparent;
    if (a->material == b->material)
        return 0;
    order_a |= a->raster_index > b->raster_index ? 8u : 0u;
    order_b |= a->raster_index < b->raster_index ? 8u : 0u;
    order_a |= a->pipeline_index > b->pipeline_index ? 4u : 0u;
    order_b |= a->pipeline_index < b->pipeline_index ? 4u : 0u;
    order_a |= a->texture_index > b->texture_index ? 2u : 0u;
    order_b |= a->texture_index < b->texture_index ? 2u : 0u;
    order_a |= a->mat_index > b->mat_index ? 1u : 0u;
    order_b |= a->mat_index < b->mat_index ? 1u : 0u;
    return (int)(order_a - order_b);
}

static inline void key_swap(TriangleKey *a, TriangleKey *b)
{
    const TriangleKey t = *a;
    *a = *b;
    *b = t;
}

static void key_swap_run(TriangleKey *a, TriangleKey *b, ptrdiff_t n)
{
    while (n-- > 0)
        key_swap(a++, b++);
}

static inline TriangleKey *key_med3(TriangleKey *a, TriangleKey *b, TriangleKey *c)
{
    return key_cmp(a, b) < 0
        ? (key_cmp(b, c) < 0 ? b : (key_cmp(a, c) < 0 ? c : a))
        : (key_cmp(b, c) > 0 ? b : (key_cmp(a, c) < 0 ? a : c));
}

static void key_insertion_sort(TriangleKey *a, uint32_t n)
{
    TriangleKey *pm, *pl;
    for (pm = a + 1; pm < a + n; pm++)
        for (pl = pm; pl > a && key_cmp(pl - 1, pl) > 0; pl--)
            key_swap(pl, pl - 1);
}

/* Retail's qsort (func_005225f8, decomp/src/libc_core.c: Bentley and McIlroy's) step for step, counted in keys instead of bytes */
static void key_sort(TriangleKey *a, uint32_t n)
{
    TriangleKey *pa, *pb, *pc, *pd, *pl, *pm, *pn;
    int swapped;
    ptrdiff_t r;
    uint32_t d;

    for (;;) {
        if (n < 7) {
            key_insertion_sort(a, n);
            return;
        }
        pm = a + (n >> 1);
        if (n > 7) {
            pl = a;
            pn = a + (n - 1);
            if (n > 40) {
                d = n >> 3;
                pl = key_med3(pl, pl + d, pl + 2 * d);
                pm = key_med3(pm - d, pm, pm + d);
                pn = key_med3(pn - 2 * d, pn - d, pn);
            }
            pm = key_med3(pl, pm, pn);
        }
        key_swap(a, pm);
        pa = pb = a + 1;
        pc = pd = a + (n - 1);
        swapped = 0;
        for (;;) {
            int c;
            while (pb <= pc && (c = key_cmp(pb, a)) <= 0) {
                if (c == 0) {
                    swapped = 1;
                    key_swap(pa, pb);
                    pa++;
                }
                pb++;
            }
            while (pb <= pc && (c = key_cmp(pc, a)) >= 0) {
                if (c == 0) {
                    swapped = 1;
                    key_swap(pc, pd);
                    pd--;
                }
                pc--;
            }
            if (pb > pc)
                break;
            key_swap(pb, pc);
            swapped = 1;
            pb++;
            pc--;
        }
        if (!swapped) {
            key_insertion_sort(a, n);
            return;
        }
        pn = a + n;
        r = pa - a < pb - pa ? pa - a : pb - pa;
        key_swap_run(a, pb - r, r);
        r = pd - pc < pn - pd - 1 ? pd - pc : pn - pd - 1;
        key_swap_run(pb, pn - r, r);
        r = pb - pa;
        if (r > 1)
            key_sort(a, (uint32_t)r);
        r = pd - pc;
        if (r <= 1)
            return;
        a = pn - r;
        n = (uint32_t)r;
    }
}

/* The keys of the largest mesh so far: a mesh is sorted on the game thread and the buffer is reused, never freed. */
static TriangleKey *keys;
static uint32_t keys_capacity;

/* triangles: the build mesh's array of guest RpBuildMeshTriangle pointers, sorted in place */
void p4_mesh_sort_triangles(uint32_t *triangles, uint32_t count)
{
    uint32_t i;
    if (count > keys_capacity) {
        TriangleKey *grown = realloc(keys, (size_t)count * sizeof *grown);
        if (!grown) {
            fprintf(stderr, "p4rw: out of memory for the sort keys of %u triangles\n", (unsigned)count);
            abort();
        }
        keys = grown;
        keys_capacity = count;
    }
    for (i = 0; i < count; i++) {
        const uint8_t *t = P4_G2H(triangles[i]);
        TriangleKey *k = &keys[i];
        k->triangle = triangles[i];
        memcpy(&k->material, t + TRIANGLE_MATERIAL, sizeof k->material);
        memcpy(&k->mat_index, t + TRIANGLE_MAT_INDEX, sizeof k->mat_index);
        memcpy(&k->texture_index, t + TRIANGLE_TEXTURE_INDEX, sizeof k->texture_index);
        memcpy(&k->raster_index, t + TRIANGLE_RASTER_INDEX, sizeof k->raster_index);
        memcpy(&k->pipeline_index, t + TRIANGLE_PIPELINE_INDEX, sizeof k->pipeline_index);
        k->transparent = i > 0 && k->material == keys[i - 1].material ? keys[i - 1].transparent : material_transparent(k->material);
    }
    key_sort(keys, count);
    for (i = 0; i < count; i++)
        triangles[i] = keys[i].triangle;
}
