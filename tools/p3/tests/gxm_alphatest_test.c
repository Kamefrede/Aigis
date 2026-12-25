/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_alphatest_test.c -o gxm_alphatest_test -lm && ./gxm_alphatest_test */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "../../../src/render/gxm/alphatest.h"

#define GEQUAL 5u
#define GREATER 6u
#define NOTEQUAL 7u
#define KEEP 0u
#define FB_ONLY 1u
#define ZB_ONLY 2u
#define RGB_ONLY 3u

static uint32_t test1(uint32_t atst, uint32_t ref, uint32_t afail)
{
    return 1u | atst << 1 | ref << 4 | afail << 12;
}

/* A whole GS alpha as the GXM back half carries it: doubled, every value from 0x80 up 1.0. */
static float doubled(uint32_t k)
{
    return k >= 128u ? 1.0f : (float)(2u * k) / 255.0f;
}

int main(void)
{
    /* The smallest texel alpha equal to the reference: GEQUAL cannot fail, GREATER can. */
    const float texel40 = doubled(0x40);
    GxmAlphaTest t = gxm_alpha_test(test1(GEQUAL, 0x40, FB_ONLY), 1, texel40, 1.0f);
    assert(t.mode == ALPHA_TEST_OFF && t.onePass == ONE_PASS_CANNOT_FAIL);
    t = gxm_alpha_test(test1(GREATER, 0x40, FB_ONLY), 1, texel40, 1.0f);
    assert(t.mode == ALPHA_TEST_TWO_PASS && t.onePass == 0);
    t = gxm_alpha_test(test1(GREATER, 0x40, FB_ONLY), 1, doubled(0x41), 1.0f);
    assert(t.mode == ALPHA_TEST_OFF && t.onePass == ONE_PASS_CANNOT_FAIL);

    /* An unknown bound keeps the test, whatever the reference. */
    t = gxm_alpha_test(test1(GEQUAL, 0x00, FB_ONLY), 1, -1.0f, 1.0f);
    assert(t.mode == ALPHA_TEST_TWO_PASS && t.onePass == 0);
    t = gxm_alpha_test(test1(GEQUAL, 0x40, KEEP), 1, -1.0f, 1.0f);
    assert(t.mode == ALPHA_TEST_DISCARD);

    /* A discard that cannot fail is off; one that can stays. */
    t = gxm_alpha_test(test1(GEQUAL, 0x40, KEEP), 1, texel40, 1.0f);
    assert(t.mode == ALPHA_TEST_OFF && t.onePass == ONE_PASS_CANNOT_FAIL);
    t = gxm_alpha_test(test1(GEQUAL, 0x41, KEEP), 0, texel40, 1.0f);
    assert(t.mode == ALPHA_TEST_DISCARD && t.onePass == 0);

    /* No depth write with FB_ONLY: both halves write the same, one pass. RGB_ONLY keeps the alpha apart, and a depth write the Z. */
    t = gxm_alpha_test(test1(GEQUAL, 0x41, FB_ONLY), 0, -1.0f, 1.0f);
    assert(t.mode == ALPHA_TEST_OFF && t.onePass == ONE_PASS_CANNOT_MATTER);
    t = gxm_alpha_test(test1(GEQUAL, 0x41, RGB_ONLY), 0, -1.0f, 1.0f);
    assert(t.mode == ALPHA_TEST_TWO_PASS && t.failRgbOnly);
    t = gxm_alpha_test(test1(GEQUAL, 0x41, FB_ONLY), 1, -1.0f, 1.0f);
    assert(t.mode == ALPHA_TEST_TWO_PASS && !t.failRgbOnly);

    /* GS 0x80 is 1.0: GEQUAL 0x80 passes an opaque fragment, GREATER 0x80 passes none (the doubled alpha stops at 1.0). */
    t = gxm_alpha_test(test1(GEQUAL, 0x80, FB_ONLY), 1, 1.0f, 1.0f);
    assert(t.onePass == ONE_PASS_CANNOT_FAIL);
    t = gxm_alpha_test(test1(GREATER, 0x80, FB_ONLY), 1, 1.0f, 1.0f);
    assert(t.mode == ALPHA_TEST_OFF && t.onePass == ONE_PASS_CANNOT_PASS && t.noDepthWrite && !(1.0f >= t.threshold));

    /* The largest alpha below the reference: every fragment writes its colour and no Z. At the reference it can pass, one step below it
     * cannot. RGB_ONLY is drawn once the same way, writing RGB alone (failRgbOnly); AFAIL KEEP keeps its test. */
    for (uint32_t ref = 1; ref <= 128u; ref++) {
        t = gxm_alpha_test(test1(GEQUAL, ref, FB_ONLY), 1, 0.0f, doubled(ref));
        assert(t.mode == ALPHA_TEST_TWO_PASS && !t.noDepthWrite);
        t = gxm_alpha_test(test1(GEQUAL, ref, FB_ONLY), 1, 0.0f, doubled(ref - 1u));
        assert(t.mode == ALPHA_TEST_OFF && t.onePass == ONE_PASS_CANNOT_PASS && t.noDepthWrite);
        t = gxm_alpha_test(test1(GREATER, ref - 1u, FB_ONLY), 1, 0.0f, doubled(ref - 1u));
        assert(t.onePass == ONE_PASS_CANNOT_PASS);
    }
    assert(gxm_alpha_test(test1(GEQUAL, 0x40, KEEP), 1, 0.0f, 0.0f).mode == ALPHA_TEST_DISCARD);
    t = gxm_alpha_test(test1(GEQUAL, 0x40, RGB_ONLY), 1, 0.0f, doubled(0x3f));
    assert(t.mode == ALPHA_TEST_OFF && t.onePass == ONE_PASS_CANNOT_PASS && t.failRgbOnly && t.noDepthWrite);
    t = gxm_alpha_test(test1(GEQUAL, 0x40, RGB_ONLY), 1, 0.0f, doubled(0x40));
    assert(t.mode == ALPHA_TEST_TWO_PASS && t.failRgbOnly);

    /* NOTEQUAL 0 is GREATER 0, an alpha being unsigned: the depth-first pass of a translucent model (AFAIL KEEP) leaves out its texture's
     * holes, and where the texture has none it is drawn with no test. */
    for (uint32_t k = 0; k <= 128u; k++)
        for (int sign = -1; sign <= 1; sign++) {
            t = gxm_alpha_test(test1(NOTEQUAL, 0, KEEP), 1, 0.0f, 1.0f);
            assert(t.mode == ALPHA_TEST_DISCARD && !t.notDrawn && (doubled(k) * (1.0f + (float)sign * 1e-5f) >= t.threshold) == (k != 0));
        }
    t = gxm_alpha_test(test1(NOTEQUAL, 0, KEEP), 1, doubled(1), 1.0f);
    assert(t.mode == ALPHA_TEST_OFF && t.onePass == ONE_PASS_CANNOT_FAIL);

    /* A test drawn as none is reported, and only such a one: every ATST and AFAIL the game's draws have is drawn. */
    for (uint32_t atst = 0; atst < 8u; atst++)
        for (uint32_t afail = 0; afail < 4u; afail++)
            for (uint32_t ref = 0; ref < 256u; ref += 85u) {
                const int drawn = atst == 1u || (atst == 0u && afail == FB_ONLY) || ((atst == GEQUAL || atst == GREATER || (atst == NOTEQUAL && ref == 0u)) && afail != ZB_ONLY) ||
                                  (afail == ZB_ONLY && (atst == 0u || ((atst == GEQUAL || atst == GREATER) && ref > 128u)));
                t = gxm_alpha_test(test1(atst, ref, afail), 1, -1.0f, 1.0f);
                assert(t.notDrawn == !drawn && (drawn || t.mode == ALPHA_TEST_OFF));
                assert(!gxm_alpha_test(test1(atst, ref, afail) & ~1u, 1, -1.0f, 1.0f).notDrawn);
            }

    /* ZB_ONLY: a failing fragment writes its depth alone. A draw that fails whole is depth alone, one that cannot fail has no test, and one that
     * writes no depth keeps what KEEP keeps. */
    t = gxm_alpha_test(test1(0, 0, ZB_ONLY), 1, -1.0f, 1.0f);
    assert(t.mode == ALPHA_TEST_OFF && t.onePass == ONE_PASS_DEPTH_ONLY && !t.noDepthWrite && !t.notDrawn);
    t = gxm_alpha_test(test1(GEQUAL, 0x40, ZB_ONLY), 1, 0.0f, doubled(0x3f));
    assert(t.mode == ALPHA_TEST_OFF && t.onePass == ONE_PASS_DEPTH_ONLY && !t.noDepthWrite);
    t = gxm_alpha_test(test1(GEQUAL, 0x40, ZB_ONLY), 1, doubled(0x40), 1.0f);
    assert(t.mode == ALPHA_TEST_OFF && t.onePass == ONE_PASS_CANNOT_FAIL && !t.notDrawn);
    t = gxm_alpha_test(test1(GEQUAL, 0x40, ZB_ONLY), 0, 0.0f, 1.0f);
    assert(t.mode == ALPHA_TEST_DISCARD && !t.notDrawn);

    /* ATST NEVER with FB_ONLY: no test, no Z. */
    t = gxm_alpha_test(1u | 1u << 12, 1, -1.0f, 1.0f);
    assert(t.mode == ALPHA_TEST_OFF && t.noDepthWrite && t.onePass == 0);

    /* The threshold splits the whole GS values as the GS compares them, and float error of 1e-5 either side of a value does not move it. */
    for (uint32_t ref = 0; ref < 256u; ref++)
        for (uint32_t k = 0; k <= 128u; k++)
            for (int sign = -1; sign <= 1; sign++) {
                const float a = doubled(k) * (1.0f + (float)sign * 1e-5f);
                assert((a >= gxm_alpha_test(test1(GEQUAL, ref, KEEP), 1, -1.0f, 1.0f).threshold) == (k >= ref));
                assert((a >= gxm_alpha_test(test1(GREATER, ref, KEEP), 1, -1.0f, 1.0f).threshold) == (k > ref));
            }

    /* The GS's alpha of a fragment (gxm_gs_alpha), against GL's p4GsAlpha floored (p4gl_gl.c kGlslGsAlpha, p4gl_im3d.c IM3D_FS_MAIN): a
     * CLUT alpha p under a vertex alpha of 1.0 is p, as the GS's (p * 0x80) >> 7, and 1e-5 of float error either way does not move it. */
    for (uint32_t p = 0; p <= 128u; p++)
        for (int sign = -1; sign <= 1; sign++) {
            const float a = doubled(p) * (1.0f + (float)sign * 1e-5f);
            assert(gxm_gs_alpha(a) == floorf(floorf(a * 128.0f + 1.0f / 256.0f)));
            assert(gxm_gs_alpha(a) == (float)p);
        }

    /* A palette entry no texel uses does not lower the bound; a used one does, in either nibble of a P4 byte. */
    uint8_t palette[256 * 4];
    for (int i = 0; i < 256; i++) palette[i * 4 + 3] = 255;
    palette[7 * 4 + 3] = 0;
    palette[3 * 4 + 3] = 0x90;
    const uint8_t p8[] = {1, 2, 3, 200}, p4Low[] = {0x13, 0x21}, p4High[] = {0x71, 0x12};
    assert(gxm_palette_alpha_min(palette, 0, p8, sizeof p8, 1, sizeof p8, 8) == 0x90);
    assert(gxm_palette_alpha_min(palette, 0, p4Low, sizeof p4Low, 1, sizeof p4Low, 4) == 0x90);
    assert(gxm_palette_alpha_min(palette, 0, p4High, sizeof p4High, 1, sizeof p4High, 4) == 0);
    /* A texel at the palette's smallest alpha ends the scan; the bound does not depend on where that texel lies. */
    const uint8_t floorFirst[] = {7, 3, 200}, floorLast[] = {3, 200, 7};
    assert(gxm_palette_alpha_min(palette, 0, floorFirst, sizeof floorFirst, 1, sizeof floorFirst, 8) == 0);
    assert(gxm_palette_alpha_min(palette, 0, floorLast, sizeof floorLast, 1, sizeof floorLast, 8) == 0);
    /* Rows a stride apart: the bytes between rows are not texels. */
    const uint8_t strided[] = {3, 7, 1, 7};
    assert(gxm_palette_alpha_min(palette, 0, strided, 1, 2, 2, 8) == 0x90);

    /* A CLUT as GXM reads it: an 8-bit index with bits 3 and 4 swapped, a 4-bit one as it is, the alpha doubled up to 1.0. */
    uint8_t clut[256 * 4], rgba[256 * 4];
    for (int i = 0; i < 256; i++) clut[i * 4] = (uint8_t)i, clut[i * 4 + 1] = 1, clut[i * 4 + 2] = 2, clut[i * 4 + 3] = (uint8_t)(255 - i);
    assert(gxm_palette(clut, 8, rgba) == 0);
    for (int i = 0; i < 256; i++) {
        const int from = (i & 0xe7) | (i & 8 ? 16 : 0) | (i & 16 ? 8 : 0), alpha = 255 - from;
        const uint8_t want[4] = {(uint8_t)from, 1, 2, alpha >= 128 ? 255 : (uint8_t)(alpha * 2)};
        assert(memcmp(rgba + i * 4, want, sizeof want) == 0);
    }
    clut[9 * 4 + 3] = 5;
    assert(gxm_palette(clut, 4, rgba) == 10);
    for (int i = 0; i < 16; i++) assert(rgba[i * 4] == i && rgba[i * 4 + 3] == (i == 9 ? 10 : 255));

    puts("gxm_alphatest_test: ok");
    return 0;
}
