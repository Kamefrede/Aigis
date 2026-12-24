/* cc -std=gnu11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_hazemesh_test.c -lm -o gxm_hazemesh_test && ./gxm_hazemesh_test
 * hazemesh.h: the light on a mesh's outline; hazejoin.h gxm_haze_ended: a run not worth its meshes. gxm_hazemesh_broken.sh breaks them. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "../../../src/render/gxm/hazejoin.h"
#include "../../../src/render/gxm/hazemesh.h"

int main(void)
{
    /* A square of two triangles, its shared side by two vertices each: lit at that side's ends alone it is lit at its corners. */
    static const float at[] = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0.5f, 0.5f, 0};
    static const uint16_t square[] = {0, 1, 2, 3, 4, 5}, fan[] = {6, 0, 1, 6, 1, 2, 6, 4, 5, 6, 5, 3, 0, 3, 1};
    uint8_t colour[28] = {0};
    GxmHazeMesh m = {.positions = at, .prelit = colour};
    float most[3];
    const float white[4] = {1, 1, 1, 1}, faint[4] = {1, 1, 1, 0.05f};
    /* Bright in the middle, dark at the rim: soft. A triangle of no area gives no edge and takes none away. */
    colour[24] = colour[27] = 255;
    gxm_haze_edges(&m, fan, 5, most);
    assert(most[0] == 0.0f && gxm_haze_edge_soft(most, white));
    colour[4] = 51, colour[7] = 255;
    gxm_haze_edges(&m, fan, 5, most);
    assert(fabsf(most[0] - 0.2f) < 1e-6f && most[1] == 0.0f && !gxm_haze_edge_soft(most, white) && gxm_haze_edge_soft(most, faint));
    colour[7] = 51; /* a faint alpha dims the outline as much as a faint colour */
    gxm_haze_edges(&m, fan, 5, most);
    assert(fabsf(most[0] - 0.04f) < 1e-6f && gxm_haze_edge_soft(most, white));
    colour[7] = 255;
    m.doubled = 1;
    gxm_haze_edges(&m, square, 2, most);
    assert(fabsf(most[0] - 0.4f) < 1e-6f);
    m.lit = 1;
    gxm_haze_edges(&m, square, 2, most);
    assert(most[0] == 1.0f && most[2] == 1.0f);
    /* The texel under the rim: 4 bits, the first in the low half, repeating. */
    static const float uv[] = {0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 1.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f};
    static const uint8_t texels[] = {0x21, 0x22};
    static const float level[16] = {1.0f, 0.03f, 1.0f};
    m = (GxmHazeMesh){.positions = at, .uv = uv, .texels = texels, .width = 2, .height = 2, .level = level};
    gxm_haze_edges(&m, square, 1, most);
    assert(fabsf(most[0] - 0.03f) < 1e-6f && gxm_haze_edge_soft(most, white));

    assert(gxm_haze_ended(0, 1, 0) == GXM_HAZE_TAKEN && gxm_haze_ended(0, 0, 0) == GXM_HAZE_LEFT);
    assert(gxm_haze_ended(2, 1, 1) == GXM_HAZE_TAKEN && gxm_haze_ended(2, 1, 0) == GXM_HAZE_AGAIN && gxm_haze_ended(2, 0, 1) == GXM_HAZE_AGAIN);
    puts("gxm_hazemesh_test: ok");
    return 0;
}
