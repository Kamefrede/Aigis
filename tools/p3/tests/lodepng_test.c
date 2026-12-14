/* lodepng_test: the two LodePNG fixes of the 95678a980e pin (third_party/README.md), on PNGs built here, with the decode-only build
 * the texture packs use (no encoder, disk or C++ API).
 *
 *   1. upstream 95678a980e (lodepng issue 238): a raw DEFLATE stream that ends with an empty stored block (`01 00 00 ff ff`, how Go's
 *      compress/flate ends every stream) inflates; 20261006's lodepng_inflate refused it with error 52 when the block's LEN/NLEN were
 *      the last four input bytes. A PNG is not affected (its Adler-32 trailer follows the deflate data): a PNG ending in such a block
 *      decodes with both versions, and is checked here too;
 *   2. upstream 7735153f54: after a failed decode the output pointer is freed and NULL (20261006 left the buffer allocated: a leak per
 *      bad PNG for a caller that, reasonably, frees only on success);
 *   3. a normal stored-block PNG decodes to the same pixels (nothing else moved).
 * Exit 0 and "lodepng_test: ok (N checks)". Build: cc -DLODEPNG_NO_COMPILE_ENCODER -DLODEPNG_NO_COMPILE_DISK -DLODEPNG_NO_COMPILE_CPP
 *   tools/p3/tests/lodepng_test.c third_party/lodepng/lodepng.c */
#include "../../../third_party/lodepng/lodepng.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t crc_table[256];
static uint32_t crc32_of(const unsigned char *p, size_t n) {
    if (!crc_table[1]) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            crc_table[i] = c;
        }
    }
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; ++i) c = crc_table[(c ^ p[i]) & 255] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

static uint32_t adler32(const unsigned char *p, size_t n) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; ++i) { a = (a + p[i]) % 65521u; b = (b + a) % 65521u; }
    return b << 16 | a;
}

static void be32(unsigned char *p, uint32_t v) { p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v; }

static size_t chunk(unsigned char *out, const char *type, const unsigned char *data, size_t n) {
    be32(out, (uint32_t)n);
    memcpy(out + 4, type, 4);
    if (n) memcpy(out + 8, data, n);
    be32(out + 8 + n, crc32_of(out + 4, n + 4));
    return n + 12;
}

/* A 4x2 RGBA PNG; its IDAT holds the filtered rows in one stored deflate block, then (empty_final) an empty FINAL stored block.
 * Without empty_final the first block is the final one. */
static size_t make_png(unsigned char *out, const unsigned char *rgba, int empty_final, int filter0) {
    enum { W = 4, H = 2, ROW = 1 + W * 4, RAW = ROW * H };
    unsigned char raw[RAW], z[2 + 5 + RAW + 5 + 4], ihdr[13];
    for (int y = 0; y < H; ++y) { raw[y * ROW] = 0; memcpy(raw + y * ROW + 1, rgba + y * W * 4, W * 4); }
    raw[0] = (unsigned char)filter0;
    size_t n = 0;
    z[n++] = 0x78; z[n++] = 0x01;
    z[n++] = empty_final ? 0x00 : 0x01;                    /* BFINAL, BTYPE 00 (stored), padding */
    z[n++] = RAW & 0xff; z[n++] = RAW >> 8; z[n++] = (unsigned char)~(RAW & 0xff); z[n++] = (unsigned char)~(RAW >> 8);
    memcpy(z + n, raw, RAW); n += RAW;
    if (empty_final) { z[n++] = 0x01; z[n++] = 0; z[n++] = 0; z[n++] = 0xff; z[n++] = 0xff; }
    be32(z + n, adler32(raw, RAW)); n += 4;
    static const unsigned char sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    size_t o = 0;
    memcpy(out, sig, 8); o += 8;
    be32(ihdr, W); be32(ihdr + 4, H); ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = ihdr[11] = ihdr[12] = 0;
    o += chunk(out + o, "IHDR", ihdr, 13);
    o += chunk(out + o, "IDAT", z, n);
    o += chunk(out + o, "IEND", NULL, 0);
    return o;
}

