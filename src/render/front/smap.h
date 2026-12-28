/* The minimap's pictures among the rasters the game draws (draw_packet.c, p4gl_im2d.c). */
#ifndef P3_FRONT_SMAP_H
#define P3_FRONT_SMAP_H

#include <stdint.h>
#include <string.h>
#include "p4pc/gmem.h"

#define P4_SMAP_TEXTURES 0x0095C0E0u /* gSmapTexture[9], a dungeon map's cell tiles (y_misc.c, smap/smap0..8.tmx) */
#define P4_TASK_RUNNING 0x007CE07Cu  /* kwlnTask.c's running tasks: name at 0, work at 0x3c, next at 0x40 */

static inline int smap_holds(uint32_t textures, uint32_t raster)
{
    for (uint32_t i = 0; i < 9; i++) {
        const uint32_t texture = *(const uint32_t *)P4_G2H(textures + 4u * i);

        if (texture != 0u && *(const uint32_t *)P4_G2H(texture) == raster) return 1; /* RwTexture.raster */
    }
    return 0;
}

/* A cell tile, or a room's floor picture (smap/sNNN_NNN.tmx), which only the map's own task holds: YSmapDrawWork.texture[9]. */
static inline int smap_raster(uint32_t raster)
{
    if (smap_holds(P4_SMAP_TEXTURES, raster)) return 1;
    for (uint32_t task = *(const uint32_t *)P4_G2H(P4_TASK_RUNNING); task != 0u; task = *(const uint32_t *)P4_G2H(task + 0x40u)) {
        if (strcmp((const char *)P4_G2H(task), "y_smap draw proc") != 0) continue;
        const uint32_t work = *(const uint32_t *)P4_G2H(task + 0x3cu);

        return work != 0u && smap_holds(work + 0x28u, raster);
    }
    return 0;
}

#endif
