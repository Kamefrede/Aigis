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
 * - cannot pass: the draw fails with FB_ONLY or RGB_ONLY and the largest alpha any fragment can have (alphaMax) is below the threshold, with
 *   as much to spare, so every fragment writes what a failing one does and none its depth (a persona fading in or out, all of it at once);
 * - cannot matter: the draw writes no depth and fails with FB_ONLY, so a failing fragment writes what a passing one writes.
 * A plain discard (AFAIL KEEP) that cannot fail is off. alphaMin below 0 is unknown and keeps the test.
 *
 * A fragment failing with ZB_ONLY writes its depth alone. So a draw whose every fragment fails (ATST NEVER, or cannot pass) writes no colour and
 * no alpha, and where the draw writes no depth, ZB_ONLY is KEEP. One that writes depth and may fail in part is drawn as none.
 *
 * An alpha is unsigned, so NOTEQUAL 0 is GREATER 0. A test drawn as none though the GS has one is marked (notDrawn), for the caller to report. */
#ifndef P3_GXM_ALPHATEST_H
#define P3_GXM_ALPHATEST_H

#include <math.h>
#include <stdint.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

enum { ALPHA_TEST_OFF, ALPHA_TEST_TWO_PASS, ALPHA_TEST_DISCARD };
enum { ONE_PASS_CANNOT_FAIL = 1, ONE_PASS_CANNOT_MATTER, ONE_PASS_CANNOT_PASS, ONE_PASS_DEPTH_ONLY };

#define ALPHA_TEST_MARGIN (2.0f / 255.0f / 16.0f)

typedef struct {
    uint8_t mode;         /* ALPHA_TEST_* */
    uint8_t failRgbOnly;  /* the failing half, or with CANNOT_PASS the draw, writes RGB only (RGB_ONLY) */
    uint8_t noDepthWrite; /* ATST NEVER with FB_ONLY, or CANNOT_PASS: colour for every fragment, no Z */
    uint8_t onePass;      /* ONE_PASS_*: why the test is off though TEST_1 has one; 0 otherwise */
    uint8_t notDrawn;     /* TEST_1 has a test the GXM back half does not draw: every fragment passes */
    float threshold;      /* a fragment passes when its alpha >= threshold */
} GxmAlphaTest;

/* The GS's fragment alpha, texel alpha * vertex alpha >> 7 (0x80 is 1.0), from a, their product as the float the GXM back half carries
 * (doubled, see above), as p4gl_im3d.c computes it (p4GsAlpha, then floor): a doubled CLUT alpha p is 2p / 255, p + p / 255 on the GS's scale,
 * so the floor of a on that scale, 1/256 up for the float error of a product that is a whole value, is the GS's floor. */
static inline float gxm_gs_alpha(float a) { return floorf(a * 128.0f + 1.0f / 256.0f); }

/* The source alpha a draw blended Cd - Cs * As gives the blend, from a as above: gxm_gs_alpha, a quarter step up. The GS subtracts by
 * ((0 - Cs) * As >> 7) + Cd, whose shift floors a negative number: Cs * As / 128 rounded up, and nothing at As 0. The blend rounds
 * to nearest, so at most 255 / 512 of a level more leaves As 0 at nothing and brings the rest to the GS's level or one short of it. The
 * text is both C and Cg: gxm.c puts it in the fragment program. */
#define GXM_GS_SUBTRACT_ALPHA(a) ((floor((a) * 128.0f + 0.00390625f) + 0.25f) * 0.0078125f)
/* The same in half floats, from a times 128: GXM_SUBTRACT_SCALED_ALPHA, which the vertex colour already holds. A half of a product just short of
 * a whole value is that value, so 592 of the 256 x 256 texel and vertex alphas give the step next to the float form's; none under one step
 * gives any (gxm_subtract_test.c). Cg alone: C has no half. */
#define GXM_GS_SUBTRACT_ALPHA_SCALED "(floor(c.a) + 0.25h) * 0.0078125h"
#define GXM_SUBTRACT_SCALED_ALPHA "128.0f"
#define GXM_TEXT(text) GXM_TEXT_OF(text)
#define GXM_TEXT_OF(text) #text

