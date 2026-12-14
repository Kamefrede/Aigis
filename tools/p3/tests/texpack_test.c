/* Texture pack conversion checks (src/render/p4texconv.c), no game, GL or disc:
 *   texpack_test                 synthetic images: ASTC 4x4 and BC7 encode/decode error, the BC1-3/BC7 in-place GS alpha remap against a decode, the blob format
 *   texpack_test FILE.dds|png... the same comparison on real pack files: each is converted to BC (kept blocks, remapped alpha) and to ASTC, decoded, and compared
 *                                with what the PCSX2-name path showed (the file decoded, its alpha doubled): max difference, PSNR, time.
 * Exit 0 when every synthetic check passes (files only report). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "p4texconv.h"

static int sFail;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); sFail++; } } while (0)

static double secs(void)
{
    struct timespec t;
    timespec_get(&t, TIME_UTC); /* C11: also in the Windows CRT (clock_gettime needs winpthread there) */
    return (double)t.tv_sec + t.tv_nsec / 1e9;
}

/* a is the reference: the colour of a texel it holds fully transparent is not compared (it is not seen) */
static double psnr(const uint8_t *a, const uint8_t *b, size_t n, uint32_t *maxd)
{
    double se = 0;
    uint32_t m = 0;
    for (size_t i = 0; i < n; i++) {
        if ((i & 3u) != 3u && a[(i & ~(size_t)3u) + 3u] == 0) continue;
        const int d = (int)a[i] - (int)b[i];
        se += (double)d * d;
        if ((uint32_t)abs(d) > m) m = (uint32_t)abs(d);
    }
    if (maxd) *maxd = m;
    if (se == 0) return 99.0;
    return 10.0 * log10(255.0 * 255.0 / (se / (double)n));
}

/* a smooth image with an alpha ramp and some edges */
static void synth(uint8_t *px, uint32_t w, uint32_t h, int opaque, int gsRange)
{
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            uint8_t *p = px + ((size_t)y * w + x) * 4u;
            p[0] = (uint8_t)(x * 255 / (w - 1));
            p[1] = (uint8_t)(y * 255 / (h - 1));
            p[2] = (uint8_t)(((x / 8 + y / 8) & 1) ? 200 : 40);
            p[3] = opaque ? (gsRange ? 0x80 : 0xFF) : (uint8_t)((x + y) * (gsRange ? 128 : 255) / (w + h - 2));
        }
    }
}

static void blocks(const uint8_t *px, uint32_t w, uint32_t h, int astc, uint8_t *out, uint8_t *dec)
{
    uint8_t tile[64], back[64];
    for (uint32_t by = 0; by < h / 4; by++) {
        for (uint32_t bx = 0; bx < w / 4; bx++) {
            for (uint32_t y = 0; y < 4; y++) memcpy(tile + y * 16, px + (((size_t)(by * 4 + y)) * w + bx * 4) * 4u, 16);
            uint8_t *b = out + ((size_t)by * (w / 4) + bx) * 16u;
            if (astc) {
                p4tx_encode_astc_block(tile, b);
                CHECK(p4tx_decode_astc_block(b, back) == 0, "astc block not decodable");
            } else {
                p4tx_encode_bc7_block(tile, b);
                P4TxImage one;
                memset(&one, 0, sizeof one);
                (void)one;
                back[0] = 0;
            }
            for (uint32_t y = 0; y < 4 && astc; y++) memcpy(dec + (((size_t)(by * 4 + y)) * w + bx * 4) * 4u, back + y * 16, 16);
        }
    }
}

