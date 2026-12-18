/* Sony SPU ADPCM ("VAG") decoder.
 *
 * Data is a run of 16-byte blocks, each 28 samples: byte 0 holds the shift (low nibble) and the
 * filter index 0..4 (high nibble), byte 1 the flags, bytes 2..15 the 4-bit samples, low nibble
 * first. Flags: bit 0 end of the sound, bit 1 repeat (jump to the loop start at the end block),
 * bit 2 loop start. The IOP sound driver stores sample banks (.bd) as consecutive VAGs, each
 * ending on a block with the end bit. */
#ifndef P4PC_VAG_H
#define P4PC_VAG_H

#include <stddef.h>
#include <stdint.h>

#define P4VAG_BLOCK_BYTES 16
#define P4VAG_BLOCK_SAMPLES 28

#define P4VAG_FLAG_END 0x01
#define P4VAG_FLAG_REPEAT 0x02
#define P4VAG_FLAG_LOOP_START 0x04

typedef struct P4VagInfo {
    uint32_t frames;     /* decoded samples */
    uint32_t loop_start; /* first sample of the loop, valid when has_loop */
    int has_loop;        /* the end block repeats */
    uint32_t bytes;      /* bytes consumed, including the end block */
} P4VagInfo;

/* Walks the blocks from src to an end block or max_bytes, reading only their flags. Returns the
 * sample count. */
uint32_t p4vag_scan(const uint8_t *src, size_t max_bytes, P4VagInfo *info);

/* A decode in steps: the blocks of src decoded so far and the history after them. It starts with
 * frames and the history at zero, as the SPU does at the start of a voice. */
typedef struct P4VagCursor {
    const uint8_t *src;
    uint32_t frames; /* samples decoded so far, whole blocks */
    int32_t h1, h2;
} P4VagCursor;

/* Decodes the next blocks into dst (indexed from the first sample) until at least upto samples are
 * decoded. upto must not pass the scanned sample count. */
void p4vag_decode_to(P4VagCursor *c, int16_t *dst, uint32_t upto);

#endif
