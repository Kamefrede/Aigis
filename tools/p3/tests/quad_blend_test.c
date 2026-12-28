/* quad_blend_test: whether the fade over a person's shadow map blends, by the last mesh drawn into it, and the colour that leaves there. The
 * numbers are those of GS dumps of the original: the material alpha of the last mesh, PRIM.ABE of the fade, FOGCOL and the fog byte.
 *   cc -std=c11 -O2 tools/p3/tests/quad_blend_test.c -o /tmp/t && /tmp/t */
#include <stdio.h>

#include "../../../src/render/p4gl_quadblend.h"

static int failures;

static void check(const char *room, unsigned lastAlpha, unsigned prim, unsigned fogColour, unsigned fogByte, int tinted)
{
    const int blends = p4gl_quad_blends(0, p4gl_mesh_leaves_blend(lastAlpha, 0));
    const unsigned silhouette = fogColour * (255u - fogByte) / 255u; /* black material, fogged */
    const unsigned faded = blends ? silhouette * 64u / 128u : 0u;    /* under the black fade, half way down its slope */
    if (blends != (int)(prim >> 6 & 1u) || (faded != 0u) != tinted) {
        printf("%s: blends %d, PRIM %x, colour %u\n", room, blends, prim, faded);
        failures++;
    }
}

int main(void)
{
    check("F007_002", 255u, 0x0du, 0x0au, 117u, 0);
    check("F006_016", 255u, 0x0du, 0xe6u, 116u, 0);
    check("F026_051", 255u, 0x0du, 0xffu, 117u, 0);
    check("F026_050", 0u, 0x4du, 0xffu, 112u, 1);
    check("F031_004", 0u, 0x4du, 0x69u, 108u, 1);
    check("F034_006", 0u, 0x4du, 0xd7u, 113u, 1);
    if (!p4gl_quad_blends(1, 0) || !p4gl_mesh_leaves_blend(255u, 1)) failures++, printf("a texture and an effect's second pass blend\n");
    if (failures == 0) printf("quad_blend_test: ok\n");
    return failures != 0;
}
