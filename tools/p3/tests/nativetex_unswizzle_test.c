/* The PS2 pre-swizzle undo of src/render/p4gl_nativetex.c (unswizzle8 / unswizzle4, row tables) against the per-pixel addressing it replaced (the
 * reference copies below): random streams of every width and height the decoder accepts up to 256, a few larger ones and short streams, the
 * same result and the same pixels every time. Then native textures with mip levels, as the disc has them: each level decodes from its own image, with
 * the colour table behind the last one, and a level the stream does not hold is refused.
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
    if ((w & 15) != 0 || (h & 7) != 0 || srcBytes < (uint32_t)w * (uint32_t)h) {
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

static uint32_t putTag(uint8_t *out, uint32_t loops, uint32_t format)
{
    const uint64_t tag[2] = {loops | (uint64_t)format << 58 | (uint64_t)1 << 60, 0xEu};
    memcpy(out, tag, sizeof tag);
    return sizeof tag;
}

static void expect(int ok, const char *what, int depth, int32_t w, int32_t h, int32_t level)
{
    cases++;
    if (!ok && fails++ < 10) {
        fprintf(stderr, "nativetex_unswizzle_test: FAIL %s, depth %d %dx%d level %d\n", what, depth, w, h, level);
    }
}

/* One upload of the stream: three registers (their values do not matter to the decoder), then the image. */
static const uint8_t *putImage(uint8_t *stream, uint32_t *size, uint32_t bytes)
{
    *size += putTag(stream + *size, 3, 0);
    memset(stream + *size, 0, 48);
    *size += 48;
    *size += putTag(stream + *size, bytes / 16u, 2);
    uint8_t *image = stream + *size;
    for (uint32_t i = 0; i < bytes; i++) {
        image[i] = (uint8_t)nextRandom();
    }
    *size += bytes;
    return image;
}

static void checkLevels(int depth, int32_t w, int32_t h, int32_t last)
{
    static uint8_t stream[1 << 19], want[256 * 256 * 4], got[256 * 256 * 4];
    const uint8_t *image[8];
    uint8_t palette[1024];
    uint32_t size = 0;
    const int32_t block = depth == 8 ? 16 : depth == 4 ? 32 : 1;

    for (int32_t l = 0; l <= last; l++) {
        const int32_t padded = ((w >> l) + block - 1) / block * block;
        image[l] = putImage(stream, &size, (uint32_t)(padded * (h >> l) * depth / 8));
    }
    const uint8_t *clut = depth == 32 ? NULL : putImage(stream, &size, depth == 8 ? 1024u : 96u);
    for (int32_t l = 0; l <= last; l++) {
        const int32_t lw = w >> l, lh = h >> l, padded = (lw + block - 1) / block * block;

        if (depth == 32) {
            expect(p4gl_nativetex_decode_ct32(stream, size, l, lw, lh, got) && memcmp(got, image[l], (size_t)(lw * lh * 4)) == 0, "level", depth, w, h, l);
            continue;
        }
        const uint32_t bytes = (uint32_t)(padded * lh * depth / 8);
        int ok = (depth == 8 ? refUnswizzle8(image[l], bytes, padded, lh, want) : refUnswizzle4(image[l], bytes, padded, lh, want)) &&
                 p4gl_nativetex_decode(stream, size, l, lw, lh, depth, got, palette) && memcmp(palette, clut, 32) == 0;
        for (int32_t y = 0; ok && y < lh; y++) {
            ok = memcmp(got + y * lw, want + y * padded, (size_t)lw) == 0;
        }
        expect(ok, "level", depth, w, h, l);
    }
    expect(depth == 32 ? !p4gl_nativetex_decode_ct32(stream, size, last + 1, 1, 1, got) : !p4gl_nativetex_decode(stream, size, last + 1, 16, 8, depth, got, palette),
           "a level past the last", depth, w, h, last + 1);
}

int main(void)
{
    static const int32_t levels[][4] = {{4, 16, 16, 1}, {8, 16, 16, 1}, {32, 32, 32, 2}, {4, 32, 64, 2}, {8, 64, 32, 2}, {4, 64, 64, 3}, {8, 64, 128, 3},
                                        {32, 64, 128, 3}, {4, 128, 128, 4}, {8, 256, 128, 4}, {32, 256, 256, 5}, {8, 256, 256, 5}};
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
    for (size_t i = 0; i < sizeof levels / sizeof levels[0]; i++) {
        checkLevels((int)levels[i][0], levels[i][1], levels[i][2], levels[i][3]);
    }
    check(8, 64, 64, 64 * 64 - 1);
    check(4, 64, 64, 64 * 32 - 1);
    check(8, 24, 16, 24 * 16);
    check(4, 24, 8, 24 * 4);
    printf("nativetex_unswizzle_test: %d cases, %d failed\n", cases, fails);
    return fails != 0;
}
