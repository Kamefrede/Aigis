/* adx_dec_test: the ADX decoder of the movies (src/movie/adx_dec.c) against the PS2 decoder's arithmetic, on streams made here. Needs no disc.
 *
 * The expected samples come from the format's recurrence with the retail coefficients written out as numbers (ADX_GetCoefficient for a 500 Hz cutoff), so
 * a decoder that rounds them (libavcodec's: -3343 at 48 kHz) or drops the scale's plus one fails. Every stream is decoded with the thread in the host's
 * rounding mode and in the game thread's round toward zero: the samples must be the same.
 *
 * Build and run (from the repository root):
 *   cc -O2 -Iinclude -Isrc/movie tools/p3/tests/adx_dec_test.c src/movie/adx_dec.c -lpthread -lm -o adx_dec_test && ./adx_dec_test */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "adx_dec.h"
#include "p4pc/hostmath.h"

#define HEAD 36
#define FRAMES 200 /* 32 samples each */
#define MAX_BYTES (HEAD + (FRAMES + 2) * 2 * 18)

static int failures;

static void check(int ok, const char *what, int rate, int channels)
{
    if (!ok) {
        fprintf(stderr, "adx_dec_test: FAIL %s (%d Hz, %d channels)\n", what, rate, channels);
        failures++;
    }
}

static uint32_t next_random(void)
{
    static uint32_t state = 1;

    state = state * 1103515245u + 12345u;
    return state >> 16;
}

static int header(uint8_t *p, int rate, int channels)
{
    memset(p, 0, HEAD);
    p[0] = 0x80;
    p[3] = HEAD - 4;
    p[4] = 3;
    p[5] = 18;
    p[6] = 4;
    p[7] = (uint8_t)channels;
    p[9] = (uint8_t)(rate >> 16);
    p[10] = (uint8_t)(rate >> 8);
    p[11] = (uint8_t)rate;
    p[16] = 500 >> 8;
    p[17] = 500 & 255;
    p[18] = 3;
    memcpy(p + HEAD - 6, "(c)CRI", 6);
    return HEAD;
}

/* One block of random nibbles, quiet or loud, and the samples it stands for. */
static void block(uint8_t *p, int loud, int c1, int c2, int *y1, int *y2, int16_t *out, int stride)
{
    const int word = (int)(next_random() & (loud ? 0x1fffu : 0xffu));
    int i;

    p[0] = (uint8_t)(word >> 8);
    p[1] = (uint8_t)word;
    for (i = 0; i < 16; i++) p[2 + i] = (uint8_t)next_random();
    for (i = 0; i < 32; i++) {
        const int nibble = i & 1 ? p[2 + i / 2] & 15 : p[2 + i / 2] >> 4;
        int y = (nibble > 7 ? nibble - 16 : nibble) * (word + 1) + ((c1 * *y1 + c2 * *y2) >> 12);

        if (y > 32767) y = 32767;
        if (y < -32768) y = -32768;
        *y2 = *y1;
        *y1 = y;
        out[i * stride] = (int16_t)y;
    }
}

static void stream(int rate, int c1, int c2, int channels, const char *what)
{
    static uint8_t bytes[MAX_BYTES];
    static int16_t want[FRAMES * 32 * 2], got[FRAMES * 32 * 2 + 64];
    int y1[2] = {0, 0}, y2[2] = {0, 0}, size = header(bytes, rate, channels), f, c, at = 0, rc = 0, n;
    P4Adx *a = p4adx_open();

    for (f = 0; f < FRAMES; f++)
        for (c = 0; c < channels; c++, size += 18)
            block(bytes + size, f >= FRAMES / 2, c1, c2, &y1[c], &y2[c], want + f * 32 * channels + c, channels);
    memset(bytes + size, 0, (size_t)(18 * channels)); /* the end frame: no audio */
    bytes[size] = 0x80;
    bytes[size + 1] = 0x01;
    size += 18 * channels;

    while (at < size) { /* in pieces, as the demuxer hands them over */
        int piece = 1 + (int)(next_random() % 700u);

        if (piece > size - at) piece = size - at;
        rc |= p4adx_feed(a, bytes + at, piece);
        at += piece;
    }
    check(rc == 0, "feed", rate, channels);
    check(p4adx_sample_rate(a) == rate && p4adx_channels(a) == channels, "format", rate, channels);
    check(p4adx_total(a) == FRAMES * 32, "length", rate, channels);
    n = p4adx_pull(a, got, FRAMES * 32 + 16);
    check(n == FRAMES * 32 && memcmp(got, want, (size_t)n * (size_t)channels * sizeof *got) == 0, what, rate, channels);
    p4adx_close(a);
}

int main(void)
{
    static const struct { int rate, c1, c2; } kRetail[] = {
        {48000, 7400, -3342}, {44100, 7334, -3283}, {32000, 7034, -3020}, {24000, 6687, -2729}, {22050, 6569, -2634}, {16000, 6048, -2232},
    };
    unsigned i;
    int mode;

    for (mode = 0; mode < 2; mode++) {
        if (mode) p4pc_fpu_ee_mode(); /* the thread's from here on */
        for (i = 0; i < 2 * sizeof kRetail / sizeof kRetail[0]; i++)
            stream(kRetail[i / 2].rate, kRetail[i / 2].c1, kRetail[i / 2].c2, 1 + (int)(i & 1), mode ? "samples, round toward zero" : "samples, round to nearest");
    }
    printf("adx_dec_test: %s\n", failures ? "FAILED" : "ok");
    return failures != 0;
}
