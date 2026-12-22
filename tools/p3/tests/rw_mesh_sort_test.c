/* The port's RenderWare mesh work against the retail code it replaces, on random inputs:
 *   - p4_mesh_sort_triangles (src/platform/p4rw_mesh_sort.c) against qsort with SortPolygons (bameshop.c): the same permutation of the
 *     triangle pointers, with shared materials, transparent and opaque ones, a NULL material and colliding indices;
 *   - the pass loop of SortPolygonsInTriListMesh (config/p4rw_fixes.txt) against retail's: the same output indices;
 *   - p4_geometry_mesh_plan and p4_geometry_mesh_write (src/platform/p4rw_mesh_sort.c) against RpGeometryUnlock's build mesh, sort and
 *     passes: the same meshes, materials and indices;
 *   - p4_mipmap_k_runs (src/platform/p4rw_mipmap_k.c) against the scan of func_003db360: the same triangles in the same order for every
 *     sector and texture of a pass, sectors visited again for each texture.
 * The qsort is retail's (decomp/src/libc_core.c, func_005225f8), copied. Built 32-bit, so a guest address is the host pointer and the
 * structures below have the retail layout.
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 -Iinclude tools/p3/tests/rw_mesh_sort_test.c src/platform/p4rw_mesh_sort.c src/platform/p4rw_mipmap_k.c -o rw_mesh_sort_test \
 *     && ./rw_mesh_sort_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef int32_t s32;
typedef uint32_t u32;
typedef uint64_t u64;

_Static_assert(sizeof(void *) == 4, "build with -m32: guest addresses are host pointers");

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "rw_mesh_sort_test: FAIL %s (line %d)\n", #c, __LINE__); fails++; } } while (0)

/* ---- retail qsort (decomp/src/libc_core.c) ---- */
static inline void qsort_swap(u8 *left, u8 *right, u32 width, s32 swaptype)
{
    u32 count;
    u64 value64;
    if (swaptype <= 1) {
        count = width >> 3;
        do {
            value64 = *(u64 *)left;
            *(u64 *)left = *(u64 *)right;
            *(u64 *)right = value64;
            left += 8;
            right += 8;
        } while (--count != 0);
    } else {
        while (width-- != 0) {
            u8 value = *left;
            *left++ = *right;
            *right++ = value;
        }
    }
}

static inline u8 *qsort_med3(u8 *a, u8 *b, u8 *c, int (*compare)(const void *, const void *))
{
    return compare(a, b) < 0
        ? (compare(b, c) < 0 ? b : (compare(a, c) < 0 ? c : a))
        : (compare(b, c) > 0 ? b : (compare(a, c) < 0 ? a : c));
}

