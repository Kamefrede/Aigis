/* The environment-map pass's vertex colour in full light (src/render/p4gl_envcolor.h) against the PS2: the RGB the GS draws of the pass carry, as the atomic
 * fragment shader rounds them (whole steps of 1/128). The shaders multiply it by the lit vertex colour, 1 in these cases; gxm_meshalpha_test.c holds that factor. The values are from PCSX2 GS dumps: the motorbike in the Tartarus entrance (coefficient 0.2, untextured and textured parts), a battle
 * with Erebus' model (coefficient 0.8, textured, material f4f4ef; another enemy at 0.5) and the planar shadow's black. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "p4gl_envcolor.h"

int main(void)
{
    static const struct {
        uint8_t material[4];
        int textured;
        float coefficient;
        uint8_t gs[3];
    } kCase[] = {
        {{0x26, 0x26, 0x26, 0xff}, 0, 0.2f, {0x07, 0x07, 0x07}},
        {{0x60, 0x60, 0x60, 0xff}, 0, 0.2f, {0x13, 0x13, 0x13}},
        {{0xba, 0xba, 0xba, 0xff}, 0, 0.2f, {0x25, 0x25, 0x25}},
        {{0xa5, 0x7f, 0x68, 0xff}, 0, 0.2f, {0x21, 0x19, 0x14}},
        {{0xc8, 0xc8, 0xc8, 0xff}, 1, 0.2f, {0x14, 0x14, 0x14}},
        {{0xff, 0xff, 0xff, 0xff}, 1, 0.2f, {0x19, 0x19, 0x19}},
        {{0xf4, 0xf4, 0xef, 0xff}, 1, 0.8f, {0x62, 0x62, 0x60}},
        {{0xff, 0xff, 0xff, 0xff}, 1, 0.5f, {0x40, 0x40, 0x40}},
        {{0x00, 0x00, 0x00, 0x50}, 1, 0.8f, {0x00, 0x00, 0x00}},
    };
    int bad = 0;
    unsigned i, c;

    for (i = 0; i < sizeof kCase / sizeof kCase[0]; i++) {
        float color[3];

        p4gl_env_vertex_color(kCase[i].material, kCase[i].textured, kCase[i].coefficient, color);
        for (c = 0; c < 3; c++) {
            const unsigned got = (unsigned)floorf(color[c] * 128.0f + 1.0f / 64.0f); /* kAtomicFragmentSource */

            if (got != kCase[i].gs[c]) {
                printf("env_color: material %02x%02x%02x channel %u: %02x, GS %02x\n", kCase[i].material[0], kCase[i].material[1], kCase[i].material[2], c, got,
                       kCase[i].gs[c]);
                bad = 1;
            }
        }
    }
    printf("%s env_color\n", bad ? "FAIL" : "PASS");
    return bad;
}
