/* cbs_import_test: the CodeBreaker save import (src/platform/memcard/import_cbs.c) on built CBS files, and the miniz tinfl guard against
 * CVE-2018-12913's zero-length Huffman code (third_party/README.md "miniz": the local change from upstream 384a12dea4).
 *
 *   1. a valid CBS (zlib stored block, RC4 framing) imports, file name and bytes intact;
 *   2. a crafted CBS whose deflate stream is a dynamic block with ONE literal code (symbol 0, length 1: allowed by deflate) followed by
 *      the unused bit pattern: the fast lookup entry of that pattern is empty, so tinfl decodes "literal 0 of length 0 bits" and, without
 *      the guard, never consumes another bit. The import must refuse it, and tinfl itself must stop with TINFL_STATUS_FAILED after a few
 *      bytes (unguarded it fills the whole output buffer with zeros first);
 *   3. the same stream through a wrapping 32 KiB dictionary (the zlib-style streaming use): unguarded, tinfl returns HAS_MORE_OUTPUT
 *      forever (the infinite loop of the CVE); guarded it fails on the first call. Bounded to 1000 calls.
 * Exit 0 and "cbs_import_test: ok (N checks)" when every check holds. */
#include "../../../src/platform/memcard/import_cbs.c" /* the static RC4 framing (cbs_crypt) is part of what is tested */
#include "../../../third_party/miniz/miniz_tinfl.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int checks, failures;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void put32(unsigned char *p, uint32_t v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }

static uint32_t adler32(const unsigned char *p, size_t n) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; ++i) { a = (a + p[i]) % 65521u; b = (b + a) % 65521u; }
    return b << 16 | a;
}

/* LSB-first bit writer (deflate order). */
typedef struct Bits { unsigned char *p; size_t n, cap; unsigned acc, have; } Bits;
static void bits_put(Bits *b, unsigned v, unsigned count) {
    for (unsigned i = 0; i < count; ++i) {
        b->acc |= ((v >> i) & 1u) << b->have;
        if (++b->have == 8) { if (b->n < b->cap) b->p[b->n++] = (unsigned char)b->acc; b->acc = 0; b->have = 0; }
    }
}
static void bits_flush(Bits *b) { while (b->have) bits_put(b, 0, 1); }

/* zlib header + the crafted dynamic block + `tail` bytes of 0xff (all "1" bits: the code nobody has) */
static size_t crafted_zlib(unsigned char *out, size_t cap, size_t tail) {
    Bits b = {out, 0, cap, 0, 0};
    bits_put(&b, 0x78, 8); bits_put(&b, 0x01, 8);          /* CMF/FLG: deflate, 32 KiB window, check bits */
    bits_put(&b, 1, 1); bits_put(&b, 2, 2);                /* BFINAL, BTYPE = 2 (dynamic) */
    bits_put(&b, 0, 5); bits_put(&b, 0, 5);                /* HLIT 257, HDIST 1 */
    bits_put(&b, 14, 4);                                   /* HCLEN 18 code length code lengths */
    static const unsigned char order[18] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1};
    for (int i = 0; i < 18; ++i) bits_put(&b, (order[i] == 18 || order[i] == 1) ? 1u : 0u, 3);
    /* code length alphabet {1: "0", 18: "1"}: literal 0 -> 1, 256 zeros (138 + 118), distance 0 -> 1 */
    bits_put(&b, 0, 1);
    bits_put(&b, 1, 1); bits_put(&b, 138 - 11, 7);
    bits_put(&b, 1, 1); bits_put(&b, 118 - 11, 7);
    bits_put(&b, 0, 1);
    bits_put(&b, 0, 1);                                    /* one real literal 0 ("0") */
    bits_flush(&b);
    for (size_t i = 0; i < tail && b.n < cap; ++i) out[b.n++] = 0xff;
    return b.n;
}

/* a CBS file around a zlib stream: 124-byte header, the stream RC4-framed */
static unsigned char *make_cbs(const unsigned char *z, size_t zsize, uint32_t expanded, size_t *size) {
    unsigned char *f = calloc(1, 124 + zsize);
    memcpy(f, "CFU\0", 4);
    put32(f + 8, 124);
    put32(f + 12, expanded);
    put32(f + 16, (uint32_t)zsize);
    memcpy(f + 20, "BASLUS-21621P3F", 15);
    memcpy(f + 124, z, zsize);
    cbs_crypt(f + 124, zsize);
    *size = 124 + zsize;
    return f;
}

static void free_archive(P4SaveArchive *a) { for (size_t i = 0; i < a->count; ++i) free(a->files[i].data); memset(a, 0, sizeof *a); }

