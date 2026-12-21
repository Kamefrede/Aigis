/* The GS alpha test (TEST_1) as the GXM back half draws it (gxm.c new_draw), a pure decision so a host test reaches it
 * (tools/p3/tests/gxm_alphatest_test.c).
 *
 * Alpha is the GS alpha doubled, as everywhere in gxm.c: GS value k is 2k / 255, and every k from 0x80 up is 1.0. The GS compares whole values,
 * and its MODULATE product truncates ((At * Av) >> 7), so GEQUAL r keeps a fragment whose exact alpha is at least r, and GREATER r one at least
 * r + 1. A fragment's alpha here is a float product that lands on a whole value only up to float error (interpolation, the U8 conversions), so
 * the threshold sits 1/16 of a GS step below the whole value: well above that error, far below the step to the next value.
 *
 * A two-pass test (AFAIL FB_ONLY or RGB_ONLY) needs one pass when its second pass cannot change a pixel:
 * - cannot fail: the smallest alpha any fragment can have (alphaMin, the caller's bound: the texture's smallest texel alpha times the smallest
 *   vertex alpha) passes, with half the margin to spare, so the float error of the GPU's product stays above the threshold;
 * - cannot matter: the draw writes no depth and fails with FB_ONLY, so a failing fragment writes what a passing one writes.
 * A plain discard (AFAIL KEEP) that cannot fail is off. alphaMin below 0 is unknown and keeps the test. */
#ifndef P3_GXM_ALPHATEST_H
#define P3_GXM_ALPHATEST_H

#include <math.h>
#include <stdint.h>

enum { ALPHA_TEST_OFF, ALPHA_TEST_TWO_PASS, ALPHA_TEST_DISCARD };
enum { ONE_PASS_CANNOT_FAIL = 1, ONE_PASS_CANNOT_MATTER };

#define ALPHA_TEST_MARGIN (2.0f / 255.0f / 16.0f)

typedef struct {
    uint8_t mode;         /* ALPHA_TEST_* */
    uint8_t failRgbOnly;  /* TWO_PASS: the failing half writes RGB only (RGB_ONLY) */
    uint8_t noDepthWrite; /* ATST NEVER with FB_ONLY: colour for every fragment, no Z */
    uint8_t onePass;      /* ONE_PASS_*: why the test is off though TEST_1 has one; 0 otherwise */
    float threshold;      /* a fragment passes when its alpha >= threshold */
} GxmAlphaTest;

/* The GS's fragment alpha, texel alpha * vertex alpha >> 7 (0x80 is 1.0), from a, their product as the float the GXM back half carries
 * (doubled, see above), as p4gl_im3d.c computes it (p4GsAlpha, then floor): a doubled CLUT alpha p is 2p / 255, p + p / 255 on the GS's scale,
 * so the floor of a on that scale, 1/256 up for the float error of a product that is a whole value, is the GS's floor. */
static inline float gxm_gs_alpha(float a) { return floorf(a * 128.0f + 1.0f / 256.0f); }

static inline GxmAlphaTest gxm_alpha_test(uint32_t test1, int depthWrite, float alphaMin)
{
    GxmAlphaTest t = {ALPHA_TEST_OFF, 0, 0, 0, 0.0f};
    const uint32_t atst = (test1 >> 1) & 7u, afail = (test1 >> 12) & 3u, ref = (test1 >> 4) & 0xffu;
    if ((test1 & 1u) == 0u) return t;
    if (atst == 0u && afail == 1u) {
        t.noDepthWrite = 1;
        return t;
    }
    if ((atst != 5u && atst != 6u) || (afail != 0u && afail != 1u && afail != 3u)) return t;
    const uint32_t least = atst == 6u ? ref + 1u : ref; /* the smallest whole GS alpha that passes */
    const float level = least >= 128u ? 1.0f : (float)(least * 2u) / 255.0f;
    t.threshold = least > 128u ? 2.0f : level - ALPHA_TEST_MARGIN;
    t.mode = afail == 0u ? ALPHA_TEST_DISCARD : ALPHA_TEST_TWO_PASS;
    t.failRgbOnly = afail == 3u;
    if (alphaMin >= 0.0f && least <= 128u && alphaMin >= level - ALPHA_TEST_MARGIN / 2.0f) {
        t.onePass = ONE_PASS_CANNOT_FAIL;
    } else if (t.mode == ALPHA_TEST_TWO_PASS && !depthWrite && afail == 1u) {
        t.onePass = ONE_PASS_CANNOT_MATTER;
    }
    if (t.onePass) t.mode = ALPHA_TEST_OFF;
    return t;
}

/* The smallest alpha of the palette entries a P8 or P4 texture's texels use (palette as GXM reads it: RGBA, entry i at i * 4; texels `rows`
 * rows of rowBytes, `stride` bytes apart). The scan stops at the palette's smallest alpha: no texel can go below it. */
static inline uint8_t gxm_palette_alpha_min(const uint8_t *palette, const uint8_t *texels, uint32_t rowBytes, uint32_t rows, uint32_t stride, int depth)
{
    uint8_t alpha[256], bound = 255; /* the least alpha a byte of texels has: one P8 texel's, or the lower of two P4 texels' */
    for (int i = 0; i < 256; i++) {
        const uint8_t first = palette[(depth == 8 ? i : i & 15) * 4 + 3], second = depth == 8 ? first : palette[(i >> 4) * 4 + 3];
        alpha[i] = first < second ? first : second;
        if (first < bound) bound = first;
    }
    uint8_t least = 255;
    for (uint32_t y = 0; y < rows && least > bound; y++) {
        const uint8_t *at = texels + y * stride, *const end = at + rowBytes;
#pragma GCC unroll 4
        for (; at < end; at++) {
            if (alpha[*at] >= least) continue;
            least = alpha[*at];
            if (least == bound) break;
        }
    }
    return least;
}

#endif