void func_005225f8(void *base, u32 n, u32 es, int (*compare)(const void *, const void *))
{
    u8 *a;
    u8 *pa, *pb, *pc, *pd, *pl, *pm, *pn;
    s32 swaptype, swapCount;
    s32 d, r;
    a = (u8 *)base;
qsort_loop:
    swaptype = (((u32)(uintptr_t)a & 7) != 0 || (es & 7) != 0) ? 2 : (es == 8 ? 0 : 1);
    swapCount = 0;
    if (n < 7) {
        for (pm = a + es; pm < a + n * es; pm += es)
            for (pl = pm; pl > a && compare(pl - es, pl) > 0; pl -= es)
                qsort_swap(pl, pl - es, es, swaptype);
        return;
    }
    pm = a + (n >> 1) * es;
    if (n > 7) {
        pl = a;
        pn = a + (n - 1) * es;
        if (n > 40) {
            d = (n >> 3) * es;
            pl = qsort_med3(pl, pl + d, pl + 2 * d, compare);
            pm = qsort_med3(pm - d, pm, pm + d, compare);
            pn = qsort_med3(pn - 2 * d, pn - d, pn, compare);
        }
        pm = qsort_med3(pl, pm, pn, compare);
    }
    qsort_swap(a, pm, es, swaptype);
    pa = pb = a + es;
    pc = pd = a + (n - 1) * es;
    for (;;) {
        s32 cmpResult;
        while (pb <= pc && (cmpResult = compare(pb, a)) <= 0) {
            if (cmpResult == 0) {
                swapCount = 1;
                qsort_swap(pa, pb, es, swaptype);
                pa += es;
            }
            pb += es;
        }
        while (pb <= pc && (cmpResult = compare(pc, a)) >= 0) {
            if (cmpResult == 0) {
                swapCount = 1;
                qsort_swap(pc, pd, es, swaptype);
                pd -= es;
            }
            pc -= es;
        }
        if (pb > pc)
            break;
        qsort_swap(pb, pc, es, swaptype);
        swapCount = 1;
        pb += es;
        pc -= es;
    }
    if (swapCount == 0) {
        for (pm = a + es; pm < a + n * es; pm += es)
            for (pl = pm; pl > a && compare(pl - es, pl) > 0; pl -= es)
                qsort_swap(pl, pl - es, es, swaptype);
        return;
    }
    pn = a + n * es;
    r = pa - a < pb - pa ? pa - a : pb - pa;
    if (r > 0)
        qsort_swap(a, pb - r, r, swaptype);
    r = pd - pc < pn - pd - es ? pd - pc : pn - pd - es;
    if (r > 0)
        qsort_swap(pb, pn - r, r, swaptype);
    r = pb - pa;
    if ((u32)r > es)
        func_005225f8(a, r / es, es, compare);
    r = pd - pc;
    if ((u32)r > es) {
        a = pn - r;
        n = r / es;
        goto qsort_loop;
    }
}

/* ---- retail RenderWare structures (32-bit) and SortPolygons (bameshop.c) ---- */
typedef struct { u8 pad[35]; u8 cFormat; u8 rest[16]; } RwRaster;
typedef struct { RwRaster *raster; u8 rest[8]; } RwTexture;
typedef struct { RwTexture *texture; u8 red, green, blue, alpha; void *pipeline; u8 rest[16]; } RpMaterial;
typedef struct {
    u16 vertIndex[3];
    RpMaterial *material;
    u16 matIndex, textureIndex, rasterIndex, pipelineIndex;
} RpBuildMeshTriangle;
_Static_assert(offsetof(RpBuildMeshTriangle, material) == 8 && offsetof(RpBuildMeshTriangle, rasterIndex) == 16 && sizeof(RpBuildMeshTriangle) == 20,
               "RpBuildMeshTriangle layout");
_Static_assert(offsetof(RpMaterial, alpha) == 7 && offsetof(RwRaster, cFormat) == 35, "RpMaterial and RwRaster layouts");

#define RasterHasAlpha(_type) (((_type) == 0x0100) || ((_type) == 0x0300) || ((_type) == 0x0500))

static int SortPolygons(const void *pA, const void *pB)
{
    const RpBuildMeshTriangle *const *mtpA = pA, *const *mtpB = pB;
    RpMaterial *materialA = (*mtpA)->material, *materialB = (*mtpB)->material;
    u32 orderA = 0, orderB = 0;
    if (materialA == materialB)
        return 0;
    if (materialA) {
        if (materialA->texture && RasterHasAlpha(((u32)materialA->texture->raster->cFormat << 8) & 0x0f00))
            orderA |= 16;
        if (materialA->alpha != 0xff)
            orderA |= 16;
    }
    if (materialB) {
        if (materialB->texture && RasterHasAlpha(((u32)materialB->texture->raster->cFormat << 8) & 0x0f00))
            orderB |= 16;
        if (materialB->alpha != 0xff)
            orderB |= 16;
    }
    orderA |= ((*mtpA)->rasterIndex > (*mtpB)->rasterIndex) ? 8 : 0;
    orderB |= ((*mtpA)->rasterIndex < (*mtpB)->rasterIndex) ? 8 : 0;
    orderA |= ((*mtpA)->pipelineIndex > (*mtpB)->pipelineIndex) ? 4 : 0;
    orderB |= ((*mtpA)->pipelineIndex < (*mtpB)->pipelineIndex) ? 4 : 0;
    orderA |= ((*mtpA)->textureIndex > (*mtpB)->textureIndex) ? 2 : 0;
    orderB |= ((*mtpA)->textureIndex < (*mtpB)->textureIndex) ? 2 : 0;
    orderA |= ((*mtpA)->matIndex > (*mtpB)->matIndex) ? 1 : 0;
    orderB |= ((*mtpA)->matIndex < (*mtpB)->matIndex) ? 1 : 0;
    return (int)(orderA - orderB);
}