int main(void) {
    char why[256];

    /* 1. a valid CBS: one 64-byte record header + 5 bytes of data, as a zlib stored block */
    {
        unsigned char body[64 + 5] = {0};
        put32(body + 16, 5);
        body[20] = 0x10; body[21] = 0x84;                  /* mode: file */
        memcpy(body + 32, "BASLUS-21621P3F", 15);
        memcpy(body + 64, "hello", 5);
        unsigned char z[2 + 5 + sizeof body + 4];
        size_t n = 0;
        z[n++] = 0x78; z[n++] = 0x01;
        z[n++] = 0x01; z[n++] = sizeof body & 0xff; z[n++] = sizeof body >> 8; z[n++] = (unsigned char)~(sizeof body & 0xff); z[n++] = (unsigned char)~(sizeof body >> 8);
        memcpy(z + n, body, sizeof body); n += sizeof body;
        uint32_t ad = adler32(body, sizeof body);
        z[n++] = ad >> 24; z[n++] = ad >> 16; z[n++] = ad >> 8; z[n++] = (unsigned char)ad;
        size_t size;
        unsigned char *cbs = make_cbs(z, n, sizeof body, &size);
        P4SaveArchive a;
        memset(&a, 0, sizeof a);
        int ok = p4save_decode_cbs(cbs, size, &a, why, sizeof why);
        CHECK(ok == 1, "valid CBS refused: %s", why);
        CHECK(ok && a.count == 1 && !strcmp(a.files[0].name, "BASLUS-21621P3F") && a.files[0].size == 5 && !memcmp(a.files[0].data, "hello", 5), "valid CBS content");
        free_archive(&a);
        free(cbs);
    }

    /* 2. the crafted stream through the import, and through tinfl with the import's flags and a 4 MiB output */
    {
        static unsigned char z[1 << 16];
        size_t n = crafted_zlib(z, sizeof z, 60000);
        size_t size;
        unsigned char *cbs = make_cbs(z, n, 4u << 20, &size);
        P4SaveArchive a;
        memset(&a, 0, sizeof a);
        clock_t t0 = clock();
        int ok = p4save_decode_cbs(cbs, size, &a, why, sizeof why);
        double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
        CHECK(ok == 0, "crafted CBS accepted");
        CHECK(a.count == 0, "crafted CBS left files");
        CHECK(secs < 5.0, "crafted CBS took %.1f s", secs);
        printf("cbs_import_test: crafted CBS refused in %.3f s: %s\n", secs, why);
        free_archive(&a);
        free(cbs);

        unsigned char *out = malloc(4u << 20);
        tinfl_decompressor inf;
        tinfl_init(&inf);
        size_t in_size = n, out_size = 4u << 20;
        tinfl_status st = tinfl_decompress(&inf, z, &in_size, out, out, &out_size, TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
        printf("cbs_import_test: non-wrapping tinfl: status %d after %zu output bytes, %zu input bytes\n", (int)st, out_size, in_size);
        CHECK(st == TINFL_STATUS_FAILED, "non-wrapping tinfl status %d (want TINFL_STATUS_FAILED %d)", (int)st, (int)TINFL_STATUS_FAILED);
        CHECK(out_size < 64, "non-wrapping tinfl wrote %zu bytes before stopping", out_size);
        free(out);
    }

    /* 3. the same stream with a wrapping 32 KiB dictionary, as a streaming caller drives it: unguarded this never ends */
    {
        static unsigned char z[1 << 16];
        size_t n = crafted_zlib(z, sizeof z, 60000);
        static unsigned char dict[TINFL_LZ_DICT_SIZE];
        tinfl_decompressor inf;
        tinfl_init(&inf);
        size_t pos = 0, dict_ofs = 0;
        long calls = 0;
        tinfl_status st = TINFL_STATUS_NEEDS_MORE_INPUT;
        for (calls = 0; calls < 1000; ++calls) {
            size_t in_size = n - pos, out_size = TINFL_LZ_DICT_SIZE - dict_ofs;
            st = tinfl_decompress(&inf, z + pos, &in_size, dict, dict + dict_ofs, &out_size, TINFL_FLAG_PARSE_ZLIB_HEADER | (pos + in_size < n ? TINFL_FLAG_HAS_MORE_INPUT : 0));
            pos += in_size;
            dict_ofs = (dict_ofs + out_size) & (TINFL_LZ_DICT_SIZE - 1);
            if (st != TINFL_STATUS_HAS_MORE_OUTPUT) break;
        }
        printf("cbs_import_test: wrapping tinfl: status %d after %ld calls\n", (int)st, calls + 1);
        CHECK(st == TINFL_STATUS_FAILED && calls == 0, "wrapping tinfl: status %d after %ld calls (unguarded: HAS_MORE_OUTPUT for ever)", (int)st, calls + 1);
    }

    if (failures) {
        printf("cbs_import_test: %d of %d checks FAILED\n", failures, checks);
        return 1;
    }
    printf("cbs_import_test: ok (%d checks)\n", checks);
    return 0;
}
