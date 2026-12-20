/* The alpha class of an RwImage, func_004d1900 (overrides/004d1900.c), against retail's: the literal translation of 0x004d1900 that
 * tools/p3/mips2c_ee.py generated (below, as literal_004d1900), on random images and, given a file of alpha_scan_vectors.py, on every
 * real TMX texture in it. The random images mix the alpha values on each side of retail's bounds (15/16, 239/240, 254/255), mostly
 * opaque texels with a rare other one anywhere, every depth (32, 8, 4, and ones retail answers 1 for), empty and negative sizes, strides
 * past the row, and 4-bit texel bytes past 15.
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 -Wall -Wextra -Werror -Iinclude tools/p3/tests/alpha_scan_test.c overrides/004d1900.c -o alpha_scan_test
 *   ./alpha_scan_test [VECTORS.bin]
 * Exit 0 = passes, 1 = a check failed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/ee_game.h"

_Static_assert(sizeof(void *) == 4, "build with -m32: guest addresses are host pointers");

int32_t func_004d1900(void *arg0);

/* retail 0x004d1900 (336 bytes), as tools/p3/mips2c_ee.py translated it */
static int32_t literal_004d1900(void *arg0)
{
    uint64_t R[32] = { 0 };
    float F[32] = { 0 };
    float ACC = 0.0f;
    int FCC = 0;
    uint64_t HI = 0, LO = 0, HI1 = 0, LO1 = 0;
    (void)F; (void)ACC; (void)FCC; (void)HI; (void)LO; (void)HI1; (void)LO1;
    R[28] = EE_GP;
    R[4] = (uint32_t)P4_H2G(arg0);
    R[5] = EE_LW(EE_ADDR(R[4], 12));
    R[2] = EE_S32((uint32_t)0 + 32);
    R[8] = EE_LW(EE_ADDR(R[4], 4));
    R[7] = EE_LW(EE_ADDR(R[4], 8));
    R[6] = EE_LW(EE_ADDR(R[4], 16));
    R[3] = 0 + 0;
    if (R[5] == R[2]) goto L_4d1998;
    R[2] = EE_S32((uint32_t)0 + 8);
    if (R[5] == R[2]) goto L_4d193c;
    R[2] = EE_S32((uint32_t)0 + 4);
    if (R[5] == R[2]) goto L_4d193c;
    R[2] = EE_S32((uint32_t)0 + 2);
    goto L_4d19e4;
L_4d193c:;
    R[10] = EE_LW(EE_ADDR(R[4], 20));
    R[1] = (int64_t)0 < (int64_t)R[7];
    R[5] = EE_LW(EE_ADDR(R[4], 24));
    R[11] = 0 + 0;
    if (R[1] == 0) goto L_4d19e0;
    R[4] = EE_S32((uint32_t)0 + 1);
L_4d1954:;
    R[1] = (int64_t)0 < (int64_t)R[8];
    R[9] = R[10] + 0;
    R[12] = 0 + 0;
    if (R[1] == 0) goto L_4d1a00;
L_4d1968:;
    R[2] = EE_LBU(EE_ADDR(R[9], 0));
    R[2] = EE_S32((uint32_t)R[2] << 2);
    R[2] = EE_S32((uint32_t)R[5] + (uint32_t)R[2]);
    R[2] = EE_LBU(EE_ADDR(R[2], 3));
    R[1] = (int64_t)R[2] < 240;
    if (R[1] == 0) goto L_4d19f0;
    R[1] = (int64_t)R[2] < 16;
    R[3] = R[4] + 0;
    if (R[1] != 0) goto L_4d19f0;
    R[2] = EE_S32((uint32_t)0 + 3);
    goto L_4d1a40;
L_4d1998:;
    R[12] = EE_LW(EE_ADDR(R[4], 20));
    R[1] = (int64_t)0 < (int64_t)R[7];
    R[10] = 0 + 0;
    if (R[1] == 0) goto L_4d19e0;
    R[4] = EE_S32((uint32_t)0 + 1);
    R[5] = EE_S32((uint32_t)0 + 255);
L_4d19b0:;
    R[1] = (int64_t)0 < (int64_t)R[8];
    R[11] = R[12] + 0;
    R[9] = 0 + 0;
    if (R[1] == 0) goto L_4d1a28;
L_4d19c0:;
    R[2] = EE_LBU(EE_ADDR(R[11], 3));
    if (R[2] == R[5]) goto L_4d1a18;
    R[1] = (int64_t)R[2] < 16;
    R[3] = R[4] + 0;
    if (R[1] != 0) goto L_4d1a18;
    R[2] = EE_S32((uint32_t)0 + 3);
    goto L_4d1a40;
L_4d19e0:;
    R[2] = EE_S32((uint32_t)0 + 2);
L_4d19e4:;
    R[4] = EE_S32((uint32_t)0 + 1);
    if (R[3] == 0) R[2] = R[4];
    goto L_4d1a40;
L_4d19f0:;
    R[12] = EE_S32((uint32_t)R[12] + 1);
    R[2] = (int64_t)R[12] < (int64_t)R[8];
    R[9] = EE_S32((uint32_t)R[9] + 1);
    if (R[2] != 0) goto L_4d1968;
L_4d1a00:;
    R[11] = EE_S32((uint32_t)R[11] + 1);
    R[2] = (int64_t)R[11] < (int64_t)R[7];
    R[10] = EE_S32((uint32_t)R[10] + (uint32_t)R[6]);
    if (R[2] != 0) goto L_4d1954;
    goto L_4d19e0;
L_4d1a18:;
    R[9] = EE_S32((uint32_t)R[9] + 1);
    R[2] = (int64_t)R[9] < (int64_t)R[8];
    R[11] = EE_S32((uint32_t)R[11] + 4);
    if (R[2] != 0) goto L_4d19c0;
L_4d1a28:;
    R[10] = EE_S32((uint32_t)R[10] + 1);
    R[2] = (int64_t)R[10] < (int64_t)R[7];
    R[12] = EE_S32((uint32_t)R[12] + (uint32_t)R[6]);
    if (R[2] != 0) goto L_4d19b0;
    goto L_4d19e0;
L_4d1a40:;
    return (int32_t)R[2];
}

