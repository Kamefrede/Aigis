/* The order of a geometry's draws (p4rw_draw_order, src/render/p4rw_atomic.c): that of its meshes, not of its material list.
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 -Iinclude -Isrc -Isrc/render tools/p3/tests/draw_order_test.c src/render/p4rw_atomic.c -o draw_order_test -lm && ./draw_order_test
 * Exit 0 = passes, 1 = a check failed. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#include "p4gl.h"
#include "p4rw_atomic.h"
#include "p4rw_raster.h"
#include "packet/p4pkt.h"

_Static_assert(sizeof(void *) == 4, "build with -m32: guest addresses are host pointers");

#define MATERIALS 4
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
    printf("draw_order_test: 5 cases, %d failed\n", fails);
    return fails != 0;
}
