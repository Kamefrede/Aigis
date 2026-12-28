/* The order in which a geometry is drawn (src/render/p4rw_atomic.c): its materials in that of its meshes, not of its material list (p4rw_draw_order), and
 * the triangles of a material along the mesh's strip, not in that of RpGeometry.triangles (p4rw_gather_triangles).
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 -Iinclude -Isrc -Isrc/render tools/p3/tests/draw_order_test.c src/render/p4rw_atomic.c -o draw_order_test -lm && ./draw_order_test
 * Exit 0 = passes, 1 = a check failed. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "p4gl.h"
#include "p4rw_atomic.h"
#include "p4rw_raster.h"
#include "packet/p4pkt.h"

_Static_assert(sizeof(void *) == 4, "build with -m32: guest addresses are host pointers");

#define MATERIALS 4
#define VERTICES 8
#define TRIANGLES 5
#define PADDING 8 /* between the header and its first mesh */

/* What the rest of the file links against; nothing here runs it. */
void p4pkt_material(const P4PktMaterial *m) { (void)m; }
P4RwSlot *p4rw_slot_find(const P4RwRaster *key) { (void)key; return NULL; }
void *func_004c2fb0(void *dst, const void *src) { (void)src; return dst; }
const void *p4gl_camera_current(void) { return NULL; }
void *func_004912b0(void *a) { return a; }
void *kwlnGetAmbientLight(void) { return NULL; }
void *kwlnGetDirectionalLight(void) { return NULL; }
void *kwlnGetSecondaryLight(void) { return NULL; }

static uint32_t material[MATERIALS][16], list[MATERIALS], geometry[32], morph[16];
static uint8_t header[P4_MESHHEADER_SIZE + PADDING + MATERIALS * P4_MESH_SIZE] __attribute__((aligned(4)));
static uint16_t strip[2][10];
static int fails;

static void make_meshes(const int *materials, int count)
{
    const uint16_t numMeshes = (uint16_t)count;
    const uint32_t first = PADDING;

    memset(header, 0, sizeof header);
    memcpy(header + P4_MESHHEADER_NUMMESHES, &numMeshes, sizeof numMeshes);
    memcpy(header + P4_MESHHEADER_FIRSTMESH, &first, sizeof first);
    for (int k = 0; k < count; k++) {
        const uint32_t at = list[materials[k]];
        memcpy(header + P4_MESHHEADER_SIZE + PADDING + k * P4_MESH_SIZE + P4_MESH_MATERIAL, &at, sizeof at);
    }
    geometry[P4_GEOM_MESH / 4] = P4_H2G(header);
}

static void check(const char *what, const uint16_t wanted[MATERIALS + 1])
{
    P4GeomView view;
    uint16_t order[MATERIALS + 1];

    p4rw_view_geometry(&view, geometry, morph);
    p4rw_draw_order(&view, order);
    if (memcmp(order, wanted, sizeof order) != 0) {
        fprintf(stderr, "draw_order_test: FAIL %s: %u %u %u %u %u\n", what, order[0], order[1], order[2], order[3], order[4]);
        fails++;
    }
}

static void make_strip(int k, const uint16_t *indices, int count)
{
    uint8_t *mesh = header + P4_MESHHEADER_SIZE + PADDING + k * P4_MESH_SIZE;
    const uint32_t at = P4_H2G(strip[k]), flags = P4_MESHHEADER_TRISTRIP;

    memcpy(strip[k], indices, (size_t)count * sizeof *indices);
    memcpy(mesh + P4_MESH_INDICES, &at, sizeof at);
    memcpy(mesh + P4_MESH_NUMINDICES, &count, sizeof count);
    memcpy(header + P4_MESHHEADER_FLAGS, &flags, sizeof flags);
}

typedef struct { uint16_t v[3], bucket; } Triangle;

static void check_triangles(const char *what, const Triangle wanted[TRIANGLES])
{
    P4GeomView view;
    P4Tri *tris = NULL;

    p4rw_view_geometry(&view, geometry, morph);
    const int32_t n = p4rw_gather_triangles(&view, &tris);
    int wrong = n != TRIANGLES;
    for (int t = 0; t < TRIANGLES && !wrong; t++) {
        wrong = tris[t].bucket != wanted[t].bucket;
        for (int k = 0; k < 3; k++) wrong |= tris[t].idx[k] != wanted[t].v[k];
    }
    if (wrong) {
        fprintf(stderr, "draw_order_test: FAIL %s: %d triangles\n", what, (int)n);
        for (int32_t t = 0; t < n; t++) fprintf(stderr, "  %u %u %u of %u\n", tris[t].idx[0], tris[t].idx[1], tris[t].idx[2], tris[t].bucket);
        fails++;
    }
    free(tris);
}

