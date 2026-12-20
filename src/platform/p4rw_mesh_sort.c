/* The material sort of RenderWare's triangle-list mesh builder (_rpTriListMeshGenerate, bameshop.c in the mirrored P4 library;
 * config/p4rw_fixes.txt calls this in place of its qsort).
 *
 * Retail sorts the build mesh's triangle pointers with the C library's qsort (func_005225f8) and SortPolygons, which follows four
 * guest pointers of each triangle on every comparison to find whether its material is transparent. In the port each of those reads
 * is a guest address translation, and each comparison an indirect call through p4_fn_for_site. Here a copy of retail's qsort
 * (p4rw_mesh_qsort.inc) sorts 32-bit words that stand for the triangles, with the comparison inline. The qsort's permutation depends
 * only on the comparison's results and the element count, so the triangle pointers come out in the order retail's sort leaves them
 * (tools/p3/tests/rw_mesh_sort_test.c checks it against retail's qsort and SortPolygons).
 *
 * SortPolygons orders two triangles by transparency, then raster, pipeline, texture and material index, and calls two triangles of
 * the same material equal. When every triangle of a material carries the same indices, as RpGeometryUnlock sets them, that is an
 * order of the materials alone: each triangle's word is its material's rank in that order above its own index, and the comparison is
 * one subtraction. On battle flip 3060, a Persona's model loading, the sort and its caller went from 0.63 M guest instructions to
 * 0.41 M. When two triangles of one material carry different indices, SortPolygons is not an order of materials, and the words are
 * indices into keys read from each triangle, compared field by field. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/guest.h"

/* Retail 32-bit layouts (decomp/include/rw: world/bamesh.h, inc/rpworld.h, inc/rwcore.h). */
#define TRIANGLE_MATERIAL 8         /* RpBuildMeshTriangle.material, after RwUInt16 vertIndex[3] */
#define TRIANGLE_INDICES 12         /* RwUInt16 matIndex, textureIndex, rasterIndex, pipelineIndex */
#define MATERIAL_TEXTURE 0
#define MATERIAL_ALPHA 7            /* RpMaterial.color.alpha */
#define TEXTURE_RASTER 0
#define RASTER_FORMAT 35            /* RwRaster.cFormat: rwRASTERFORMAT >> 8 */

#define TRANSPARENT_BIT 16u

/* a ranked word: the material's rank above the triangle's index */
#define RANK_SHIFT 16
#define RANKED_MAX_TRIANGLES (1u << RANK_SHIFT)

