/* im_sampler_test.c: a sprite's texture wraps the same on the live packet path as on the GL one (p4rw_im.c p4rw_im2d_record and
 * p4rw_im3d_record with no bound sampler, p4rw_state.c p4gl_im_sampler). The field's shadow map repeated over the whole floor when the packet
 * path left out the camera textures' clamp. Links the two files; im_sampler_test.sh builds it. */
#include <stdio.h>
#include <string.h>
#include "p4gl.h"
#include "p4pkt.h"
#include "p4rw_im.h"
#include "p4rw_raster.h"
#include "p4pc/gmem.h"

static P4PktState sSeen;
int p4pkt_active(void) { return 1; }
void p4pkt_draw_im(const P4PktState *state, uint32_t tag, uint32_t primitive, const void *vertices, uint32_t vertexCount, uint32_t vertexSize,
                   const void *indices, uint32_t indexCount, uint32_t indexSize) { sSeen = *state; }
void p4pkt_state_now(P4PktState *state) { memset(state, 0, sizeof *state); state->addressU = state->addressV = 1u; }

static int sFailed;
static void expect(const char *name, uint32_t filter, uint32_t u, uint32_t v)
{
    if (sSeen.filter == filter && sSeen.addressU == u && sSeen.addressV == v) return;
    printf("FAIL %s: filter %u address %u,%u, not %u and %u,%u\n", name, sSeen.filter, sSeen.addressU, sSeen.addressV, filter, u, v);
    sFailed = 1;
}

int main(void)
{
    static P4RwRaster picture, camera;
    static P4Sky2Vertex vertex[3];
    static P4ClipVertex clip[3];
    static P4ClipDrawParams params;
    camera.cType = 5;
    p4gl_render_state_restore(P4GL_RS_TEXTUREFILTER, 2u, ~0u);
    p4gl_render_state_restore(P4GL_RS_TEXTUREADDRESS, 2u, ~0u);
    p4rw_im2d_record(4u, vertex, 3, NULL, 0, P4_H2G(&picture), NULL, 0, 0);
    expect("neither address set on its own", 2u, 2u, 2u);
    p4gl_render_state_restore(P4GL_RS_TEXTUREADDRESSU, 1u, ~0u);
    p4rw_im2d_record(4u, vertex, 3, NULL, 0, P4_H2G(&picture), NULL, 0, 0);
    expect("U set on its own", 2u, 1u, 2u);
    p4rw_im2d_record(4u, vertex, 3, NULL, 0, P4_H2G(&camera), NULL, 0, 0);
    expect("a camera texture, 2D", 2u, 3u, 3u);
    p4rw_im3d_record(4u, clip, 3u, NULL, 0u, 0, &params, P4_H2G(&camera), NULL);
    expect("a camera texture, 3D", 2u, 3u, 3u);
    p4gl_gs_clamp_set(1u);
    p4rw_im3d_record(4u, clip, 3u, NULL, 0u, 0, &params, P4_H2G(&picture), NULL);
    expect("the game's own CLAMP_1", 2u, 3u, 1u);
    p4gl_gs_clamp_clear();
    const uint32_t bound = 1u | 3u << 8 | 2u << 12;
    p4rw_im2d_record(4u, vertex, 3, NULL, 0, P4_H2G(&picture), &bound, 0, 0);
    expect("a bound sampler", 1u, 3u, 2u);
    if (!sFailed) printf("im_sampler_test: ok\n");
    return sFailed;
}