/* The triangle with its smallest vertex first, which keeps its winding, as one number. */
static uint64_t turned(const uint16_t v[3], uint32_t bucket)
{
    const int k = v[0] < v[1] ? (v[0] < v[2] ? 0 : 2) : (v[1] < v[2] ? 1 : 2);
    return (uint64_t)bucket << 48 | (uint64_t)v[k] << 32 | (uint64_t)v[(k + 1) % 3] << 16 | v[(k + 2) % 3];
}

static int by_value(const void *a, const void *b)
{
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static void check_same_set(const Triangle *a, const Triangle *b)
{
    uint64_t x[TRIANGLES], y[TRIANGLES];

    for (int t = 0; t < TRIANGLES; t++) x[t] = turned(a[t].v, a[t].bucket), y[t] = turned(b[t].v, b[t].bucket);
    qsort(x, TRIANGLES, sizeof *x, by_value);
    qsort(y, TRIANGLES, sizeof *y, by_value);
    if (memcmp(x, y, sizeof x) != 0) {
        fprintf(stderr, "draw_order_test: FAIL the strips hold other triangles than the list\n");
        fails++;
    }
}

static void strips(void)
{
    /* Material 0 is a quad and its copy, joined by repeated indices; material 1 is one triangle, and the first mesh. */
    static const Triangle listed[TRIANGLES] = {{{4, 5, 6}, 0}, {{5, 7, 6}, 0}, {{0, 1, 2}, 0}, {{1, 3, 2}, 0}, {{0, 2, 4}, 1}};
    static const Triangle stripped[TRIANGLES] = {{{0, 1, 2}, 0}, {{1, 3, 2}, 0}, {{4, 5, 6}, 0}, {{5, 7, 6}, 0}, {{0, 2, 4}, 1}};
    static uint16_t triangles[TRIANGLES][4];

    for (int t = 0; t < TRIANGLES; t++) memcpy(triangles[t], &listed[t], sizeof triangles[t]);
    geometry[P4_GEOM_TRIANGLES / 4] = P4_H2G(triangles);
    geometry[P4_GEOM_NUMTRIANGLES / 4] = TRIANGLES;
    geometry[P4_GEOM_NUMVERTICES / 4] = VERTICES;
    list[2] = P4_H2G(material[2]);

    geometry[P4_GEOM_MESH / 4] = 0;
    check_triangles("no mesh header: the list", listed);
    make_meshes((const int[]){1, 0}, 2);
    make_strip(0, (const uint16_t[]){0, 2, 4}, 3);
    make_strip(1, (const uint16_t[]){0, 1, 2, 3, 3, 4, 4, 5, 6, 7}, 10);
    check_triangles("the strips, bucket by bucket", stripped);
    check_same_set(listed, stripped);
    list[1] = P4_H2G(material[3]);
    check_triangles("a mesh of no listed material: the list", listed);
}

int main(void)
{
    if (mmap((void *)(uintptr_t)(P4_MATFX_PLUGIN_ADDR & ~0xfffu), 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE,
             -1, 0) == MAP_FAILED) {
        perror("draw_order_test: mmap");
        return 1;
    }
    for (int i = 0; i < MATERIALS; i++) list[i] = P4_H2G(material[i]);
    geometry[P4_GEOM_MATERIALS / 4] = P4_H2G(list);
    geometry[P4_GEOM_NUMMATERIALS / 4] = MATERIALS;

    check("no mesh header", (const uint16_t[]){0, 1, 2, 3, 4});
    make_meshes((const int[]){0, 1, 2, 3}, 4);
    check("the material list's order", (const uint16_t[]){0, 1, 2, 3, 4});
    make_meshes((const int[]){1, 2, 3, 0}, 4);
    check("a transparent first material, drawn last", (const uint16_t[]){1, 2, 3, 0, 4});
    make_meshes((const int[]){3, 1}, 2);
    check("materials without a mesh", (const uint16_t[]){3, 1, 0, 2, 4});
    list[2] = list[1];
    make_meshes((const int[]){3, 1, 2, 0}, 4);
    check("one material listed twice", (const uint16_t[]){3, 1, 2, 0, 4});
    strips();
    printf("draw_order_test: 9 cases, %d failed\n", fails);
    return fails != 0;
}