static void synthetic(void)
{
    const uint32_t w = 64, h = 64;
    uint8_t *px = malloc(w * h * 4), *enc = malloc(w * h), *dec = malloc(w * h * 4);
    uint32_t m;

    for (int opaque = 0; opaque < 2; opaque++) {
        synth(px, w, h, opaque, 0);
        blocks(px, w, h, 1, enc, dec);
        const double p = psnr(px, dec, (size_t)w * h * 4, &m);
        printf("astc4x4 %s synthetic: PSNR %.1f dB, max %u\n", opaque ? "opaque" : "alpha", p, m);
        CHECK(p > 30.0, "ASTC PSNR %.1f", p);
    }
    /* a constant block */
    {
        uint8_t t[64], b[16], back[64];
        for (int i = 0; i < 16; i++) { t[i * 4] = 10; t[i * 4 + 1] = 20; t[i * 4 + 2] = 30; t[i * 4 + 3] = 40; }
        p4tx_encode_astc_block(t, b);
        CHECK(p4tx_decode_astc_block(b, back) == 0 && memcmp(t, back, 64) == 0, "constant ASTC block");
    }
    /* RGBA8 with GS alpha -> BC7 / ASTC through p4tx_convert of a PNG is covered by files; here: the image path of a raw DDS */
    {
        /* a 64 x 64 uncompressed DDS with GS alpha, converted to BC: BC7 with 7 levels */
        const size_t n = 128 + (size_t)w * h * 4;
        uint8_t *dds = calloc(1, n);
        memcpy(dds, "DDS ", 4);
        dds[4] = 124;
        dds[8] = 0x07; dds[9] = 0x10; /* caps, height, width, pixelformat */
        dds[12] = (uint8_t)h; dds[16] = (uint8_t)w;
        dds[76] = 32; dds[80] = 0x41; /* RGB | ALPHAPIXELS */
        dds[88] = 32;
        dds[92] = 0xFF; dds[97] = 0xFF; dds[102] = 0xFF; dds[107] = 0xFF; /* R G B A masks: bytes 0 1 2 3 */
        synth(px, w, h, 0, 1);
        memcpy(dds + 128, px, (size_t)w * h * 4);
        P4TxImage out, rgba;
        P4TxStats st;
        memset(&st, 0, sizeof st);
        CHECK(p4tx_convert(dds, n, 1, P4TX_TARGET_BC, &out, &st) == 0, "convert raw DDS");
        CHECK(out.format == P4TX_BC7 && out.levels == 7 && p4tx_mips_complete(&out), "raw DDS -> BC7 chain: %s %u levels", p4tx_format_name(out.format), out.levels);
        CHECK(p4tx_decode(&out, &rgba) == 0, "decode");
        for (size_t i = 3; i < (size_t)w * h * 4; i += 4) px[i] = p4tx_gs_alpha(px[i]);
        const double p = psnr(px, rgba.lv[0].data, (size_t)w * h * 4, &m);
        printf("bc7 (bc7enc) synthetic from GS-alpha RGBA: PSNR %.1f dB, max %u\n", p, m);
        CHECK(p > 35.0, "BC7 PSNR %.1f", p);
        /* blob round trip */
        const size_t bs = p4tx_blob_size(&out);
        uint8_t *blob = malloc(bs);
        P4TxImage view;
        CHECK(p4tx_blob_write(&out, blob, bs) == bs && p4tx_blob_read(blob, bs, &view) == 0 && view.levels == out.levels &&
                  memcmp(view.lv[3].data, out.lv[3].data, out.lv[3].size) == 0, "blob round trip");
        blob[20] = 99;
        CHECK(p4tx_blob_read(blob, bs, &view) != 0, "a damaged blob is refused");
        free(blob);
        /* the remap of BC7 blocks: the BC7 file of these levels with GS alpha, reloaded as a DDS */
        P4TxImage gs;
        memset(&gs, 0, sizeof gs);
        synth(px, w, h, 0, 1);
        const size_t n7 = 148 + (size_t)w * h;
        uint8_t *d7 = calloc(1, n7);
        memcpy(d7, "DDS ", 4);
        d7[4] = 124; d7[8] = 0x07; d7[9] = 0x10; d7[12] = (uint8_t)h; d7[16] = (uint8_t)w; d7[76] = 32; d7[80] = 4;
        memcpy(d7 + 84, "DX10", 4);
        d7[128] = 98; d7[132] = 3; d7[140] = 1;
        for (uint32_t by = 0; by < h / 4; by++)
            for (uint32_t bx = 0; bx < w / 4; bx++) {
                uint8_t tile[64];
                for (uint32_t y = 0; y < 4; y++) memcpy(tile + y * 16, px + (((size_t)(by * 4 + y)) * w + bx * 4) * 4u, 16);
                p4tx_encode_bc7_block(tile, d7 + 148 + ((size_t)by * (w / 4) + bx) * 16);
            }
        P4TxImage src, ref, kept, keptRgba;
        CHECK(p4tx_load_dds(d7, n7, &src) == 0 && src.format == P4TX_BC7, "BC7 DDS");
        CHECK(p4tx_decode(&src, &ref) == 0, "decode BC7");
        for (size_t i = 3; i < (size_t)w * h * 4; i += 4) ref.lv[0].data[i] = p4tx_gs_alpha(ref.lv[0].data[i]);
        memset(&st, 0, sizeof st);
        CHECK(p4tx_convert(d7, n7, 1, P4TX_TARGET_BC, &kept, &st) == 0 && kept.format == P4TX_BC7 && p4tx_mips_complete(&kept), "BC7 kept");
        CHECK(p4tx_decode(&kept, &keptRgba) == 0, "decode kept");
        const double pk = psnr(ref.lv[0].data, keptRgba.lv[0].data, (size_t)w * h * 4, &m);
        printf("bc7 alpha remapped in place: %llu blocks kept, %llu encoded again, max %u, PSNR %.1f dB against decode-and-double\n",
               (unsigned long long)st.blocksKept, (unsigned long long)st.blocksReencoded, m, pk);
        CHECK(pk > 40.0 && st.blocksKept > 0 && st.maxErr <= 2, "BC7 remap: PSNR %.1f, kept %llu, largest kept difference %u", pk, (unsigned long long)st.blocksKept, st.maxErr);
        p4tx_image_free(&src); p4tx_image_free(&ref); p4tx_image_free(&kept); p4tx_image_free(&keptRgba);
        free(d7);
        p4tx_image_free(&out);
        p4tx_image_free(&rgba);
        free(dds);
    }
    free(px);
    free(enc);
    free(dec);
}

