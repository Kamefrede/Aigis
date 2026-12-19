/* The PS2 pre-swizzle undo of src/render/p4gl_nativetex.c (unswizzle8 / unswizzle4, row tables) against the per-pixel addressing it replaced (the
 * reference copies below): random streams of every width and height the decoder accepts up to 256, a few larger ones and short streams, the
 * same result and the same pixels every time.
 *
 * Build and run (from the repository root):
 *   clang -O1 -Isrc/render tools/p3/tests/nativetex_unswizzle_test.c -o nativetex_unswizzle_test && ./nativetex_unswizzle_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdio.h>

#include "../../../src/render/p4gl_nativetex.c"

/* The per-pixel decoders as they were. */
static const uint8_t refBlock16[8][4] = {{0, 2, 8, 10},   {1, 3, 9, 11},   {4, 6, 12, 14},   {5, 7, 13, 15},
                                       {16, 18, 24, 26}, {17, 19, 25, 27}, {20, 22, 28, 30}, {21, 23, 29, 31}};

/* Half word index of PSMCT16 pixel (x, y) in a GS memory image of `pagesAcross` 64-wide pages. */
static uint32_t refCt16Address(uint32_t x, uint32_t y, uint32_t pagesAcross)
{
    uint32_t page = (y >> 6) * pagesAcross + (x >> 6);
    uint32_t blk = refBlock16[(y >> 3) & 7u][(x >> 4) & 3u];
    uint32_t g = 2u * (x & 1u) + 8u * ((x >> 1) & 3u) + ((x & 15u) >> 3);
    return page * 4096u + blk * 128u + ((y >> 1) & 3u) * 32u + (y & 1u) * 4u + g;
}

static uint32_t refT4Nibble(uint32_t x, uint32_t y)
{
    uint32_t col = (y >> 2) & 3u;
    uint32_t yy = y & 3u;
    uint32_t rot = (yy >> 1) * 4u;
    if (col & 1u) {
        rot = (rot + 4u) & 7u;
    }
    uint32_t b = ((x & 7u) + rot) & 7u;
    uint32_t f = (b & 1u) * 8u + (b >> 1) * 32u;
    return col * 128u + 2u * ((x >> 3) & 3u) + f + (yy >> 1) + (yy & 1u) * 16u;
}

/* PSMT8 image of w x h bytes from its (w/2 x h/2)-word pre-swizzled stream. */
static int refUnswizzle8(const uint8_t *src, uint32_t srcBytes, int32_t w, int32_t h, uint8_t *dst)
{
    if ((w & 15) != 0 || (h & 15) != 0 || srcBytes < (uint32_t)w * (uint32_t)h) {
        return 0;
    }
    for (int32_t y = 0; y < h; y++) {
        uint32_t swap = (((uint32_t)y + 2u) >> 2 & 1u) * 4u;
        uint32_t posY = ((((uint32_t)y & ~3u) >> 1) + ((uint32_t)y & 1u)) & 7u;
        uint32_t row = ((uint32_t)y >> 4) * 8u + posY;
        for (int32_t x = 0; x < w; x++) {
            uint32_t col = ((uint32_t)x >> 4) * 8u + (((uint32_t)x + swap) & 7u);
            uint32_t byte = (((uint32_t)y >> 1) & 1u) + (((uint32_t)x >> 2) & 2u);
            dst[(size_t)y * (size_t)w + (size_t)x] = src[(row * ((uint32_t)w / 2u) + col) * 4u + byte];
        }
    }
    return 1;
}

