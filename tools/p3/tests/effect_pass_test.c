/* The passes of a material's effect (p4rw_draws_effect_passes and p4rw_packet_material, src/render/p4rw_atomic.c): an atomic on the generic
 * skin pipeline, which draws the base texture alone, gets no dual-texture and no environment pass; every other atomic and a world sector do.
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 -Iinclude -Isrc -Isrc/render tools/p3/tests/effect_pass_test.c src/render/p4rw_atomic.c -o effect_pass_test -lm && ./effect_pass_test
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

#define MATERIAL_EFFECT_OFFSET 28u /* where the effect plugin keeps its record in a material; the plugin's own word says so */

static uint32_t raster[16], texture[32], material[16], effect[40], atomic[48], pipeline[16], camera[2], frame[40];
static P4PktMaterial recorded;

void p4pkt_material(const P4PktMaterial *m) { recorded = *m; }
P4RwSlot *p4rw_slot_find(const P4RwRaster *key) { (void)key; return NULL; }
void *func_004c2fb0(void *dst, const void *src) { (void)src; return dst; }
/* What the rest of the file links against; nothing here runs it. */
const void *p4gl_camera_current(void) { return camera; }
void *func_004912b0(void *a) { return a; }
void *kwlnGetAmbientLight(void) { return NULL; }
void *kwlnGetDirectionalLight(void) { return NULL; }
void *kwlnGetSecondaryLight(void) { return NULL; }

static int fails;

static void make_effect(uint32_t kind)
{
    memset(effect, 0, sizeof effect);
    effect[P4_MATFX_EFFECTS / 4] = kind;
    if (kind == P4_MATFX_ENVMAP) {
        effect[P4_MATFX_SLOT_TYPE / 4] = P4_MATFX_ENVMAP;
        effect[1] = P4_H2G(texture);
        effect[P4_MATFX_ENV_ALPHA / 4] = P4_GS_ALPHA_ADD_FIX;
        effect[P4_MATFX_ENV_FIX / 4] = 0x80u;
    } else {
        effect[P4_MATFX_SLOT_TYPE / 4] = P4_MATFX_DUALTEXTURE;
        effect[0] = P4_H2G(texture);
        effect[1] = 5u; /* source alpha */
        effect[2] = 2u; /* one */
    }
}

static void check(const char *what, uint8_t object, uint32_t pipelineId, uint32_t kind, int wanted)
{
    *(uint8_t *)atomic = object;
    atomic[P4_ATOMIC_PIPELINE / 4] = pipelineId != 0u ? P4_H2G(pipeline) : 0u;
    pipeline[P4_PIPELINE_ID / 4] = pipelineId;
    make_effect(kind);
    p4rw_packet_material(material, p4rw_draws_effect_passes(atomic), atomic);

    const uint32_t passTexture = kind == P4_MATFX_ENVMAP ? recorded.envTexture : recorded.dualTexture;
    if (passTexture != (wanted ? P4_H2G(raster) : 0u)) {
        fprintf(stderr, "effect_pass_test: FAIL %s\n", what);
        fails++;
    }
}

int main(void)
{
    const uintptr_t page = P4_MATFX_PLUGIN_ADDR & ~4095u;
    if (mmap((void *)page, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != (void *)page) {
        perror("effect_pass_test: mmap");
        return 1;
    }
    *(uint32_t *)P4_MATFX_PLUGIN_ADDR = MATERIAL_EFFECT_OFFSET;
    camera[P4_CAMERA_PARENT / 4] = P4_H2G(frame);
    texture[P4_TEXTURE_RASTER / 4] = P4_H2G(raster);
    texture[P4_TEXTURE_SAMPLER / 4] = 0x1102u;
    material[MATERIAL_EFFECT_OFFSET / 4] = P4_H2G(effect);

    check("a generic skin with a dual texture", P4_OBJECT_ATOMIC, 0x11002u, P4_MATFX_DUALUVTRANSFORM, 0);
    check("a generic skin with an environment map", P4_OBJECT_ATOMIC, 0x11002u, P4_MATFX_ENVMAP, 0);
    check("walls of the dual-texture pipeline", P4_OBJECT_ATOMIC, 0x1100eu, P4_MATFX_DUALUVTRANSFORM, 1);
    check("a skin of the effect pipeline", P4_OBJECT_ATOMIC, 0x11013u, P4_MATFX_DUALTEXTURE, 1);
    check("the default pipeline", P4_OBJECT_ATOMIC, 0u, P4_MATFX_DUALTEXTURE, 1);
    check("an environment map on the default pipeline", P4_OBJECT_ATOMIC, 0u, P4_MATFX_ENVMAP, 1);
    check("a world sector", P4_SECTOR_TYPE_ATOMIC, 0x11002u, P4_MATFX_DUALTEXTURE, 1);
    printf("effect_pass_test: 7 cases, %d failed\n", fails);
    return fails != 0;
}