void p4_mesh_sort_triangles(u32 *triangles, u32 count);

static u32 rnd_state = 12345;
static u32 rnd(u32 n)
{
    rnd_state = rnd_state * 1664525u + 1013904223u;
    return (rnd_state >> 8) % n;
}

#define MAX_TRIS 3000
static RpBuildMeshTriangle tris[MAX_TRIS];
static RpBuildMeshTriangle *retail[MAX_TRIS];
static u32 port[MAX_TRIS];

static void test_sort(void)
{
    static const u8 formats[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x15, 0x92, 0x85};
    RwRaster rasters[6];
    RwTexture textures[6];
    static RpMaterial materials[MAX_TRIS];
    RpBuildMeshTriangle follow[17];
    int trial, i;
    for (trial = 0; trial < 4000; trial++) {
        u32 n = 1 + rnd(trial % 10 == 0 ? MAX_TRIS : 400);
        u32 n_materials = 1 + rnd(16), index_range = 1 + rnd(6);
        if (trial % 10 == 1 || trial % 10 == 2) {
            /* one opaque material per triangle, in raster order or its reverse: the partition swaps nothing and retail's qsort finishes
             * with an insertion sort */
            memset(materials, 0, n * sizeof materials[0]);
            for (i = 0; i < (int)n; i++) {
                materials[i].alpha = 0xff;
                tris[i].material = &materials[i];
                tris[i].matIndex = tris[i].textureIndex = tris[i].pipelineIndex = 0;
                tris[i].rasterIndex = (u16)(trial % 10 == 1 ? i : (int)n - i);
                retail[i] = &tris[i];
                port[i] = (u32)(uintptr_t)&tris[i];
            }
            func_005225f8(retail, n, sizeof retail[0], SortPolygons);
            p4_mesh_sort_triangles(port, n);
            for (i = 0; i < (int)n && port[i] == (u32)(uintptr_t)retail[i]; i++) {
            }
            CHECK(i == (int)n);
            continue;
        }
        memset(materials, 0, 16 * sizeof materials[0]);
        for (i = 0; i < 6; i++) {
            rasters[i].cFormat = formats[rnd(sizeof formats)];
            textures[i].raster = &rasters[i];
        }
        for (i = 0; i < (int)n_materials; i++) {
            materials[i].texture = rnd(4) ? &textures[rnd(6)] : NULL;
            materials[i].alpha = rnd(3) ? 0xff : (u8)rnd(256);
        }
        for (i = 0; i <= (int)n_materials; i++) {
            follow[i].matIndex = (u16)(rnd(2) ? i : rnd(index_range));
            follow[i].textureIndex = (u16)rnd(index_range);
            follow[i].rasterIndex = (u16)rnd(index_range);
            follow[i].pipelineIndex = (u16)rnd(index_range);
        }
        for (i = 0; i < (int)n; i++) {
            u32 m = rnd(n_materials + 1);
            tris[i].material = m == n_materials ? NULL : &materials[m];
            if (trial % 2 == 0) {
                /* indices that follow the material, as RpGeometryUnlock sets them, materials sharing them included */
                tris[i].matIndex = follow[m].matIndex;
                tris[i].textureIndex = follow[m].textureIndex;
                tris[i].rasterIndex = follow[m].rasterIndex;
                tris[i].pipelineIndex = follow[m].pipelineIndex;
            } else {
                /* or not, now and then or for every triangle (the comparator must not assume they do) */
                tris[i].matIndex = (u16)(rnd(2) ? m : rnd(index_range));
                tris[i].textureIndex = (u16)rnd(index_range);
                tris[i].rasterIndex = (u16)rnd(index_range);
                tris[i].pipelineIndex = (u16)rnd(index_range);
                if (trial % 4 == 1) {
                    tris[i].matIndex = follow[m].matIndex;
                    tris[i].textureIndex = follow[m].textureIndex;
                    tris[i].rasterIndex = follow[m].rasterIndex;
                    tris[i].pipelineIndex = (u16)(rnd(50) ? follow[m].pipelineIndex : rnd(index_range));
                }
            }
            retail[i] = &tris[i];
            port[i] = (u32)(uintptr_t)&tris[i];
        }
        func_005225f8(retail, n, sizeof retail[0], SortPolygons);
        p4_mesh_sort_triangles(port, n);
        for (i = 0; i < (int)n && port[i] == (u32)(uintptr_t)retail[i]; i++) {
        }
        CHECK(i == (int)n);
    }
}