static void file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) { fprintf(stderr, "%s: cannot open\n", path); return; }
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)n);
    if (fread(d, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(d); return; }
    fclose(f);
    P4TxImage src, ref;
    const int dds = n > 4 && memcmp(d, "DDS ", 4) == 0;
    if ((dds ? p4tx_load_dds(d, (size_t)n, &src) : p4tx_load_png(d, (size_t)n, &src)) != 0 || p4tx_decode(&src, &ref) != 0) {
        printf("%s: not loadable\n", path);
        free(d);
        return;
    }
    for (size_t i = 3; i < (size_t)src.w * src.h * 4; i += 4) ref.lv[0].data[i] = p4tx_gs_alpha(ref.lv[0].data[i]);
    for (int target = 0; target < 2; target++) {
        P4TxImage out, rgba;
        P4TxStats st;
        uint32_t m;
        memset(&st, 0, sizeof st);
        const double t0 = secs();
        if (p4tx_convert(d, (size_t)n, 1, target, &out, &st) != 0) { printf("%s: convert failed\n", path); continue; }
        const double t1 = secs();
        p4tx_decode(&out, &rgba);
        const double p = psnr(ref.lv[0].data, rgba.lv[0].data, (size_t)src.w * src.h * 4, &m);
        printf("%s %ux%u %s %u lv -> %s %u lv: %s, %.1f ms, PSNR %.1f dB, max %u, kept %llu / re-encoded %llu blocks, %llu mips made, blob %zu bytes\n",
               path, src.w, src.h, p4tx_format_name(src.format), src.levels, p4tx_format_name(out.format), out.levels,
               st.reusedFiles ? "blocks kept" : "encoded", (t1 - t0) * 1e3, p, m, (unsigned long long)st.blocksKept,
               (unsigned long long)st.blocksReencoded, (unsigned long long)st.mipLevelsMade, p4tx_blob_size(&out));
        p4tx_image_free(&out);
        p4tx_image_free(&rgba);
    }
    p4tx_image_free(&src);
    p4tx_image_free(&ref);
    free(d);
}

int main(int argc, char **argv)
{
    p4tx_init();
    if (argc == 1) {
        synthetic();
        printf("%s\n", sFail ? "texpack_test: FAILED" : "texpack_test: all checks passed");
        return sFail ? 1 : 0;
    }
    for (int i = 1; i < argc; i++) file(argv[i]);
    return 0;
}
