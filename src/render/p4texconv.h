/* Texture pack conversion (docs/p3/TEXTURE-REPLACE.md "Native packs"): pure CPU code, no GL, no files, no threads of its own.
 *
 *  - source images: DDS (BC1/BC2/BC3/BC7 or 32-bit uncompressed, the blocks kept as they are) and PNG (RGBA8);
 *  - the GS alpha convention of PCSX2 packs (0x80 = opaque) turned into the port's (0xFF = opaque), inside BC blocks where that is exact enough
 *    (checked block by block against a decode; a block that is not is encoded again);
 *  - complete mip chains, BC7 encoding (bc7enc, MIT / public domain) and ASTC 4x4 encoding (this file's own small encoder);
 *  - the native blob format (`.p4tx`): one texture, its format, its levels.
 * Thread-safe: every function works on the caller's buffers only (p4tx_init once first). */
#ifndef P4TEXCONV_H
#define P4TEXCONV_H

#include <stddef.h>
#include <stdint.h>

enum P4TxFormat {
    P4TX_NONE = 0,
    P4TX_RGBA8 = 1, /* 4 bytes per texel, R G B A */
    P4TX_BC1 = 2,   /* DXT1, 8 bytes per 4x4 block */
    P4TX_BC2 = 3,   /* DXT3, 16 bytes per block */
    P4TX_BC3 = 4,   /* DXT5, 16 bytes per block */
    P4TX_BC7 = 5,   /* BPTC unorm, 16 bytes per block */
    P4TX_ASTC4 = 6, /* ASTC 4x4 LDR, 16 bytes per block */
    P4TX_FORMATS
};

/* What a conversion produces: BC (desktop GPUs), ASTC 4x4 (phones), or plain RGBA8 (a GPU with neither). */
enum P4TxTarget { P4TX_TARGET_BC = 0, P4TX_TARGET_ASTC = 1, P4TX_TARGET_RGBA = 2 };

#define P4TX_MAX_LEVELS 16

typedef struct P4TxLevel {
    uint32_t w, h;
    size_t size;
    uint8_t *data;
} P4TxLevel;

typedef struct P4TxImage {
    uint32_t format; /* enum P4TxFormat */
    uint32_t w, h, levels;
    P4TxLevel lv[P4TX_MAX_LEVELS];
} P4TxImage;

/* Counters of one or more conversions (added to). */
typedef struct P4TxStats {
    uint64_t files, reusedFiles, reencodedFiles, failed;
    uint64_t blocksKept, blocksReencoded;  /* BC blocks whose alpha was changed in place / encoded again from the decode */
    uint64_t mipLevelsMade;                /* levels the source did not have */
    uint64_t texelsEncoded;                /* texels that went through an encoder (BC7 or ASTC) */
    uint32_t maxErr;                       /* the largest per-channel difference of a kept block against the decoded-and-doubled source */
} P4TxStats;

void p4tx_init(void); /* the encoders' tables (once, before any thread converts) */
void p4tx_image_free(P4TxImage *img);
size_t p4tx_level_size(uint32_t format, uint32_t w, uint32_t h);
const char *p4tx_format_name(uint32_t format);
/* 1 when the full chain down to 1 x 1 is there. */
int p4tx_mips_complete(const P4TxImage *img);

/* The GS alpha of a pack image (0..0x80 = 0..1) as the port holds alpha: a >= 0x80 -> 0xFF, else a * 2 (what the PCSX2-name path did texel by texel). */
static inline uint8_t p4tx_gs_alpha(uint8_t a) { return a >= 0x80u ? 0xFFu : (uint8_t)(a * 2u); }

/* Parses a DDS into an image in its own format (blocks / texels copied, levels as the file has them). 0, or -1 for a format it does not take. */
int p4tx_load_dds(const uint8_t *data, size_t size, P4TxImage *out);
/* Decodes a PNG into one RGBA8 level. 0 or -1. */
int p4tx_load_png(const uint8_t *data, size_t size, P4TxImage *out);

/* Converts a pack file (DDS or PNG bytes; `gsAlpha` = the pack keeps PCSX2's alpha range) into a GPU-ready image for `target` with the whole mip chain.
 * BC targets keep BC1/2/3/7 blocks (alpha remapped in place when it stays within 2 of the decoded source, else the block / file is encoded as BC7);
 * PNG and uncompressed DDS become BC7. ASTC and RGBA targets decode everything first. 0, or -1 (stats->failed counted). */
int p4tx_convert(const uint8_t *file, size_t size, int gsAlpha, int target, P4TxImage *out, P4TxStats *stats);

/* Decodes any image to RGBA8 levels (a GPU without the format). 0 or -1. */
int p4tx_decode(const P4TxImage *in, P4TxImage *out);

/* Encoders, exposed for the tests: one 4x4 block of RGBA8 texels (row-major) to 16 bytes. */
void p4tx_encode_bc7_block(const uint8_t texels[64], uint8_t out[16]);
void p4tx_encode_astc_block(const uint8_t texels[64], uint8_t out[16]);
/* A reference decoder for the two block modes and the constant block p4tx_encode_astc_block writes (tests); 0, or -1 for any other block. */
int p4tx_decode_astc_block(const uint8_t in[16], uint8_t texels[64]);

/* The blob file (`.p4tx`, little endian): "P4TX", version 1, format, width, height, levels, flags, then per level its byte size, then the levels.
 * p4tx_blob_size / p4tx_blob_write write it into a caller buffer; p4tx_blob_read points an image's levels into the caller's buffer (no copy, do not free them:
 * p4tx_blob_read sets `levels` but the data pointers belong to `buf`). */
#define P4TX_BLOB_VERSION 1u
size_t p4tx_blob_size(const P4TxImage *img);
size_t p4tx_blob_write(const P4TxImage *img, uint8_t *buf, size_t cap);
int p4tx_blob_read(const uint8_t *buf, size_t size, P4TxImage *view);

#endif