/* PSMT4 image of w x h nibbles (one per byte) from its (w/2 x h/2)-half-word pre-swizzled stream. */
static int refUnswizzle4(const uint8_t *src, uint32_t srcBytes, int32_t w, int32_t h, uint8_t *dst)
{
    if ((w & 15) != 0 || (h & 7) != 0 || srcBytes < (uint32_t)w * (uint32_t)h / 2u) {
        return 0;
    }
    uint32_t cw = (uint32_t)w / 2u;
    uint32_t chh = (uint32_t)h / 2u;
    uint32_t across = (cw + 63u) / 64u;
    uint32_t down = (chh + 63u) / 64u;
    uint32_t *inv = malloc((size_t)across * down * 4096u * sizeof *inv);
    if (inv == NULL) {
        return 0;
    }
    memset(inv, 0xFF, (size_t)across * down * 4096u * sizeof *inv);   /* half words the stream does not hold: a block of a narrow or short texture is only partly written */
    for (uint32_t y = 0; y < chh; y++) {
        for (uint32_t x = 0; x < cw; x++) {
            inv[refCt16Address(x, y, across)] = y * cw + x;
        }
    }
    uint32_t pagesAcross = ((uint32_t)w + 127u) / 128u;
    for (int32_t y = 0; y < h; y++) {
        for (int32_t x = 0; x < w; x++) {
            uint32_t page = ((uint32_t)y >> 7) * pagesAcross + ((uint32_t)x >> 7);
            uint32_t blk = refBlock16[((uint32_t)y >> 4) & 7u][((uint32_t)x >> 5) & 3u];
            uint32_t n = refT4Nibble((uint32_t)x, (uint32_t)y);
            uint32_t hw = 2u * (page * 2048u + blk * 64u + (n >> 3)) + ((n & 7u) >> 2);
            uint16_t v = 0;
            if (hw < across * down * 4096u && inv[hw] != 0xFFFFFFFFu) {
                memcpy(&v, src + 2u * (size_t)inv[hw], sizeof v);
            }
            dst[(size_t)y * (size_t)w + (size_t)x] = (uint8_t)((v >> (4u * (n & 3u))) & 15u);
        }
    }
    free(inv);
    return 1;
}

static uint32_t seed = 12345u;
static uint32_t nextRandom(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

static int fails, cases;

static void check(int depth, int32_t w, int32_t h, uint32_t bytes)
{
    uint8_t *src = malloc(bytes ? bytes : 1u);
    uint8_t *want = malloc((size_t)w * (size_t)h);
    uint8_t *got = malloc((size_t)w * (size_t)h);
    for (uint32_t i = 0; i < bytes; i++) {
        src[i] = (uint8_t)nextRandom();
    }
    memset(want, 0xA5, (size_t)w * (size_t)h);
    memset(got, 0xA5, (size_t)w * (size_t)h);
    int a = depth == 8 ? refUnswizzle8(src, bytes, w, h, want) : refUnswizzle4(src, bytes, w, h, want);
    int b = depth == 8 ? unswizzle8(src, bytes, w, h, got) : unswizzle4(src, bytes, w, h, got);
    cases++;
    if (a != b || memcmp(want, got, (size_t)w * (size_t)h) != 0) {
        if (fails++ < 10) {
            fprintf(stderr, "nativetex_unswizzle_test: FAIL depth %d %dx%d, %u stream bytes (result %d, want %d)\n", depth, w, h, bytes, b, a);
        }
    }
    free(src);
    free(want);
    free(got);
}

int main(void)
{
    static const int32_t large[][2] = {{512, 512}, {1024, 256}, {384, 128}, {16, 1024}, {640, 48}, {1024, 1024}};
    for (int32_t w = 16; w <= 256; w += 16) {
        for (int32_t h = 8; h <= 256; h += 8) {
            check(8, w, h, (uint32_t)(w * h));
            check(4, w, h, (uint32_t)(w * h / 2));
        }
    }
    for (size_t i = 0; i < sizeof large / sizeof large[0]; i++) {
        check(8, large[i][0], large[i][1], (uint32_t)(large[i][0] * large[i][1]));
        check(4, large[i][0], large[i][1], (uint32_t)(large[i][0] * large[i][1] / 2));
    }
    check(8, 64, 64, 64 * 64 - 1);
    check(4, 64, 64, 64 * 32 - 1);
    check(8, 24, 16, 24 * 16);
    check(4, 24, 8, 24 * 4);
    printf("nativetex_unswizzle_test: %d cases, %d failed\n", cases, fails);
    return fails != 0;
}
