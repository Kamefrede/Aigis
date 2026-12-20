/* A PNG writer with stored (uncompressed) deflate blocks: the replay's read-backs are compared on the PC, size does not matter. */
#include "png.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t crc_table[256];

static void crc_init(void)
{
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}

static uint32_t crc_update(uint32_t crc, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) crc = crc_table[(crc ^ p[i]) & 0xff] ^ (crc >> 8);
    return crc;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

typedef struct { FILE *f; uint32_t crc; } Chunk;

static void chunk_write(Chunk *c, const void *p, size_t n)
{
    fwrite(p, 1, n, c->f);
    c->crc = crc_update(c->crc, p, n);
}

static void chunk_begin(Chunk *c, const char *type, uint32_t length)
{
    uint8_t len[4];
    put32(len, length);
    fwrite(len, 1, 4, c->f);
    c->crc = 0xffffffffu;
    chunk_write(c, type, 4);
}

static void chunk_end(Chunk *c)
{
    uint8_t crc[4];
    put32(crc, c->crc ^ 0xffffffffu);
    fwrite(crc, 1, 4, c->f);
}

/* The zlib stream of stored blocks (65535 bytes at most each), fed a row at a time with its Adler-32 kept as it goes. */
typedef struct { Chunk *c; uint32_t raw, at, left, a, b; } Stored;

static void stored_write(Stored *s, const uint8_t *p, uint32_t n)
{
    while (n > 0) {
        if (s->left == 0) {
            s->left = s->raw - s->at < 65535 ? s->raw - s->at : 65535;
            const uint8_t head[5] = {(uint8_t)(s->at + s->left == s->raw), (uint8_t)s->left, (uint8_t)(s->left >> 8), (uint8_t)~s->left,
                                     (uint8_t)(~s->left >> 8)};
            chunk_write(s->c, head, 5);
        }
        const uint32_t take = n < s->left ? n : s->left;
        chunk_write(s->c, p, take);
        /* zlib's NMAX: the sums of 5552 bytes cannot overflow 32 bits before their remainders are taken, which were two a byte. */
        for (uint32_t i = 0; i < take;) {
            const uint32_t end = take - i < 5552 ? take : i + 5552;
            for (; i < end; i++) {
                s->a += p[i];
                s->b += s->a;
            }
            s->a %= 65521;
            s->b %= 65521;
        }
        s->at += take;
        s->left -= take;
        p += take;
        n -= take;
    }
}

/* A row at a time, through one row's buffer: a whole-image copy is two 2 MB allocations, which a late, full heap refused (boss's fight
 * shot was never written). */
int png_write_opaque(const char *path, const uint8_t *rgba, uint32_t width, uint32_t height, uint32_t strideBytes)
{
    static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    const uint32_t rowBytes = width * 4 + 1;
    const uint32_t raw = rowBytes * height;
    const uint32_t blocks = (raw + 65534) / 65535;
    const uint32_t idat = 2 + raw + blocks * 5 + 4;
    FILE *f = fopen(path, "wb");
    uint8_t header[13];
    uint8_t *row = malloc(rowBytes);
    /* The file is written in buffers of this size, not the Vita newlib's 1 KiB (its __swhatbuf_r takes BUFSIZ, not the file's block size): a
     * shot was a write call to ux0 per kilobyte or so, and each scenario shot froze the game 3 to 5 s on hardware (the render thread writes
     * it, and the game thread waits for the render thread's slot). Without the memory the shot is written as before, slowly. */
    enum { WRITE_BUFFER = 256 * 1024 };
    char *buffer = malloc(WRITE_BUFFER);
    Chunk c = {f, 0};
    Stored z = {&c, raw, 0, 0, 1, 0};

    if (f == NULL || row == NULL) {
        if (f != NULL) fclose(f);
        free(row);
        free(buffer);
        return -1;
    }
    if (buffer != NULL && setvbuf(f, buffer, _IOFBF, WRITE_BUFFER) != 0) {
        free(buffer);
        buffer = NULL;
    }
    crc_init();
    fwrite(signature, 1, 8, f);
    put32(header, width);
    put32(header + 4, height);
    header[8] = 8; header[9] = 6; header[10] = 0; header[11] = 0; header[12] = 0;
    chunk_begin(&c, "IHDR", 13);
    chunk_write(&c, header, 13);
    chunk_end(&c);

    chunk_begin(&c, "IDAT", idat);
    chunk_write(&c, "\x78\x01", 2);
    row[0] = 0;
    for (uint32_t y = 0; y < height; y++) {
        memcpy(row + 1, rgba + (size_t)y * strideBytes, width * 4);
        for (uint32_t x = 0; x < width; x++) row[1 + x * 4 + 3] = 0xff;
        stored_write(&z, row, rowBytes);
    }
    free(row);
    {
        uint8_t adler[4];
        put32(adler, (z.b << 16) | z.a);
        chunk_write(&c, adler, 4);
    }
    chunk_end(&c);
    chunk_begin(&c, "IEND", 0);
    chunk_end(&c);
    const int closed = fclose(f);
    free(buffer);
    return closed;
}
