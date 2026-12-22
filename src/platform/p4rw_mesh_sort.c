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
#define MATERIAL_PIPELINE 8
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

/* The meshes of a geometry's triangles, one per material, built from the triangles themselves (RpGeometryUnlock, config/p4rw_fixes.txt).
 *
 * Retail copies every triangle into a build mesh, sorts pointers to the copies, writes the sorted indices into the mesh and has
 * SortPolygonsInTriListMesh reorder them again, about 550 guest instructions a triangle: 3.5 M on the flip an effect model of Nyx's
 * fight loads (flips 2842, 3900 and 5036). Here the materials are ranked once, the ranked words take the same qsort, and
 * SortPolygonsInTriListMesh's passes are worked out in one walk: the triangles come out in retail's order
 * (tools/p3/tests/rw_mesh_sort_test.c).
 *
 * Each of its passes takes, in order, the triangles that share no vertex with one taken before in the pass. A triangle is therefore
 * taken in the first pass that none of the triangles before it at its three vertices was taken in, which a word of passes per vertex
 * answers. */
#define PASS_LIMIT 32

typedef struct {
    uint16_t vertex[3];
    uint16_t material;
} GeometryTriangle;

static struct {
    const GeometryTriangle *triangles;
    uint32_t first, count;
} plan;
static uint32_t vertex_capacity, pass_capacity;
static uint32_t *vertex_passes;     /* the passes taken at each vertex, all 0 between two meshes */
static uint8_t *passes;

static void reserve_plan(uint32_t triangles, uint32_t vertices)
{
    if (vertices > vertex_capacity) {
        vertex_passes = grow(vertex_passes, vertices, sizeof *vertex_passes);
        memset(vertex_passes + vertex_capacity, 0, (vertices - vertex_capacity) * sizeof *vertex_passes);
        vertex_capacity = vertices;
    }
    if (triangles > pass_capacity) {
        passes = grow(passes, triangles, sizeof *passes);
        pass_capacity = triangles;
    }
}

static uint16_t first_seen(uint32_t *seen, uint32_t *count, uint32_t value)
{
    uint32_t i;
    for (i = 0; i < *count && seen[i] != value; i++) {
    }
    if (i == *count)
        seen[(*count)++] = value;
    return (uint16_t)i;
}

/* Orders the triangles by material as p4_mesh_sort_triangles does. Returns the number of meshes, or 0 for a geometry the build mesh
 * must handle: a material listed twice, or more triangles or materials than the words hold. */
uint32_t p4_geometry_mesh_plan(const void *triangles, uint32_t count, const uint32_t *materials, uint32_t material_count)
{
    enum { MATERIALS = 64 };
    uint32_t textures[MATERIALS], rasters[MATERIALS], pipelines[MATERIALS], order[MATERIALS];
    uint32_t n_textures = 0, n_rasters = 0, n_pipelines = 0, n_used = 0, i, j;
    uint32_t rank[MATERIALS];
    uint8_t used[MATERIALS] = {0};
    const GeometryTriangle *t = triangles;
    uint32_t vertices = 0;

    if (count == 0 || count > RANKED_MAX_TRIANGLES || material_count > MATERIALS)
        return 0;
    reserve(count > MATERIALS ? count : MATERIALS);
    for (i = 0; i < count; i++) {
        const uint32_t m = t[i].material;
        uint32_t material, texture;
        vertices |= t[i].vertex[0] | t[i].vertex[1] | t[i].vertex[2];
        if (m >= material_count)
            return 0;
        if (used[m])
            continue;
        used[m] = 1;
        material = materials[m];
        for (j = 0; j < n_used; j++) {
            if (keys[order[j]].material == material)
                return 0;
        }
        texture = guest_u32(material + MATERIAL_TEXTURE);
        keys[m].material = material;
        keys[m].mat_index = (uint16_t)m;
        keys[m].texture_index = first_seen(textures, &n_textures, texture);
        keys[m].raster_index = first_seen(rasters, &n_rasters, texture ? guest_u32(texture + TEXTURE_RASTER) : 0);
        keys[m].pipeline_index = first_seen(pipelines, &n_pipelines, guest_u32(material + MATERIAL_PIPELINE));
        keys[m].transparent = material_transparent(material);
        order[n_used++] = m;
    }
    qsort(order, n_used, sizeof *order, material_order);
    for (i = 0; i < n_used; i++)
        rank[order[i]] = i << RANK_SHIFT;
    for (i = 0; i < count; i++)
        words[i] = rank[t[i].material] | i;
    rank_sort(words, count);
    reserve_plan(count, vertices + 1);
    plan.triangles = t;
    plan.first = 0;
    plan.count = count;
    return n_used;
}