/* ---- SortPolygonsInTriListMesh's passes: retail, and the port's (config/p4rw_fixes.txt) ---- */
#define TESTBIT(v) (tags[(v) >> 5] & (1u << ((v) & 31)))
#define SETBIT(v) (tags[(v) >> 5] |= (1u << ((v) & 31)))

static void passes_retail(u16 *indices, u16 *old, u32 numTriangles, u32 *tags, u32 words)
{
    u32 outIndex = 0;
    while (outIndex < numTriangles) {
        u32 inIndex;
        memset(tags, 0, words * 4);
        for (inIndex = 0; inIndex < numTriangles; inIndex++) {
            u16 *t = &old[inIndex * 3];
            if ((t[0] & t[1] & t[2]) != 65535 && !TESTBIT(t[0]) && !TESTBIT(t[1]) && !TESTBIT(t[2])) {
                SETBIT(t[0]);
                SETBIT(t[1]);
                SETBIT(t[2]);
                *indices++ = t[0];
                *indices++ = t[1];
                *indices++ = t[2];
                t[0] = t[1] = t[2] = 65535;
                outIndex++;
            }
        }
    }
}

static void passes_port(u16 *indices, u16 *old, u32 numTriangles, u32 *tags, u32 words)
{
    u32 outIndex = 0, remaining = numTriangles;
    while (outIndex < numTriangles) {
        u32 inIndex, kept = 0;
        memset(tags, 0, words * 4);
        for (inIndex = 0; inIndex < remaining; inIndex++) {
            u16 *t = &old[inIndex * 3];
            if ((t[0] & t[1] & t[2]) == 65535)
                continue;
            if (!TESTBIT(t[0]) && !TESTBIT(t[1]) && !TESTBIT(t[2])) {
                SETBIT(t[0]);
                SETBIT(t[1]);
                SETBIT(t[2]);
                *indices++ = t[0];
                *indices++ = t[1];
                *indices++ = t[2];
                outIndex++;
            } else {
                u16 *keep = &old[kept * 3];
                keep[0] = t[0];
                keep[1] = t[1];
                keep[2] = t[2];
                kept++;
            }
        }
        remaining = kept;
    }
}

static void test_passes(void)
{
    static u16 source[MAX_TRIS * 3], old_a[MAX_TRIS * 3], old_b[MAX_TRIS * 3], out_a[MAX_TRIS * 3], out_b[MAX_TRIS * 3];
    static u32 tags[2048];
    int trial;
    u32 i;
    for (trial = 0; trial < 3000; trial++) {
        u32 n = 1 + rnd(trial % 10 == 0 ? MAX_TRIS : 300), vertices = 3 + rnd(trial % 3 == 0 ? 20 : 2000), max = 0;
        for (i = 0; i < n * 3; i++) {
            /* strips share vertices with their neighbours: many passes */
            source[i] = (u16)(trial % 2 ? (i / 3 + i % 3) % vertices : rnd(vertices));
            max |= source[i];
        }
        memcpy(old_a, source, n * 6);
        memcpy(old_b, source, n * 6);
        passes_retail(out_a, old_a, n, tags, (max + 31) >> 5);
        passes_port(out_b, old_b, n, tags, (max + 31) >> 5);
        CHECK(memcmp(out_a, out_b, n * 6) == 0);
    }
}

