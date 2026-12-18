/* Sony SPU ADPCM decoder, see vag.h. */
#include "vag.h"

/* Filter pairs (the previous sample's weight, the one before's), in 1/64. */
static const int32_t vag_f0[5] = {0, 60, 115, 98, 122};
static const int32_t vag_f1[5] = {0, 0, -52, -55, -60};

static inline int32_t vag_sample(int nib, int shift, int32_t f0, int32_t f1, int32_t h1, int32_t h2)
{
    int32_t s = (int16_t)(nib << 12) >> shift;

    s += (h1 * f0 + h2 * f1 + 32) >> 6;
    return s > 32767 ? 32767 : s < -32768 ? -32768 : s;
}

/* One block with the given history: the 28 samples in out, and h1, h2 (the previous sample and the one before) updated. */
static void vag_block(const uint8_t block[16], int32_t *h1, int32_t *h2, int16_t out[28])
{
    int shift = block[0] & 15;
    int filter = block[0] >> 4;
    int32_t f0;
    int32_t f1;
    int32_t a = *h1;
    int32_t b = *h2;
    int i;

    if (filter > 4) {
        filter = 4;
    }
    if (shift > 12) {
        shift = 9;
    }
    f0 = vag_f0[filter];
    f1 = vag_f1[filter];
    /* the history in locals, two samples per byte: through h1 and h2 (which may alias out) the compiler reloads and stores it every sample */
    for (i = 0; i < P4VAG_BLOCK_SAMPLES / 2; i++) {
        const int byte = block[2 + i];

        b = vag_sample(byte & 15, shift, f0, f1, a, b);
        out[2 * i] = (int16_t)b;
        a = vag_sample(byte >> 4, shift, f0, f1, b, a);
        out[2 * i + 1] = (int16_t)a;
    }
    *h1 = a;
    *h2 = b;
}

uint32_t p4vag_scan(const uint8_t *src, size_t max_bytes, P4VagInfo *info)
{
    uint32_t frames = 0;
    uint32_t loop_start = 0;
    int has_loop = 0;
    size_t off = 0;

    while (off + P4VAG_BLOCK_BYTES <= max_bytes) {
        const int flags = src[off + 1];

        if (flags & P4VAG_FLAG_LOOP_START) {
            loop_start = frames;
        }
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

void p4vag_decode_to(P4VagCursor *c, int16_t *dst, uint32_t upto)
{
    while (c->frames < upto) {
        vag_block(c->src + c->frames / P4VAG_BLOCK_SAMPLES * P4VAG_BLOCK_BYTES, &c->h1, &c->h2, dst + c->frames);
        c->frames += P4VAG_BLOCK_SAMPLES;
    }
}