typedef struct {
    uint32_t material;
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

static void read_key(TriangleKey *k, uint32_t triangle)
{
    const uint8_t *t = P4_G2H(triangle);
    memcpy(&k->material, t + TRIANGLE_MATERIAL, sizeof k->material);
    memcpy(&k->mat_index, t + TRIANGLE_INDICES, 4 * sizeof k->mat_index);
}

static uint64_t indices_of(const TriangleKey *k)
{
    uint64_t indices;
    memcpy(&indices, &k->mat_index, sizeof indices);
    return indices;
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

/* Scratch of the largest mesh so far: a mesh is sorted on the game thread and the buffers are reused, never freed.
 * keys: one per material when ranking, one per triangle otherwise; slots: the open-addressed table of materials to keys. */
static uint32_t capacity, slot_count, slot_shift;
static uint32_t *saved, *words, *slots;
static TriangleKey *keys;

#define QSORT_NAME(part) key_##part
#define QSORT_CMP(a, b) key_cmp(&keys[a], &keys[b])
#include "p4rw_mesh_qsort.inc"

#define QSORT_NAME(part) rank_##part
#define QSORT_CMP(a, b) ((int)((a) >> RANK_SHIFT) - (int)((b) >> RANK_SHIFT))
#include "p4rw_mesh_qsort.inc"

static void *grow(void *p, size_t n, size_t size)
{
    void *grown = realloc(p, n * size);
    if (!grown) {
        fprintf(stderr, "p4rw: out of memory for the sort of %u triangles\n", (unsigned)capacity);
        abort();
    }
    return grown;
}

static void reserve(uint32_t count)
{
    if (count <= capacity)
        return;
    capacity = count;
    for (slot_shift = 31; (1u << (32 - slot_shift)) < 2 * capacity; slot_shift--) {
    }
    slot_count = 1u << (32 - slot_shift);
    saved = grow(saved, capacity, sizeof *saved);
    words = grow(words, capacity, sizeof *words);
    keys = grow(keys, capacity, sizeof *keys);
    slots = grow(slots, slot_count, sizeof *slots);
}

static int material_order(const void *pa, const void *pb)
{
    const TriangleKey *a = &keys[*(const uint32_t *)pa], *b = &keys[*(const uint32_t *)pb];
    if (a->transparent != b->transparent)
        return a->transparent < b->transparent ? -1 : 1;
    if (a->raster_index != b->raster_index)
        return a->raster_index < b->raster_index ? -1 : 1;
    if (a->pipeline_index != b->pipeline_index)
        return a->pipeline_index < b->pipeline_index ? -1 : 1;
    if (a->texture_index != b->texture_index)
        return a->texture_index < b->texture_index ? -1 : 1;
    if (a->mat_index != b->mat_index)
        return a->mat_index < b->mat_index ? -1 : 1;
    return 0;
}

/* Fills words with ranked words, or returns 0 when two triangles of one material carry different indices. Materials with the same
 * transparency and indices share a rank, as SortPolygons calls them equal. */
static int rank_triangles(const uint32_t *triangles, uint32_t count)
{
    const uint32_t mask = slot_count - 1;
    uint32_t i, n_materials = 0, rank = 0, last = 0;
    uint32_t *order = slots;

    memset(slots, 0, slot_count * sizeof *slots);
    for (i = 0; i < count; i++) {
        TriangleKey k;
        uint32_t slot;
        read_key(&k, triangles[i]);
        if (n_materials == 0 || k.material != keys[last].material) {
            for (slot = (k.material * 2654435761u) >> slot_shift; slots[slot] != 0 && keys[slots[slot] - 1].material != k.material;
                 slot = (slot + 1) & mask) {
            }
            if (slots[slot] == 0) {
                k.transparent = material_transparent(k.material);
                keys[n_materials++] = k;
                slots[slot] = n_materials;
            }
            last = slots[slot] - 1;
        }
        if (indices_of(&keys[last]) != indices_of(&k))
            return 0;
        words[i] = last;
    }

    /* the table is done with: its first slots order the materials, and saved[m] takes material m's rank */
    for (i = 0; i < n_materials; i++)
        order[i] = i;
    qsort(order, n_materials, sizeof *order, material_order);
    for (i = 0; i < n_materials; i++) {
        if (i > 0 && material_order(&order[i - 1], &order[i]) != 0)
            rank++;
        saved[order[i]] = rank;
    }
    for (i = 0; i < count; i++)
        words[i] = saved[words[i]] << RANK_SHIFT | i;
    return 1;
}

/* triangles: the build mesh's array of guest RpBuildMeshTriangle pointers, sorted in place */
void p4_mesh_sort_triangles(uint32_t *triangles, uint32_t count)
{
    uint32_t i;
    if (count < 2)
        return;
    reserve(count);
    if (count <= RANKED_MAX_TRIANGLES && rank_triangles(triangles, count)) {
        rank_sort(words, count);
        memcpy(saved, triangles, count * sizeof *saved);
        for (i = 0; i < count; i++)
            triangles[i] = saved[words[i] & (RANKED_MAX_TRIANGLES - 1)];
        return;
    }
    for (i = 0; i < count; i++) {
        read_key(&keys[i], triangles[i]);
        keys[i].transparent = i > 0 && keys[i].material == keys[i - 1].material ? keys[i - 1].transparent
                                                                                    : material_transparent(keys[i].material);
        words[i] = i;
    }
    key_sort(words, count);
    memcpy(saved, triangles, count * sizeof *saved);
    for (i = 0; i < count; i++)
        triangles[i] = saved[words[i]];
}