/* ---- a geometry's meshes: RpGeometryUnlock's build mesh, sort and passes, and the port's plan ---- */
u32 p4_geometry_mesh_plan(const void *triangles, u32 count, const u32 *materials, u32 material_count);
u32 p4_geometry_mesh_write(u16 *indices, u32 *material_index);

static u16 index_of(void **seen, u16 *count, void *value)
{
    u16 i;
    for (i = 0; i < *count && seen[i] != value; i++) {
    }
    if (i == *count)
        seen[(*count)++] = value;
    return i;
}

static void test_geometry(void)
{
    static const u8 formats[] = {0x01, 0x02, 0x03, 0x05, 0x06, 0x15};
    static u16 geometry[MAX_TRIS * 4], old[MAX_TRIS * 3], expect[MAX_TRIS * 3], got[MAX_TRIS * 3];
    static u32 tags[2049];
    RwRaster rasters[6];
    RwTexture textures[8];
    RpMaterial materials[64];
    u32 list[64];
    int trial;
    u32 i, k;
    memset(rasters, 0, sizeof rasters);
    memset(textures, 0, sizeof textures);
    for (trial = 0; trial < 6000; trial++) {
        u32 n = 1 + rnd(trial % 10 == 0 ? MAX_TRIS : 400), n_materials = 1 + rnd(trial % 5 == 0 ? 64 : 9);
        u32 vertices = 3 + rnd(trial % 3 == 0 ? 30 : 2000), meshes, first = 0;
        void *seen_textures[64], *seen_rasters[64], *seen_pipelines[64];
        u16 n_textures = 0, n_rasters = 0, n_pipelines = 0;
        for (i = 0; i < 6; i++)
            rasters[i].cFormat = formats[rnd(sizeof formats)];
        for (i = 0; i < 8; i++)
            textures[i].raster = rnd(8) ? &rasters[rnd(6)] : &rasters[0];
        for (i = 0; i < n_materials; i++) {
            memset(&materials[i], 0, sizeof materials[i]);
            materials[i].texture = rnd(4) ? &textures[rnd(8)] : NULL;
            materials[i].alpha = rnd(3) ? 0xff : (u8)rnd(256);
            materials[i].pipeline = rnd(3) ? NULL : &rasters[rnd(3)];
            list[i] = (u32)(uintptr_t)&materials[i];
        }
        for (i = 0; i < n; i++) {
            RpMaterial *m;
            for (k = 0; k < 3; k++) {
                u32 v = trial % 4 == 0 ? rnd(vertices) : trial % 4 == 1 ? (i + k) % vertices : trial % 4 == 2 ? i / 2 + k : k ? (i + k) % vertices : 0;
                geometry[i * 4 + k] = (u16)v;       /* any, a strip, quads, a fan */
            }
            geometry[i * 4 + 3] = (u16)(trial % 2 ? rnd(n_materials) : i * n_materials / n);
            m = &materials[geometry[i * 4 + 3]];
            tris[i].material = m;
            memcpy(&tris[i], &geometry[i * 4], 6);
            tris[i].matIndex = geometry[i * 4 + 3];
            tris[i].textureIndex = index_of(seen_textures, &n_textures, m->texture);
            tris[i].rasterIndex = index_of(seen_rasters, &n_rasters, m->texture ? m->texture->raster : NULL);
            tris[i].pipelineIndex = index_of(seen_pipelines, &n_pipelines, m->pipeline);
            retail[i] = &tris[i];
        }
        func_005225f8(retail, n, sizeof retail[0], SortPolygons);
        meshes = p4_geometry_mesh_plan(geometry, n, list, n_materials);
        CHECK(meshes > 0);
        for (k = 0; k < meshes; k++) {
            u32 material = 0, run = 0, count = p4_geometry_mesh_write(got, &material);
            for (; first + run < n && retail[first + run]->material == retail[first]->material; run++)
                memcpy(&old[run * 3], retail[first + run], 6);
            passes_retail(expect, old, run, tags, 2049);
            CHECK(count == run * 3 && list[material] == (u32)(uintptr_t)retail[first]->material);
            CHECK(memcmp(expect, got, run * 6) == 0);
            first += run;
        }
        CHECK(first == n);
    }
    list[1] = list[0];
    geometry[3] = 0;
    geometry[7] = 1;
    CHECK(p4_geometry_mesh_plan(geometry, 2, list, 2) == 0);      /* a material listed twice: the build mesh's */
}

