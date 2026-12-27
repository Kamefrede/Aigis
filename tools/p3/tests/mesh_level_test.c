/* The mip level a mesh is drawn with (p4rw_mesh_raster, src/render/p4rw_atomic.c): the last one where the GS's rule, log2(depth) + K, is nearer to it than
 * to the first at the camera's near plane; the texture's own raster otherwise.
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 -Iinclude -Isrc -Isrc/render tools/p3/tests/mesh_level_test.c src/render/p4rw_atomic.c -o mesh_level_test -lm && ./mesh_level_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdio.h>
#include <string.h>

#include "p4gl.h"
#include "p4rw_atomic.h"
#include "p4rw_raster.h"

_Static_assert(sizeof(void *) == 4, "build with -m32: guest addresses are host pointers");

static uint32_t first[16], last[16];
static uint32_t texture[32], camera[40];
static P4RwSlot slot;

P4RwSlot *p4rw_slot_find(const P4RwRaster *key) { return key == slot.key ? &slot : NULL; }
const void *p4gl_camera_current(void) { return camera; }
/* What the rest of the file links against; nothing here runs it. */
void p4pkt_material(const void *material) { (void)material; }
void *func_004912b0(void *atomic) { return atomic; }
void *func_004c2fb0(void *dst, const void *src) { (void)src; return dst; }
void *kwlnGetAmbientLight(void) { return NULL; }
void *kwlnGetDirectionalLight(void) { return NULL; }
void *kwlnGetSecondaryLight(void) { return NULL; }

static int fails;

static void check(const char *what, uint32_t filter, int projection, float nearPlane, float k, int levels, const uint32_t *want)
{
    texture[P4_TEXTURE_RASTER / 4] = P4_H2G(first);
    texture[P4_TEXTURE_SAMPLER / 4] = 0x1100u | filter;
    memcpy(&camera[P4_CAMERA_PROJECTION / 4], &projection, 4);
    memcpy(&camera[P4_CAMERA_NEAR / 4], &nearPlane, 4);
    slot.key = (P4RwRaster *)first;
    slot.mipK = (int16_t)(k * 16.0f);
    slot.lastLevelNumber = (uint8_t)levels;
    slot.lastLevel = levels != 0 ? P4_H2G(last) : 0u;
    if (p4rw_mesh_raster(texture) != P4_H2G(want)) {
        fprintf(stderr, "mesh_level_test: FAIL %s\n", what);
        fails++;
    }
}

/* A room that is a world: the file's K is -4, then the game sets the room's own (values of the original's memory). */
static void check_room(const char *what, float k, int levels, const uint32_t *want)
{
    check(what, 6, P4_CAMERA_PERSPECTIVE, 100.0f, -4.0f, levels, last);
    if (p4rw_texture_set_mip_k(texture, k) != texture || p4rw_mesh_raster(texture) != P4_H2G(want)) {
        fprintf(stderr, "mesh_level_test: FAIL %s, K %g\n", what, k);
        fails++;
    }
}

int main(void)
{
    check_room("4 levels in the arena f232_006", -58.0f, 4, first);
    check_room("5 levels in the arena f236_001", -11.5625f, 5, first);
    check_room("a room that keeps K", -4.0f, 5, last);
    check("the classroom's windows", 6, P4_CAMERA_PERSPECTIVE, 100.0f, -4.0f, 3, last);
    check("the most levels", 6, P4_CAMERA_PERSPECTIVE, 100.0f, -4.0f, 5, last);
    check("no levels", 6, P4_CAMERA_PERSPECTIVE, 100.0f, -4.0f, 0, first);
    check("a filter that reads the first level alone", 2, P4_CAMERA_PERSPECTIVE, 100.0f, -4.0f, 3, first);
    check("a parallel camera", 6, 2, 100.0f, -4.0f, 3, first);
    check("a camera that goes close", 6, P4_CAMERA_PERSPECTIVE, 10.0f, -4.0f, 3, first);
    check("a K that keeps the first level", 6, P4_CAMERA_PERSPECTIVE, 100.0f, -8.0f, 3, first);
    if (p4rw_mesh_raster(NULL) != 0u) {
        fprintf(stderr, "mesh_level_test: FAIL no texture\n");
        fails++;
    }
    printf("mesh_level_test: 11 cases, %d failed\n", fails);
    return fails != 0;
}
