/* im2d_solid_test.c: an untextured rectangle that uses the frame's alpha covers the columns of the textured one with its corners, at every sixteenth of
 * the canvas and every usual picture width (p4gl_im2d_solid.h, with the columns p4gl_im2d.c's rectangle shaders give). At 853 columns a lamp halo of
 * the hot spring began a column before its mask, which showed as a bright line. im2d_solid_test.sh builds it. */
#include <math.h>
#include <stdio.h>
#include "p4gl_im2d_solid.h"

/* The first native column of a rectangle from canvas x on, as kExactVertexSource and kCellVertexSource place it. */
static int column(float x, float shift, uint32_t native)
{
    float edge = floorf(x * 16.0f) / 16.0f + 0.5f - 1.0f / 128.0f;
    edge = (edge / 640.0f - 0.5f) + 0.5f + shift * 0.5f;
    return (int)ceilf(edge * (float)native - 0.5f);
}

static int sFailed;
static void expect(const char *what, uint32_t native, int got, int want)
{
    if (got == want) return;
    printf("FAIL %s at %u columns: %d, not %d\n", what, (unsigned)native, got, want);
    sFailed = 1;
}

int main(void)
{
    static const uint32_t widths[] = {640, 717, 853, 1045, 1195};
    const int mask = p4gl_im2d_uses_frame_alpha(0x00FFFFFFu, 1, 0x44u, 0);  /* writes the frame's alpha alone */
    const int glow = p4gl_im2d_uses_frame_alpha(0u, 1, 0x58u, 0);           /* (Cs - 0) * Ad + Cd has C = 1 */
    const int tested = p4gl_im2d_uses_frame_alpha(0u, 0, 0x44u, 1);         /* the destination alpha test */
    const int plain = p4gl_im2d_uses_frame_alpha(0u, 1, 0x44u, 0);          /* by its own alpha */
    const int opaque = p4gl_im2d_uses_frame_alpha(0u, 0, 0x58u, 0);         /* blending off: ALPHA_1 is not read */

    expect("the uses of the frame's alpha", 0, mask << 4 | glow << 3 | tested << 2 | plain << 1 | opaque, 0x1c);
    for (unsigned w = 0; w < sizeof widths / sizeof widths[0]; w++) {
        const uint32_t native = widths[w];
        int apart = 0;

        for (int i = 0; i <= 640 * 16; i++) {
            const float x = (float)i / 16.0f;

            apart += column(x, p4gl_im2d_solid_shift(native, glow, 0), native) != column(x, 0.0f, native);
        }
        expect("edges apart from their mask", native, apart, 0);
        expect("the first column of a fade", native, column(0.0f, p4gl_im2d_solid_shift(native, plain, 1), native), 0);
        expect("the first column of a fade by the frame's alpha", native, column(0.0f, p4gl_im2d_solid_shift(native, glow, 1), native), 0);
        expect("the end of a fade", native, column(640.0f, p4gl_im2d_solid_shift(native, glow, 1), native), (int)native);
        expect("the first column of a plain bar", native, column(0.0f, p4gl_im2d_solid_shift(native, plain, 0), native), 0);
    }
    if (!sFailed) printf("im2d_solid_test: ok\n");
    return sFailed;
}