/* ---- the mipmap K scan of func_003db360 and the port's lists ---- */
void p4_mipmap_k_begin(void);
void p4_mipmap_k_end(void);
const u16 *p4_mipmap_k_runs(const u8 *sector, const u32 *materials, u32 texture, u32 *count);

#define SECTORS 24
static u8 sectors[SECTORS][0x90];
static u16 sector_tris[SECTORS][MAX_TRIS * 4];
static u32 world_materials[40];
static u32 material_texture[40];

static void test_mipmap_k(void)
{
    static u16 expect[MAX_TRIS];
    u32 textures[30];
    int trial, s, t;
    u32 i;
    CHECK(p4_mipmap_k_runs(sectors[0], world_materials, 0, &i) == NULL);   /* outside a pass the caller scans */
    for (trial = 0; trial < 60; trial++) {
        u32 n_textures = 1 + rnd(30), n_materials = 1 + rnd(40), n_sectors = 1 + rnd(SECTORS);
        for (t = 0; t < (int)n_textures; t++)
            textures[t] = 0x100000u + (u32)t * 0x40u + rnd(4) * 0x1000u;
        for (i = 0; i < n_materials; i++) {
            material_texture[i] = rnd(5) ? textures[rnd(n_textures)] : 0x7000u;    /* some materials have a texture the pass does not visit */
            world_materials[i] = (u32)(uintptr_t)&material_texture[i];
        }
        for (s = 0; s < (int)n_sectors; s++) {
            u32 count = rnd(trial % 7 == 0 ? MAX_TRIS : 200), run = 0, m = 0;
            u32 address = (u32)(uintptr_t)sector_tris[s];
            *(u16 *)(sectors[s] + 0x84) = (u16)count;
            memcpy(sectors[s] + 4, &address, 4);
            for (i = 0; i < count; i++) {
                if (run == 0) {            /* runs of one material, as a sector's triangles mostly come */
                    m = rnd(n_materials);
                    run = 1 + rnd(12);
                }
                run--;
                sector_tris[s][i * 4 + 3] = (u16)(rnd(8) ? m : rnd(n_materials));
            }
        }
        p4_mipmap_k_begin();
        for (t = 0; t < (int)n_textures; t++) {
            for (s = 0; s < (int)n_sectors; s++) {
                u32 count = *(u16 *)(sectors[s] + 0x84), n = 0, runs, run, k = 0;
                const u16 *list;
                for (i = 0; i < count; i++)
                    if (*(u32 *)(uintptr_t)world_materials[sector_tris[s][i * 4 + 3]] == textures[t])
                        expect[n++] = (u16)i;
                list = p4_mipmap_k_runs(sectors[s], world_materials, textures[t], &runs);
                CHECK(list != NULL);
                if (list == NULL)
                    continue;
                for (run = 0; run < runs; run++)
                    for (i = list[2 * run]; i < list[2 * run + 1]; i++, k++)
                        CHECK(k < n && expect[k] == i);
                CHECK(k == n);
            }
        }
        p4_mipmap_k_end();
    }
}

int main(void)
{
    test_sort();
    test_passes();
    test_geometry();
    test_mipmap_k();
    if (fails) {
        fprintf(stderr, "rw_mesh_sort_test: %d failures\n", fails);
        return 1;
    }
    printf("rw_mesh_sort_test: ok\n");
    return 0;
}
