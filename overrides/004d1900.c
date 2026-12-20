/* The alpha class of an RwImage (retail 0x004d1900), read by the raster set-up of a TMX texture (overrides/004e98a0.c): 3 when a texel's
 * alpha is in between (blended), else 2 when a texel's alpha is below 16 (cut out), else 1 (opaque). A 32-bit texel is opaque at alpha
 * 255; an 8-bit or 4-bit texel's byte indexes the palette, whose entry is opaque from alpha 240. Any other depth is 1.
 *
 * Retail walks the texels in order and stops at the first blended one, so its answer depends only on which classes occur. The port
 * classifies each palette entry once and stops as soon as the classes seen are all the palette has; an 8-bit palette with no entry
 * below 240 answers 1 without reading a texel. A 32-bit row whose texels AND to alpha 255 is opaque without a look at each one. The
 * literal translation was 2.77 M guest instructions over the 11 textures of the Tartarus Entrance entry (flip 1168), 30% of that flip;
 * tools/p3/tests/alpha_scan_test.c holds it and checks this one against it.
 *
 * The mirror pastes this file into its unit (rwcore.c), which builds as gnu89: a for statement's declaration would outlive its loop. */
#include <stdint.h>
#include <string.h>

#include "p4pc/guest.h"

/* RwImage's words (rwcore.c): its texels' rows are `stride` bytes apart. */
typedef struct {
    int32_t flags;
    int32_t width;
    int32_t height;
    int32_t depth;
    int32_t stride;
    uint32_t pixels;
    uint32_t palette;
} AlphaScanImage;

enum { ALPHA_CUT = 1, ALPHA_BLEND = 2, ALPHA_UNREAD = 4 };

static int32_t alpha_answer(uint32_t seen)
{
    if (seen & ALPHA_BLEND) return 3;
    return seen & ALPHA_CUT ? 2 : 1;
}

static uint8_t palette_class(const uint8_t *palette, uint32_t index)
{
    const uint8_t alpha = palette[index * 4u + 3u];
    if (alpha >= 240) return 0;
    return alpha < 16 ? ALPHA_CUT : ALPHA_BLEND;
}

static uint8_t texel_class(uint32_t texel)
{
    const uint32_t alpha = texel >> 24;
    if (alpha == 255) return 0;
    return alpha < 16 ? ALPHA_CUT : ALPHA_BLEND;
}

static int32_t scan_truecolour(const AlphaScanImage *image)
{
    uint32_t row = image->pixels;
    uint32_t seen = 0;
    int32_t x, y;

    for (y = 0; y < image->height; y++, row += (uint32_t)image->stride) {
        const uint8_t *texels = P4_G2H(row);
        uint32_t all = 0xFFFFFFFFu;
        uint32_t texel;
        for (x = 0; x < image->width; x++) {
            memcpy(&texel, texels + 4 * x, sizeof texel);
            all &= texel;
        }
        if (all >> 24 == 255) continue;
        for (x = 0; x < image->width; x++) {
            memcpy(&texel, texels + 4 * x, sizeof texel);
            seen |= texel_class(texel);
        }
        if (seen & ALPHA_BLEND) break;
    }
    return alpha_answer(seen);
}

/* An 8-bit image's palette has 256 entries and a 4-bit image's 16 (RwImageAllocatePixels, from tmxDecodeStream); a 4-bit texel byte past
 * 15, which tmxUnpackNibbles never writes, reads its entry when met, as retail would. */
static int32_t scan_palettised(const AlphaScanImage *image)
{
    const uint8_t *palette = P4_G2H(image->palette);
    const uint32_t entries = image->depth == 8 ? 256u : 16u;
    uint8_t classes[256];
    uint32_t possible = 0;
    uint32_t seen = 0;
    uint32_t row = image->pixels;
    uint32_t i;
    int32_t x, y;

    for (i = 0; i < entries; i++) {
        classes[i] = palette_class(palette, i);
        possible |= classes[i];
    }
    if (entries < 256u) {
        memset(classes + entries, ALPHA_UNREAD, 256u - entries);
        possible |= ALPHA_CUT | ALPHA_BLEND;
    }
    if (possible == 0) return 1;

    for (y = 0; y < image->height; y++, row += (uint32_t)image->stride) {
        const uint8_t *texels = P4_G2H(row);
        uint32_t rowSeen = 0;
        for (x = 0; x < image->width; x++) rowSeen |= classes[texels[x]];
        if (rowSeen & ALPHA_UNREAD) {
            rowSeen = 0;
            for (x = 0; x < image->width; x++) {
                if (classes[texels[x]] == ALPHA_UNREAD) classes[texels[x]] = palette_class(palette, texels[x]);
                rowSeen |= classes[texels[x]];
            }
        }
        seen |= rowSeen;
        if (seen == possible || (seen & ALPHA_BLEND)) break;
    }
    return alpha_answer(seen);
}

/* The caller (overrides/004e98a0.c) passes the image's guest address in the pointer's place, which P4_H2G takes as it is. */
int32_t func_004d1900(void *arg0)
{
    const AlphaScanImage *image = P4_G2H(P4_H2G(arg0));

    if (image->depth == 32) return scan_truecolour(image);
    if (image->depth == 8 || image->depth == 4) return scan_palettised(image);
    return 1;
}