/* a mesh with a vertex of more than PASS_LIMIT triangles (a fan): retail's passes over the triangles left */
static void write_in_passes(uint32_t *left, uint32_t count, uint16_t *indices)
{
    const GeometryTriangle *t = plan.triangles;
    uint32_t pass, i, kept;
    for (pass = 1; count > 0; pass++, count = kept) {
        kept = 0;
        for (i = 0; i < count; i++) {
            const uint16_t *v = t[left[i] & (RANKED_MAX_TRIANGLES - 1)].vertex;
            if (vertex_passes[v[0]] == pass || vertex_passes[v[1]] == pass || vertex_passes[v[2]] == pass) {
                left[kept++] = left[i];
                continue;
            }
            vertex_passes[v[0]] = vertex_passes[v[1]] = vertex_passes[v[2]] = pass;
            memcpy(indices, v, 3 * sizeof *v);
            indices += 3;
        }
    }
}

/* Writes the next mesh's indices, in the plan's order, and returns their number and the mesh's index in the material list. */
uint32_t p4_geometry_mesh_write(uint16_t *indices, uint32_t *material_index)
{
    const GeometryTriangle *t = plan.triangles;
    uint32_t *run = words + plan.first;
    const uint32_t material_rank = run[0] >> RANK_SHIFT;
    uint32_t start[PASS_LIMIT] = {0};
    uint32_t n, i, next = 0, overflow = 0;

    *material_index = t[run[0] & (RANKED_MAX_TRIANGLES - 1)].material;
    for (n = 0; plan.first + n < plan.count && run[n] >> RANK_SHIFT == material_rank; n++) {
        const uint16_t *v = t[run[n] & (RANKED_MAX_TRIANGLES - 1)].vertex;
        const uint32_t open = ~(vertex_passes[v[0]] | vertex_passes[v[1]] | vertex_passes[v[2]]);
        const uint32_t bit = open & (0u - open);
        const uint32_t pass = open ? (uint32_t)__builtin_ctz(open) : 0;
        overflow |= open == 0;
        vertex_passes[v[0]] |= bit;
        vertex_passes[v[1]] |= bit;
        vertex_passes[v[2]] |= bit;
        passes[n] = (uint8_t)pass;
        start[pass]++;
    }
    plan.first += n;
    for (i = 0; i < n; i++) {
        const uint16_t *v = t[run[i] & (RANKED_MAX_TRIANGLES - 1)].vertex;
        vertex_passes[v[0]] = vertex_passes[v[1]] = vertex_passes[v[2]] = 0;
    }
    if (overflow) {
        write_in_passes(run, n, indices);
        for (i = 0; i < 3 * n; i++)
            vertex_passes[indices[i]] = 0;
        return 3 * n;
    }
    for (i = 0; i < PASS_LIMIT; i++) {
        const uint32_t in_pass = start[i];
        start[i] = next;
        next += in_pass;
    }
    for (i = 0; i < n; i++)
        memcpy(indices + 3 * start[passes[i]]++, t[run[i] & (RANKED_MAX_TRIANGLES - 1)].vertex, 3 * sizeof *indices);
    return 3 * n;
}