static inline GxmAlphaTest gxm_alpha_test(uint32_t test1, int depthWrite, float alphaMin, float alphaMax)
{
    GxmAlphaTest t = {ALPHA_TEST_OFF, 0, 0, 0, 0, 0.0f};
    const uint32_t recorded = (test1 >> 1) & 7u, failing = (test1 >> 12) & 3u, ref = (test1 >> 4) & 0xffu;
    const uint32_t afail = failing == 2u && !depthWrite ? 0u : failing;
    const uint32_t atst = recorded == 7u && ref == 0u ? 6u : recorded;
    if ((test1 & 1u) == 0u || atst == 1u) return t;
    if (atst == 0u && afail == 1u) {
        t.noDepthWrite = 1;
        return t;
    }
    if (atst == 0u && afail == 2u) {
        t.onePass = ONE_PASS_DEPTH_ONLY;
        return t;
    }
    if (atst != 5u && atst != 6u) {
        t.notDrawn = 1;
        return t;
    }
    const uint32_t least = atst == 6u ? ref + 1u : ref; /* the smallest whole GS alpha that passes */
    const float level = least >= 128u ? 1.0f : (float)(least * 2u) / 255.0f;
    t.threshold = least > 128u ? 2.0f : level - ALPHA_TEST_MARGIN;
    t.mode = afail == 0u ? ALPHA_TEST_DISCARD : ALPHA_TEST_TWO_PASS;
    t.failRgbOnly = afail == 3u;
    if (alphaMin >= 0.0f && least <= 128u && alphaMin >= level - ALPHA_TEST_MARGIN / 2.0f) {
        t.onePass = ONE_PASS_CANNOT_FAIL;
    } else if (t.mode == ALPHA_TEST_TWO_PASS && !depthWrite && afail == 1u) {
        t.onePass = ONE_PASS_CANNOT_MATTER;
    } else if (afail != 0u && alphaMax <= t.threshold - ALPHA_TEST_MARGIN / 2.0f) {
        t.onePass = afail == 2u ? ONE_PASS_DEPTH_ONLY : ONE_PASS_CANNOT_PASS;
        t.noDepthWrite = afail != 2u;
    } else if (afail == 2u) {
        t.notDrawn = 1;
        t.mode = ALPHA_TEST_OFF;
    }
    if (t.onePass) t.mode = ALPHA_TEST_OFF;
    return t;
}

/* A P8 or P4 raster's palette as GXM reads it, into rgba (RGBA, entry i at i * 4), and its smallest alpha. An 8-bit texel reads CLUT entry
 * csm1(index) (bits 3 and 4 swapped), and a GS alpha is doubled, 0x80 and up 1.0. */
static inline uint8_t gxm_palette(const uint8_t *palette, int depth, uint8_t *rgba)
{
    const uint32_t entries = depth == 8 ? 256u : 16u;
#ifdef __ARM_NEON
    uint8x8_t low = vdup_n_u8(255);
    for (uint32_t i = 0; i < entries; i += 8u) {
        const uint32_t from = depth == 8 ? (i & ~0x18u) | (i & 8u) << 1 | (i & 16u) >> 1 : i;
        uint8x8x4_t eight = vld4_u8(palette + from * 4u);
        eight.val[3] = vqadd_u8(eight.val[3], eight.val[3]);
        low = vmin_u8(low, eight.val[3]);
        vst4_u8(rgba + i * 4u, eight);
    }
    low = vpmin_u8(low, low);
    low = vpmin_u8(low, low);
    return vget_lane_u8(vpmin_u8(low, low), 0);
#else
    uint8_t least = 255;
    for (uint32_t i = 0; i < entries; i++) {
        const uint32_t from = depth == 8 ? (i & ~0x18u) | (i & 8u) << 1 | (i & 16u) >> 1 : i;
        memcpy(rgba + i * 4u, palette + from * 4u, 3);
        const uint8_t alpha = palette[from * 4u + 3u] >= 128 ? 255 : (uint8_t)(palette[from * 4u + 3u] * 2);
        rgba[i * 4u + 3u] = alpha;
        if (alpha < least) least = alpha;
    }
    return least;
#endif
}

/* The smallest alpha of the palette entries a P8 or P4 texture's texels use (palette and its smallest alpha `bound` as gxm_palette gives
 * them; texels `rows` rows of rowBytes, `stride` bytes apart). The scan stops at the bound: no texel can go below it. */
static inline uint8_t gxm_palette_alpha_min(const uint8_t *palette, uint8_t bound, const uint8_t *texels, uint32_t rowBytes, uint32_t rows, uint32_t stride, int depth)
{
    const uint8_t *const alpha = palette + 3;
    uint8_t least = 255;
    for (uint32_t y = 0; y < rows && least > bound; y++) {
        const uint8_t *at = texels + y * stride, *const end = at + rowBytes;
        if (depth == 8) {
#pragma GCC unroll 4
            for (; at < end; at++) {
                if (alpha[*at * 4u] >= least) continue;
                least = alpha[*at * 4u];
                if (least == bound) break;
            }
            continue;
        }
        for (; at < end && least > bound; at++) {
            const uint8_t first = alpha[(*at & 15u) * 4u], second = alpha[(*at >> 4) * 4u];
            if (first < least) least = first;
            if (second < least) least = second;
        }
    }
    return least;
}

#endif
