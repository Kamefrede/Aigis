/* The VAG decode in steps (src/platform/sound/vag.c: p4vag_scan, then p4vag_decode_to as the mixer reaches each part) against
 * the whole-sample decode it replaces (ref_decode, the decoder before the change, kept verbatim). Random VAGs cover every
 * shift and filter byte (the out-of-range ones clamp), loop and repeat flags, samples that end at max_bytes without an end
 * block, and step sizes from one sample to the whole sample. Every file argument is read as a sample bank (.bd: VAGs back
 * to back) and each of its VAGs is checked the same way. Samples, frame count, loop start, loop flag and bytes must match.
 *
 * Build and run (from the repository root):
 *   clang -O1 -Isrc/platform/sound tools/p3/tests/vag_decode_test.c src/platform/sound/vag.c -o vag_decode_test && ./vag_decode_test [BANK.bd ...]
 * Exit 0 = passes, 1 = a check failed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vag.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "vag_decode_test: FAIL %s (line %d)\n", #c, __LINE__); fails++; } } while (0)

static const int32_t ref_f0[5] = {0, 60, 115, 98, 122};
static const int32_t ref_f1[5] = {0, 0, -52, -55, -60};

static void ref_block(const uint8_t block[16], int32_t *h1, int32_t *h2, int16_t out[28])
{
    int shift = block[0] & 15;
    int filter = block[0] >> 4;
    int i;

    if (filter > 4) {
        filter = 4;
    }
    if (shift > 12) {
        shift = 9;
    }
    for (i = 0; i < P4VAG_BLOCK_SAMPLES; i++) {
        int nib = (block[2 + (i >> 1)] >> ((i & 1) * 4)) & 15;
        int32_t s = (int16_t)(nib << 12) >> shift;

        s += (*h1 * ref_f0[filter] + *h2 * ref_f1[filter] + 32) >> 6;
        if (s > 32767) {
            s = 32767;
        } else if (s < -32768) {
            s = -32768;
        }
        out[i] = (int16_t)s;
        *h2 = *h1;
        *h1 = s;
    }
}

static uint32_t ref_decode(const uint8_t *src, size_t max_bytes, int16_t *dst, P4VagInfo *info)
{
    int32_t h1 = 0;
    int32_t h2 = 0;
    uint32_t frames = 0;
    uint32_t loop_start = 0;
    int has_loop = 0;
    size_t off = 0;

    while (off + P4VAG_BLOCK_BYTES <= max_bytes) {
        const uint8_t *b = src + off;
        int flags = b[1];

        if (flags & P4VAG_FLAG_LOOP_START) {
            loop_start = frames;
        }
        ref_block(b, &h1, &h2, dst + frames);
        frames += P4VAG_BLOCK_SAMPLES;
        off += P4VAG_BLOCK_BYTES;
        if (flags & P4VAG_FLAG_END) {
            has_loop = (flags & P4VAG_FLAG_REPEAT) != 0;
            break;
        }
    }
    info->frames = frames;
    info->loop_start = loop_start;
    info->has_loop = has_loop;
    info->bytes = (uint32_t)off;
    return frames;
}

static uint32_t rng = 12345u;

static uint32_t next_rand(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

/* Checks one VAG at src; returns the bytes it took (0 when none). */
static size_t check_vag(const uint8_t *src, size_t max_bytes)
{
    const uint32_t cap = (uint32_t)(max_bytes / P4VAG_BLOCK_BYTES) * P4VAG_BLOCK_SAMPLES;
    int16_t *want = malloc(((size_t)cap + 1) * sizeof(int16_t));
    int16_t *got = malloc(((size_t)cap + 1) * sizeof(int16_t));
    P4VagInfo ref = {0};
    P4VagInfo info = {0};
    P4VagCursor c = {0};
    uint32_t n;

    if (want == NULL || got == NULL) {
        fprintf(stderr, "vag_decode_test: out of memory\n");
        exit(1);
    }
    n = ref_decode(src, max_bytes, want, &ref);
    CHECK(p4vag_scan(src, max_bytes, &info) == n);
    CHECK(info.frames == ref.frames && info.loop_start == ref.loop_start && info.has_loop == ref.has_loop && info.bytes == ref.bytes);
    c.src = src;
    while (c.frames < n) {
        const uint32_t step = next_rand() % 4 == 0 ? 1u + next_rand() % 3u : 1u + next_rand() % 700u;
        const uint32_t upto = c.frames + step > n ? n : c.frames + step;

        p4vag_decode_to(&c, got, upto);
        CHECK(c.frames >= upto && c.frames <= n);
        p4vag_decode_to(&c, got, upto);
    }
    CHECK(memcmp(want, got, (size_t)n * sizeof(int16_t)) == 0);
    free(want);
    free(got);
    return ref.bytes;
}

static void random_vags(int count)
{
    uint8_t buf[16 * 400];
    int k;

    for (k = 0; k < count; k++) {
        const size_t blocks = 1 + next_rand() % 400;
        const int ends = next_rand() % 8 != 0; /* else the sample runs to max_bytes with no end block */
        size_t b;
        size_t i;

        for (i = 0; i < blocks * 16; i++) {
            buf[i] = (uint8_t)next_rand();
        }
        for (b = 0; b < blocks; b++) {
            uint8_t flags = 0;

            if (next_rand() % 50 == 0) {
                flags |= P4VAG_FLAG_LOOP_START;
            }
            if (ends && b == blocks - 1) {
                flags |= P4VAG_FLAG_END | (next_rand() % 2 ? P4VAG_FLAG_REPEAT : 0);
            }
            if (k % 3 == 0) {
                buf[b * 16] = (uint8_t)(next_rand() % 5 << 4 | next_rand() % 13); /* in-range headers only */
            }
            buf[b * 16 + 1] = flags;
        }
        check_vag(buf, blocks * 16);
    }
}

static int check_bank(const char *path)
{
    FILE *f = fopen(path, "rb");
    uint8_t *data;
    long size;
    size_t off = 0;
    int vags = 0;

    if (f == NULL || fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "vag_decode_test: cannot read %s\n", path);
        return 1;
    }
    data = malloc((size_t)size + 1);
    if (data == NULL || fread(data, 1, (size_t)size, f) != (size_t)size) {
        fprintf(stderr, "vag_decode_test: cannot read %s\n", path);
        fclose(f);
        return 1;
    }
    fclose(f);
    while (off + P4VAG_BLOCK_BYTES <= (size_t)size) {
        const size_t used = check_vag(data + off, (size_t)size - off);

        if (used == 0) {
            break;
        }
        off += used;
        vags++;
    }
    printf("vag_decode_test: %s: %d VAGs, %zu bytes\n", path, vags, off);
    free(data);
    return 0;
}

int main(int argc, char **argv)
{
    int i;

    random_vags(3000);
    for (i = 1; i < argc; i++) {
        fails += check_bank(argv[i]);
    }
    if (fails != 0) {
        fprintf(stderr, "vag_decode_test: %d failures\n", fails);
        return 1;
    }
    printf("vag_decode_test: PASS\n");
    return 0;
}