typedef struct {
    int32_t flags, width, height, depth, stride;
    uint32_t pixels, palette;
} Image;

static int fails, checked;

static void compare(Image *image, const char *what, long n)
{
    const int32_t want = literal_004d1900(image);
    const int32_t got = func_004d1900(image);
    checked++;
    if (got != want && fails++ < 10) {
        fprintf(stderr, "alpha_scan_test: FAIL %s %ld: depth %d %dx%d stride %d: retail %d, port %d\n", what, n, image->depth,
                image->width, image->height, image->stride, want, got);
    }
}

static uint32_t seed = 12345u;
static uint32_t next(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static uint8_t pick_alpha(uint32_t opaque)
{
    static const uint8_t edges[] = {0, 1, 15, 16, 17, 128, 238, 239, 240, 241, 253, 254};
    if (next() % 1000u < 990u) return (uint8_t)(opaque + next() % (256u - opaque));
    return next() % 2u ? edges[next() % sizeof edges] : (uint8_t)next();
}

/* One random image: texels mostly opaque, the rest of any class; sometimes no texel at all of another class. */
static void random_image(uint8_t *pixels, uint8_t *palette, long n)
{
    static const int32_t depths[] = {32, 32, 32, 8, 8, 8, 4, 4, 4, 16, 24, 0};
    Image image;
    const int32_t depth = depths[next() % (sizeof depths / sizeof depths[0])];
    const int pure = next() % 3u == 0;
    int32_t width = (int32_t)(next() % 70u), height = (int32_t)(next() % 70u);
    int32_t bytes;

    if (next() % 50u == 0) width = -(int32_t)(next() % 5u);
    if (next() % 50u == 0) height = -(int32_t)(next() % 5u);
    bytes = depth == 32 ? 4 * (width > 0 ? width : 0) : (width > 0 ? width : 0);
    image = (Image){0, width, height, depth, bytes + (int32_t)(next() % 3u == 0 ? next() % 9u : 0u), P4_H2G(pixels), P4_H2G(palette)};

    for (int i = 0; i < 256; i++) palette[4 * i + 3] = pure ? (uint8_t)(240u + next() % 16u) : pick_alpha(240);
    for (int32_t y = 0; y < (height > 0 ? height : 0); y++) {
        uint8_t *row = pixels + y * image.stride;
        for (int32_t x = 0; x < image.stride; x++) {
            if (depth == 32) row[x] = (x & 3) == 3 && x / 4 < width ? (pure ? 255 : pick_alpha(255)) : (uint8_t)next();
            else if (depth == 4) row[x] = (uint8_t)(next() % 400u == 0 ? next() : next() % 16u);
            else row[x] = (uint8_t)next();
        }
    }
    /* a rare texel of each class at a random place, so an early stop that skips texels shows */
    if (!pure && width > 0 && height > 0 && next() % 2u) {
        const int32_t x = (int32_t)(next() % (uint32_t)width), y = (int32_t)(next() % (uint32_t)height);
        uint8_t *at = pixels + y * image.stride;
        if (depth == 32) at[4 * x + 3] = pick_alpha(0);
        else if (depth == 8) at[x] = (uint8_t)(next() % 256u);
    }
    compare(&image, "random", n);
}

static int real_images(const char *path, uint8_t *pixels, uint8_t *palette)
{
    FILE *f = fopen(path, "rb");
    int32_t head[4];
    long n = 0;

    if (f == NULL) {
        fprintf(stderr, "alpha_scan_test: cannot open %s\n", path);
        return -1;
    }
    while (fread(head, sizeof head, 1, f) == 1) {
        const size_t bytes = (size_t)head[2] * (size_t)head[3];
        if (bytes > (16u << 20) || fread(palette, 1024, 1, f) != 1 || fread(pixels, 1, bytes, f) != bytes) {
            fprintf(stderr, "alpha_scan_test: %s is cut short at image %ld\n", path, n);
            fclose(f);
            return -1;
        }
        Image image = {0, head[1], head[2], head[0], head[3], P4_H2G(pixels), P4_H2G(palette)};
        compare(&image, "real", n++);
    }
    fclose(f);
    fprintf(stderr, "alpha_scan_test: %ld real images\n", n);
    return 0;
}

int main(int argc, char **argv)
{
    uint8_t *pixels = malloc(16u << 20);
    uint8_t *palette = malloc(1024);

    if (pixels == NULL || palette == NULL) return 1;
    for (long n = 0; n < 200000; n++) random_image(pixels, palette, n);
    if (argc > 1 && real_images(argv[1], pixels, palette) != 0) return 1;
    if (fails != 0) {
        fprintf(stderr, "alpha_scan_test: %d of %d images differ\n", fails, checked);
        return 1;
    }
    fprintf(stderr, "alpha_scan_test: %d images agree\n", checked);
    return 0;
}