int main(void) {
    unsigned char rgba[4 * 2 * 4];
    for (size_t i = 0; i < sizeof rgba; ++i) rgba[i] = (unsigned char)(i * 37 + 11);
    unsigned char png[256];

    /* 3. the plain PNG */
    {
        size_t n = make_png(png, rgba, 0, 0);
        unsigned char *out = NULL;
        unsigned w = 0, h = 0, err = lodepng_decode32(&out, &w, &h, png, n);
        CHECK(err == 0, "plain PNG: error %u (%s)", err, lodepng_error_text(err));
        CHECK(!err && w == 4 && h == 2 && !memcmp(out, rgba, sizeof rgba), "plain PNG pixels");
        free(out);
    }
    /* 1. raw inflate of streams that end with an empty stored block (lodepng issue 238's vectors), then a PNG built that way */
    {
        static const unsigned char empty[] = {0x01, 0x00, 0x00, 0xff, 0xff};
        static const unsigned char go[] = {0xca, 0x48, 0xcd, 0xc9, 0xc9, 0x57, 0x40, 0x26, 0xcb, 0xf3, 0x8b, 0x72, 0x52, 0x00, 0x01, 0x00, 0x00, 0xff, 0xff};
        unsigned char *out = NULL;
        size_t outsize = 0;
        unsigned err = lodepng_inflate(&out, &outsize, empty, sizeof empty, &lodepng_default_decompress_settings);
        printf("lodepng_test: raw 01 00 00 ff ff: error %u, %zu bytes\n", err, outsize);
        CHECK(err == 0 && outsize == 0, "raw empty stored block: error %u (%s), %zu bytes", err, lodepng_error_text(err), outsize);
        free(out);
        out = NULL;
        outsize = 0;
        err = lodepng_inflate(&out, &outsize, go, sizeof go, &lodepng_default_decompress_settings);
        printf("lodepng_test: Go compress/flate stream: error %u, %zu bytes\n", err, outsize);
        CHECK(err == 0 && outsize == 23 && !memcmp(out, "hello hello hello world", 23), "Go flate stream: error %u (%s)", err, lodepng_error_text(err));
        free(out);
    }
    {
        size_t n = make_png(png, rgba, 1, 0);
        unsigned char *out = NULL;
        unsigned w = 0, h = 0, err = lodepng_decode32(&out, &w, &h, png, n);
        printf("lodepng_test: PNG ending in an empty final stored block: error %u (%s)\n", err, err ? lodepng_error_text(err) : "none");
        CHECK(err == 0, "empty final stored block: error %u (%s)", err, lodepng_error_text(err));
        CHECK(!err && w == 4 && h == 2 && !memcmp(out, rgba, sizeof rgba), "empty final stored block pixels");
        free(out);
    }
    /* 2. a failed decode frees its output: a well-formed file whose first row has filter type 5 (there are 0-4), so the decode fails in
     *    unfiltering, after the image buffer was allocated */
    {
        size_t n = make_png(png, rgba, 0, 5);
        unsigned char *out = (unsigned char *)1;            /* anything: the decoder must leave NULL on failure */
        unsigned w = 0, h = 0, err = lodepng_decode32(&out, &w, &h, png, n);
        printf("lodepng_test: filter type 5: error %u (%s), output %s\n", err, err ? lodepng_error_text(err) : "none", out ? "left allocated" : "NULL");
        CHECK(err != 0, "corrupt PNG decoded");
        CHECK(out == NULL, "failed decode left its output allocated");
        if (out && out != (unsigned char *)1) free(out);
    }
    if (failures) {
        printf("lodepng_test: %d of %d checks FAILED\n", failures, checks);
        return 1;
    }
    printf("lodepng_test: ok (%d checks)\n", checks);
    return 0;
}
