/* Texture pack conversion: p4texconv.h. No GL, no files, no globals written after p4tx_init.
 *
 * GS alpha inside BC blocks. A PCSX2 pack stores alpha in the GS range (0x80 = opaque); the port's textures hold it doubled
 * (p4tx_gs_alpha). Rather than decoding and encoding a BC block again (slow, and a second lossy step), the alpha endpoints of the
 * block are changed in place: BC1 needs nothing (its alpha is 0 or 0xFF), BC2 doubles its 4-bit values, BC3 doubles its two endpoints,
 * BC7 doubles the alpha endpoints of modes 4-7 (or, for a rotated mode 4/5 block, the colour channel that becomes alpha). The
 * interpolated values then double with them. Each changed block is decoded and compared with the source block decoded and doubled
 * texel by texel; a block more than 2 off in any channel is encoded again from that decode (BC7), or, for BC1-3, the whole file is.
 *
 * The ASTC 4x4 encoder is deliberately small (and fast enough to run on a phone): a constant block for a single colour, else one
 * partition, endpoints along the principal axis refined by least squares, RGB direct endpoints (CEM 8) with 3-bit weights for opaque
 * blocks and RGBA direct endpoints (CEM 12) with 2-bit weights otherwise, every endpoint 8 bits (no integer-sequence trits/quints). */
#include "p4texconv.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "p4content_mips.h"
#define BCDEC_STATIC
#define BCDEC_IMPLEMENTATION
#include "bcdec/bcdec.h"
#include "bc7enc/bc7enc.h"
#define LODEPNG_NO_COMPILE_ENCODER
#define LODEPNG_NO_COMPILE_DISK
#define LODEPNG_NO_COMPILE_CPP
#include "lodepng/lodepng.h"

#define TOL 2 /* the largest per-channel difference a kept BC block may have against the decoded-and-doubled source */

static bc7enc_compress_block_params sBc7Params;

void p4tx_init(void)
{
    static int done;
    if (done) {
        return;
    }
    bc7enc_compress_block_init();
    memset(&sBc7Params, 0, sizeof sBc7Params);
    sBc7Params.m_max_partitions_mode = BC7ENC_MAX_PARTITIONS1;
    sBc7Params.m_try_least_squares = BC7ENC_TRUE;
    sBc7Params.m_mode_partition_estimation_filterbank = BC7ENC_TRUE;
    sBc7Params.m_uber_level = 0;
    sBc7Params.m_use_mode5_for_alpha = BC7ENC_TRUE;
    sBc7Params.m_use_mode7_for_alpha = BC7ENC_TRUE;
    sBc7Params.m_perceptual = BC7ENC_FALSE;
    sBc7Params.m_weights[0] = sBc7Params.m_weights[1] = sBc7Params.m_weights[2] = sBc7Params.m_weights[3] = 1;
    done = 1;
}

const char *p4tx_format_name(uint32_t f)
{
    static const char *const n[] = {"none", "rgba8", "bc1", "bc2", "bc3", "bc7", "astc4x4"};
    return f < P4TX_FORMATS ? n[f] : "?";
}

static int isBlock(uint32_t f) { return f >= P4TX_BC1 && f <= P4TX_ASTC4; }

size_t p4tx_level_size(uint32_t f, uint32_t w, uint32_t h)
{
    if (f == P4TX_RGBA8) {
        return (size_t)w * h * 4u;
    }
    if (!isBlock(f)) {
        return 0;
    }
    return (size_t)((w + 3u) / 4u) * ((h + 3u) / 4u) * (f == P4TX_BC1 ? 8u : 16u);
}

void p4tx_image_free(P4TxImage *img)
{
    for (uint32_t i = 0; i < img->levels && i < P4TX_MAX_LEVELS; i++) {
        free(img->lv[i].data);
    }
    memset(img, 0, sizeof *img);
}

static uint32_t chainLength(uint32_t w, uint32_t h)
{
    uint32_t n = 1;
    while (w > 1 || h > 1) {
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
        n++;
    }
    return n;
}

int p4tx_mips_complete(const P4TxImage *img)
{
    return img->levels >= chainLength(img->w, img->h);
}

static int addLevel(P4TxImage *img, uint32_t w, uint32_t h)
{
    if (img->levels >= P4TX_MAX_LEVELS) {
        return -1;
    }
    P4TxLevel *l = &img->lv[img->levels];
    l->w = w;
    l->h = h;
    l->size = p4tx_level_size(img->format, w, h);
    l->data = malloc(l->size ? l->size : 1);
    if (l->data == NULL) {
        return -1;
    }
    img->levels++;
    return 0;
}

/* ---- sources ---- */

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

static uint32_t maskShift(uint32_t m)
{
    uint32_t s = 0;
    if (m == 0) return 0;
    while (!(m & 1u)) { m >>= 1; s++; }
    return s;
}

int p4tx_load_dds(const uint8_t *d, size_t n, P4TxImage *out)
{
    memset(out, 0, sizeof *out);
    if (n < 128 || memcmp(d, "DDS ", 4) != 0) return -1;
    const uint32_t flags = rd32(d + 8), h = rd32(d + 12), w = rd32(d + 16);
    uint32_t mips = (flags & 0x20000u) ? rd32(d + 28) : 1u;
    const uint32_t pfFlags = rd32(d + 80), fourcc = rd32(d + 84), bitcount = rd32(d + 88);
    const uint32_t rm = rd32(d + 92), gm = rd32(d + 96), bm = rd32(d + 100), am = rd32(d + 104);
    size_t off = 128;
    uint32_t fmt = 0;
    int dx10rgba = 0;

    if (w == 0 || h == 0 || w > 16384 || h > 16384) return -1;
    if (mips == 0) mips = 1;
    if (mips > P4TX_MAX_LEVELS) mips = P4TX_MAX_LEVELS;
    if (pfFlags & 4u) {
        if (fourcc == 0x31545844u) fmt = P4TX_BC1;                                  /* DXT1 */
        else if (fourcc == 0x32545844u || fourcc == 0x33545844u) fmt = P4TX_BC2;    /* DXT2/3 */
        else if (fourcc == 0x34545844u || fourcc == 0x35545844u) fmt = P4TX_BC3;    /* DXT4/5 */
        else if (fourcc == 0x30315844u) {                                           /* DX10 */
            if (n < 148) return -1;
            const uint32_t f = rd32(d + 128);
            off = 148;
            if (f == 71 || f == 72) fmt = P4TX_BC1;
            else if (f == 74 || f == 75) fmt = P4TX_BC2;
            else if (f == 77 || f == 78) fmt = P4TX_BC3;
            else if (f == 98 || f == 99) fmt = P4TX_BC7;
            else if (f == 28 || f == 29) { fmt = P4TX_RGBA8; dx10rgba = 1; }
            else return -1;
        } else {
            return -1;
        }
    } else if ((pfFlags & 0x40u) && bitcount == 32) {
        fmt = P4TX_RGBA8;
    } else {
        return -1;
    }
    out->format = fmt;
    out->w = w;
    out->h = h;
    uint32_t lw = w, lh = h;
    for (uint32_t m = 0; m < mips; m++) {
        const size_t sz = p4tx_level_size(fmt, lw, lh);
        if (off + sz > n) break;
        if (addLevel(out, lw, lh) != 0) { p4tx_image_free(out); return -1; }
        uint8_t *dst = out->lv[out->levels - 1].data;
        if (fmt != P4TX_RGBA8 || dx10rgba) {
            memcpy(dst, d + off, sz);
        } else {
            for (size_t i = 0; i < (size_t)lw * lh; i++) {
                const uint32_t p = rd32(d + off + i * 4u);
                dst[i * 4 + 0] = (uint8_t)((p & rm) >> maskShift(rm));
                dst[i * 4 + 1] = (uint8_t)((p & gm) >> maskShift(gm));
                dst[i * 4 + 2] = (uint8_t)((p & bm) >> maskShift(bm));
                dst[i * 4 + 3] = am ? (uint8_t)((p & am) >> maskShift(am)) : 0x80u;
            }
        }
        off += sz;
        if (lw == 1 && lh == 1) break;
        lw = lw > 1 ? lw / 2 : 1;
        lh = lh > 1 ? lh / 2 : 1;
    }
    if (out->levels == 0) return -1;
    return 0;
}

int p4tx_load_png(const uint8_t *data, size_t size, P4TxImage *out)
{
    unsigned char *img = NULL;
    unsigned w = 0, h = 0;

    memset(out, 0, sizeof *out);
    if (lodepng_decode32(&img, &w, &h, data, size) != 0 || img == NULL || w == 0 || h == 0 || w > 16384 || h > 16384) {
        free(img);
        return -1;
    }
    out->format = P4TX_RGBA8;
    out->w = w;
    out->h = h;
    out->levels = 1;
    out->lv[0].w = w;
    out->lv[0].h = h;
    out->lv[0].size = (size_t)w * h * 4u;
    out->lv[0].data = img;
    return 0;
}

/* ---- block decode ---- */

static void decodeBlock(uint32_t fmt, const uint8_t *src, uint8_t tile[64])
{
    switch (fmt) {
    case P4TX_BC1: bcdec_bc1(src, tile, 16); break;
    case P4TX_BC2: bcdec_bc2(src, tile, 16); break;
    case P4TX_BC3: bcdec_bc3(src, tile, 16); break;
    case P4TX_BC7: bcdec_bc7(src, tile, 16); break;
    default:
        if (p4tx_decode_astc_block(src, tile) != 0) memset(tile, 0, 64);
        break;
    }
}

static void decodeLevel(uint32_t fmt, const P4TxLevel *in, uint8_t *rgba)
{
    const uint32_t bw = (in->w + 3u) / 4u, bh = (in->h + 3u) / 4u;
    const size_t bsz = fmt == P4TX_BC1 ? 8u : 16u;
    uint8_t tile[64];

    if (fmt == P4TX_RGBA8) {
        memcpy(rgba, in->data, (size_t)in->w * in->h * 4u);
        return;
    }
    for (uint32_t by = 0; by < bh; by++) {
        for (uint32_t bx = 0; bx < bw; bx++) {
            decodeBlock(fmt, in->data + ((size_t)by * bw + bx) * bsz, tile);
            for (uint32_t y = 0; y < 4 && by * 4 + y < in->h; y++) {
                for (uint32_t x = 0; x < 4 && bx * 4 + x < in->w; x++) {
                    memcpy(rgba + (((size_t)(by * 4 + y)) * in->w + bx * 4 + x) * 4u, tile + (y * 4 + x) * 4u, 4);
                }
            }
        }
    }
}

int p4tx_decode(const P4TxImage *in, P4TxImage *out)
{
    memset(out, 0, sizeof *out);
    out->format = P4TX_RGBA8;
    out->w = in->w;
    out->h = in->h;
    for (uint32_t i = 0; i < in->levels; i++) {
        if (addLevel(out, in->lv[i].w, in->lv[i].h) != 0) { p4tx_image_free(out); return -1; }
        decodeLevel(in->format, &in->lv[i], out->lv[i].data);
    }
    return 0;
}

/* ---- the GS alpha inside BC blocks ---- */

typedef struct Bits {
    uint8_t *b;
} Bits;

static uint32_t getBits(const uint8_t *b, uint32_t pos, uint32_t n)
{
    uint32_t v = 0;
    for (uint32_t i = 0; i < n; i++) v |= (uint32_t)((b[(pos + i) >> 3] >> ((pos + i) & 7u)) & 1u) << i;
    return v;
}

static void setBits(uint8_t *b, uint32_t pos, uint32_t n, uint32_t v)
{
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t p = pos + i;
        b[p >> 3] = (uint8_t)((b[p >> 3] & ~(1u << (p & 7u))) | (((v >> i) & 1u) << (p & 7u)));
    }
}

/* n-bit value -> 8 bits (BC7's bit replication) */
static uint32_t expandBits(uint32_t v, uint32_t n)
{
    v <<= 8u - n;
    return v | (v >> n);
}

/* the n-bit value whose expansion is nearest to t */
static uint32_t nearestBits(uint32_t t, uint32_t n)
{
    const uint32_t max = (1u << n) - 1u;
    uint32_t v = (t * max + 127u) / 255u, best = v;
    int err = 1 << 30;
    for (int d = -1; d <= 1; d++) {
        const int c = (int)v + d;
        if (c < 0 || c > (int)max) continue;
        const int e = abs((int)expandBits((uint32_t)c, n) - (int)t);
        if (e < err) { err = e; best = (uint32_t)c; }
    }
    return best;
}

/* the n-bit value v of a (v << 1 | p) pair with the given p whose (n + 1)-bit expansion is nearest to t */
static uint32_t nearestBitsP(uint32_t t, uint32_t n, uint32_t p, int *errOut)
{
    const uint32_t max = (1u << n) - 1u;
    uint32_t best = 0;
    int err = 1 << 30;
    const uint32_t guess = (t * ((1u << (n + 1u)) - 1u) + 127u) / 255u / 2u;
    for (int d = -1; d <= 1; d++) {
        const int c = (int)guess + d;
        if (c < 0 || c > (int)max) continue;
        const int e = abs((int)expandBits(((uint32_t)c << 1) | p, n + 1u) - (int)t);
        if (e < err) { err = e; best = (uint32_t)c; }
    }
    if (errOut) *errOut = err;
    return best;
}

/* BC7: the GS alpha of the endpoints doubled. Returns 0 when the block has no alpha to change (modes 0-3, alpha 0xFF). */
static int bc7Alpha(uint8_t *b)
{
    uint32_t mode = 0;
    while (mode < 8 && !(b[0] & (1u << mode))) mode++;
    if (mode < 4 || mode > 7) return 0;
    if (mode == 4 || mode == 5) {
        const uint32_t rot = getBits(b, mode + 1u, 2);
        const uint32_t cbits = mode == 4 ? 5u : 7u, abits = mode == 4 ? 6u : 8u;
        const uint32_t cpos = mode == 4 ? 8u : 8u; /* mode 4: 5 + 2 + 1 bits before; mode 5: 6 + 2 */
        const uint32_t apos = cpos + 6u * cbits;
        for (uint32_t e = 0; e < 2; e++) {
            uint32_t pos, bits;
            if (rot == 0) { pos = apos + e * abits; bits = abits; }
            else { pos = cpos + ((rot - 1u) * 2u + e) * cbits; bits = cbits; }
            const uint32_t v = getBits(b, pos, bits);
            setBits(b, pos, bits, nearestBits(p4tx_gs_alpha((uint8_t)expandBits(v, bits)), bits));
        }
        return 1;
    }
    if (mode == 6) {
        /* R0 R1 G0 G1 B0 B1 A0 A1 (7 bits each) from bit 7, P0 at 63, P1 at 64 */
        for (uint32_t e = 0; e < 2; e++) {
            const uint32_t p = getBits(b, 63u + e, 1);
            const uint32_t a8 = (getBits(b, 7u + (6u + e) * 7u, 7) << 1) | p;
            const uint32_t t = p4tx_gs_alpha((uint8_t)a8);
            const uint32_t np = t & 1u;
            setBits(b, 7u + (6u + e) * 7u, 7, t >> 1);
            if (np != p) {
                for (uint32_t c = 0; c < 3; c++) {
                    const uint32_t pos = 7u + (c * 2u + e) * 7u;
                    const uint32_t c8 = (getBits(b, pos, 7) << 1) | p;
                    setBits(b, pos, 7, nearestBitsP(c8, 7, np, NULL));
                }
                setBits(b, 63u + e, 1, np);
            }
        }
        return 1;
    }
    /* mode 7: partition 8-13, R0..R3 G0..G3 B0..B3 A0..A3 (5 bits each) from 14, P0..P3 at 94 */
    for (uint32_t e = 0; e < 4; e++) {
        const uint32_t p = getBits(b, 94u + e, 1);
        const uint32_t apos = 14u + (12u + e) * 5u;
        const uint32_t a8 = expandBits((getBits(b, apos, 5) << 1) | p, 6);
        const uint32_t t = p4tx_gs_alpha((uint8_t)a8);
        int e0, e1;
        const uint32_t v0 = nearestBitsP(t, 5, 0, &e0), v1 = nearestBitsP(t, 5, 1, &e1);
        const uint32_t np = e1 < e0 ? 1u : 0u;
        setBits(b, apos, 5, np ? v1 : v0);
        if (np != p) {
            for (uint32_t c = 0; c < 3; c++) {
                const uint32_t pos = 14u + (c * 4u + e) * 5u;
                const uint32_t c8 = expandBits((getBits(b, pos, 5) << 1) | p, 6);
                setBits(b, pos, 5, nearestBitsP(c8, 5, np, NULL));
            }
            setBits(b, 94u + e, 1, np);
        }
    }
    return 1;
}

/* BC3's (and the alpha half of nothing else) 8-byte alpha block. */
static void bc3Alpha(uint8_t *b)
{
    const uint8_t a0 = b[0], a1 = b[1];
    const uint8_t t0 = p4tx_gs_alpha(a0), t1 = p4tx_gs_alpha(a1);
    if (a0 > a1 && t0 == t1) {
        /* both at or over 0x80: every value is opaque; equal endpoints would switch to the 6-value mode, whose index 6 is 0 */
        b[0] = b[1] = 0xFF;
        memset(b + 2, 0, 6);
        return;
    }
    b[0] = t0;
    b[1] = t1;
}

static void bc2Alpha(uint8_t *b)
{
    for (int i = 0; i < 8; i++) {
        uint8_t lo = b[i] & 15u, hi = b[i] >> 4;
        lo = lo >= 8 ? 15 : (uint8_t)(lo * 2u);
        hi = hi >= 8 ? 15 : (uint8_t)(hi * 2u);
        b[i] = (uint8_t)(lo | (hi << 4));
    }
}

/* the source block decoded with its alpha doubled: what the PCSX2-name path showed */
static void decodeGs(uint32_t fmt, const uint8_t *src, uint8_t tile[64])
{
    decodeBlock(fmt, src, tile);
    for (int i = 3; i < 64; i += 4) tile[i] = p4tx_gs_alpha(tile[i]);
}

static uint32_t tileDiff(const uint8_t *a, const uint8_t *b)
{
    uint32_t m = 0;
    for (int i = 0; i < 64; i++) {
        const uint32_t d = (uint32_t)abs((int)a[i] - (int)b[i]);
        m = d > m ? d : m;
    }
    return m;
}

void p4tx_encode_bc7_block(const uint8_t texels[64], uint8_t out[16])
{
    bc7enc_compress_block(out, texels, &sBc7Params);
}

/* Remaps one BC level in place. Returns 0, or 1 when a BC1-3 block could not be kept (the caller encodes the file as BC7). */
static int gsAlphaLevel(uint32_t fmt, P4TxLevel *l, P4TxStats *st)
{
    const uint32_t bw = (l->w + 3u) / 4u, bh = (l->h + 3u) / 4u;
    const size_t bsz = fmt == P4TX_BC1 ? 8u : 16u;
    uint8_t want[64], got[64];

    for (size_t i = 0; i < (size_t)bw * bh; i++) {
        uint8_t *blk = l->data + i * bsz;
        uint8_t orig[16];
        memcpy(orig, blk, bsz);
        switch (fmt) {
        case P4TX_BC1: continue; /* 1-bit alpha: 0 and 0xFF stay */
        case P4TX_BC2: bc2Alpha(blk); break;
        case P4TX_BC3: bc3Alpha(blk); break;
        case P4TX_BC7:
            if (!bc7Alpha(blk)) continue;
            break;
        default: return 1;
        }
        decodeGs(fmt, orig, want);
        decodeBlock(fmt, blk, got);
        const uint32_t d = tileDiff(want, got);
        if (d > TOL) {
            if (fmt != P4TX_BC7) return 1;
            p4tx_encode_bc7_block(want, blk);
            st->blocksReencoded++;
            st->texelsEncoded += 16;
        } else {
            if (d > st->maxErr) st->maxErr = d;
            st->blocksKept++;
        }
    }
    return 0;
}

/* ---- mips and encoders ---- */

static void halveRgba(const uint8_t *src, uint32_t sw, uint32_t sh, uint8_t *dst, uint32_t dw, uint32_t dh)
{
    if (p4_content_rgba_reduce(src, sw, sh, (size_t)sw * 4u, dst, dw, dh, NULL, 0, sw, sh, NULL, 0) == 0) {
        return;
    }
    memset(dst, 0, (size_t)dw * dh * 4u);
}

static void encodeLevel(uint32_t fmt, const uint8_t *rgba, uint32_t w, uint32_t h, uint8_t *out, P4TxStats *st)
{
    const uint32_t bw = (w + 3u) / 4u, bh = (h + 3u) / 4u;
    uint8_t tile[64];

    for (uint32_t by = 0; by < bh; by++) {
        for (uint32_t bx = 0; bx < bw; bx++) {
            for (uint32_t y = 0; y < 4; y++) {
                const uint32_t sy = by * 4 + y < h ? by * 4 + y : h - 1;
                for (uint32_t x = 0; x < 4; x++) {
                    const uint32_t sx = bx * 4 + x < w ? bx * 4 + x : w - 1;
                    memcpy(tile + (y * 4 + x) * 4u, rgba + ((size_t)sy * w + sx) * 4u, 4);
                }
            }
            uint8_t *dst = out + ((size_t)by * bw + bx) * 16u;
            if (fmt == P4TX_BC7) p4tx_encode_bc7_block(tile, dst);
            else p4tx_encode_astc_block(tile, dst);
        }
    }
    if (st) st->texelsEncoded += (uint64_t)w * h;
}

/* Builds the full chain of `fmt` from RGBA8 level `rgba` (levels from `first` on; the levels before are already in `out`). */
static int encodeChain(P4TxImage *out, const uint8_t *base, uint32_t bw, uint32_t bh, uint32_t first, P4TxStats *st)
{
    const uint32_t n = chainLength(out->w, out->h);
    uint8_t *cur = NULL;
    uint32_t cw = bw, ch = bh;
    const uint8_t *src = base;

    for (uint32_t i = 1; i < n && i < first; i++) { /* walk down to the level before `first` */
        const uint32_t nw = cw > 1 ? cw / 2 : 1, nh = ch > 1 ? ch / 2 : 1;
        uint8_t *next = malloc((size_t)nw * nh * 4u);
        if (next == NULL) { free(cur); return -1; }
        halveRgba(src, cw, ch, next, nw, nh);
        free(cur);
        cur = next;
        src = cur;
        cw = nw;
        ch = nh;
    }
    for (uint32_t i = first; i < n && i < P4TX_MAX_LEVELS; i++) {
        if (i > 0) {
            const uint32_t nw = cw > 1 ? cw / 2 : 1, nh = ch > 1 ? ch / 2 : 1;
            uint8_t *next = malloc((size_t)nw * nh * 4u);
            if (next == NULL) { free(cur); return -1; }
            halveRgba(src, cw, ch, next, nw, nh);
            free(cur);
            cur = next;
            src = cur;
            cw = nw;
            ch = nh;
            if (st) st->mipLevelsMade++;
        }
        if (addLevel(out, cw, ch) != 0) { free(cur); return -1; }
        if (out->format == P4TX_RGBA8) memcpy(out->lv[out->levels - 1].data, src, (size_t)cw * ch * 4u);
        else encodeLevel(out->format, src, cw, ch, out->lv[out->levels - 1].data, st);
    }
    free(cur);
    return 0;
}

int p4tx_convert(const uint8_t *file, size_t size, int gsAlpha, int target, P4TxImage *out, P4TxStats *st)
{
    P4TxImage src;
    P4TxStats dummy;
    int rc;

    if (st == NULL) { memset(&dummy, 0, sizeof dummy); st = &dummy; }
    memset(out, 0, sizeof *out);
    if (size >= 4 && memcmp(file, "DDS ", 4) == 0) rc = p4tx_load_dds(file, size, &src);
    else rc = p4tx_load_png(file, size, &src);
    if (rc != 0) { st->failed++; return -1; }
    st->files++;

    /* BC kept: alpha remapped in the blocks, the missing levels encoded from the (remapped) base */
    if (target == P4TX_TARGET_BC && src.format >= P4TX_BC1 && src.format <= P4TX_BC7) {
        int keep = 1;
        if (gsAlpha) {
            for (uint32_t i = 0; i < src.levels && keep; i++) keep = gsAlphaLevel(src.format, &src.lv[i], st) == 0;
        }
        if (keep && !p4tx_mips_complete(&src) && src.format != P4TX_BC7) keep = 0; /* no BC1-3 encoder: the file becomes BC7 */
        if (keep) {
            if (!p4tx_mips_complete(&src)) {
                uint8_t *base = malloc((size_t)src.w * src.h * 4u);
                if (base == NULL) { p4tx_image_free(&src); st->failed++; return -1; }
                decodeLevel(src.format, &src.lv[0], base);
                rc = encodeChain(&src, base, src.w, src.h, src.levels, st);
                free(base);
                if (rc != 0) { p4tx_image_free(&src); st->failed++; return -1; }
            }
            st->reusedFiles++;
            *out = src;
            return 0;
        }
        /* start again from the file: the remapped blocks are not the source any more */
        p4tx_image_free(&src);
        if (p4tx_load_dds(file, size, &src) != 0) { st->failed++; return -1; }
    }
    /* everything else: decode level 0, the GS alpha doubled, then encode the chain */
    uint8_t *base = malloc((size_t)src.w * src.h * 4u);
    if (base == NULL) { p4tx_image_free(&src); st->failed++; return -1; }
    decodeLevel(src.format, &src.lv[0], base);
    if (gsAlpha) {
        for (size_t i = 3; i < (size_t)src.w * src.h * 4u; i += 4) base[i] = p4tx_gs_alpha(base[i]);
    }
    out->format = target == P4TX_TARGET_ASTC ? P4TX_ASTC4 : target == P4TX_TARGET_RGBA ? P4TX_RGBA8 : P4TX_BC7;
    out->w = src.w;
    out->h = src.h;
    rc = encodeChain(out, base, src.w, src.h, 0, st);
    free(base);
    p4tx_image_free(&src);
    if (rc != 0) { p4tx_image_free(out); st->failed++; return -1; }
    st->reencodedFiles++;
    return 0;
}

/* ---- ASTC 4x4 ---- */

static void astcPut(uint8_t *b, uint32_t pos, uint32_t n, uint32_t v) { setBits(b, pos, n, v); }

static const uint8_t kW3[8] = {0, 9, 18, 27, 37, 46, 55, 64};
static const uint8_t kW2[4] = {0, 21, 43, 64};

/* Fits endpoints e0, e1 (nc channels) to the texels along the principal axis, then refines them by least squares on the chosen weights. */
static void astcFit(const uint8_t px[64], int nc, const uint8_t *wtab, int nw, int e[2][4], int wi[16])
{
    float mean[4] = {0, 0, 0, 0}, cov[4][4], axis[4] = {1, 1, 1, 1};

    for (int i = 0; i < 16; i++)
        for (int c = 0; c < nc; c++) mean[c] += px[i * 4 + c];
    for (int c = 0; c < nc; c++) mean[c] /= 16.0f;
    memset(cov, 0, sizeof cov);
    for (int i = 0; i < 16; i++)
        for (int a = 0; a < nc; a++)
            for (int b = 0; b < nc; b++) cov[a][b] += (px[i * 4 + a] - mean[a]) * (px[i * 4 + b] - mean[b]);
    for (int it = 0; it < 8; it++) { /* power iteration */
        float v[4] = {0, 0, 0, 0}, len = 0;
        for (int a = 0; a < nc; a++)
            for (int b = 0; b < nc; b++) v[a] += cov[a][b] * axis[b];
        for (int a = 0; a < nc; a++) len += v[a] * v[a];
        if (len <= 1e-12f) break;
        len = 1.0f / sqrtf(len);
        for (int a = 0; a < nc; a++) axis[a] = v[a] * len;
    }
    float tmin = 1e30f, tmax = -1e30f, proj[16];
    for (int i = 0; i < 16; i++) {
        float t = 0;
        for (int c = 0; c < nc; c++) t += (px[i * 4 + c] - mean[c]) * axis[c];
        proj[i] = t;
        tmin = t < tmin ? t : tmin;
        tmax = t > tmax ? t : tmax;
    }
    float fe[2][4];
    for (int c = 0; c < nc; c++) {
        fe[0][c] = mean[c] + tmin * axis[c];
        fe[1][c] = mean[c] + tmax * axis[c];
    }
    for (int pass = 0; pass < 2; pass++) {
        for (int k = 0; k < 2; k++)
            for (int c = 0; c < nc; c++) {
                const float v = fe[k][c] < 0 ? 0 : fe[k][c] > 255 ? 255 : fe[k][c];
                e[k][c] = (int)(v + 0.5f);
            }
        /* weights: the nearest representable point of each texel on the e0 - e1 segment */
        float d[4], dd = 0;
        for (int c = 0; c < nc; c++) { d[c] = (float)(e[1][c] - e[0][c]); dd += d[c] * d[c]; }
        for (int i = 0; i < 16; i++) {
            float t = 0;
            if (dd > 0) {
                for (int c = 0; c < nc; c++) t += (px[i * 4 + c] - e[0][c]) * d[c];
                t = t / dd * 64.0f;
            }
            int best = 0;
            float be = 1e30f;
            for (int q = 0; q < nw; q++) {
                const float err = fabsf(t - wtab[q]);
                if (err < be) { be = err; best = q; }
            }
            wi[i] = best;
        }
        (void)proj;
        if (pass == 1) break;
        /* least squares endpoints for these weights */
        float a = 0, b = 0, cc = 0, r0[4] = {0, 0, 0, 0}, r1[4] = {0, 0, 0, 0};
        for (int i = 0; i < 16; i++) {
            const float f = wtab[wi[i]] / 64.0f, g = 1.0f - f;
            a += g * g;
            b += g * f;
            cc += f * f;
            for (int c = 0; c < nc; c++) { r0[c] += g * px[i * 4 + c]; r1[c] += f * px[i * 4 + c]; }
        }
        const float det = a * cc - b * b;
        if (fabsf(det) < 1e-6f) break;
        for (int c = 0; c < nc; c++) {
            fe[0][c] = (r0[c] * cc - r1[c] * b) / det;
            fe[1][c] = (r1[c] * a - r0[c] * b) / det;
        }
    }
}

void p4tx_encode_astc_block(const uint8_t in[64], uint8_t out[16])
{
    int same = 1, opaque = 1;
    uint8_t px[64];
    uint32_t sum[3] = {0, 0, 0}, wsum = 0;

    /* the colour of a transparent texel is not seen (only bilinear filtering pulls a little of it): it takes the block's visible colour, so that the
     * one line of endpoints is spent on what shows */
    memcpy(px, in, 64);
    for (int i = 0; i < 16; i++) {
        for (int c = 0; c < 3; c++) sum[c] += (uint32_t)in[i * 4 + c] * in[i * 4 + 3];
        wsum += in[i * 4 + 3];
    }
    for (int i = 0; i < 16; i++) {
        if (in[i * 4 + 3] != 0) continue;
        for (int c = 0; c < 3; c++) px[i * 4 + c] = wsum ? (uint8_t)((sum[c] + wsum / 2) / wsum) : 0;
    }
    for (int i = 1; i < 16 && same; i++) same = memcmp(px, px + i * 4, 4) == 0;
    if (same) {
        /* constant colour block: block mode 0x1FC, LDR, no extent; the colour as four UNORM16 */
        static const uint8_t lo[8] = {0xFC, 0xFD, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
        memcpy(out, lo, 8);
        for (int c = 0; c < 4; c++) {
            const uint32_t v = px[c] * 257u;
            out[8 + c * 2] = (uint8_t)v;
            out[9 + c * 2] = (uint8_t)(v >> 8);
        }
        return;
    }
    for (int i = 0; i < 16 && opaque; i++) opaque = px[i * 4 + 3] == 255;
    const int nc = opaque ? 3 : 4;
    const uint8_t *wtab = opaque ? kW3 : kW2;
    const int nw = opaque ? 8 : 4, wbits = opaque ? 3 : 2;
    int e[2][4] = {{0, 0, 0, 255}, {0, 0, 0, 255}}, wi[16];
    astcFit(px, nc, wtab, nw, e, wi);
    /* the decoder swaps the endpoints (and blue-contracts them) when the second's RGB sum is the smaller one: keep it the larger */
    if (e[1][0] + e[1][1] + e[1][2] < e[0][0] + e[0][1] + e[0][2]) {
        for (int c = 0; c < 4; c++) { const int t = e[0][c]; e[0][c] = e[1][c]; e[1][c] = t; }
        for (int i = 0; i < 16; i++) wi[i] = nw - 1 - wi[i];
    }
    memset(out, 0, 16);
    /* block mode: 4x4 weight grid, no dual plane, low precision; range 0..7 (R = 7) or 0..3 (R = 4) */
    astcPut(out, 0, 11, opaque ? 0x053u : 0x042u);
    astcPut(out, 11, 2, 0);                 /* one partition */
    astcPut(out, 13, 4, opaque ? 8u : 12u); /* CEM 8 LDR RGB direct / CEM 12 LDR RGBA direct */
    uint32_t pos = 17;
    for (int c = 0; c < nc; c++) {
        astcPut(out, pos, 8, (uint32_t)e[0][c]);
        astcPut(out, pos + 8, 8, (uint32_t)e[1][c]);
        pos += 16;
    }
    /* weights: from bit 127 down, each weight's bits reversed with the stream */
    for (int i = 0; i < 16; i++) {
        for (int j = 0; j < wbits; j++) {
            const uint32_t bit = 127u - (uint32_t)(i * wbits + j);
            astcPut(out, bit, 1, ((uint32_t)wi[i] >> j) & 1u);
        }
    }
}

int p4tx_decode_astc_block(const uint8_t in[16], uint8_t px[64])
{
    const uint32_t mode = getBits(in, 0, 11);
    if ((mode & 0x1FFu) == 0x1FCu) {
        for (int i = 0; i < 16; i++)
            for (int c = 0; c < 4; c++) px[i * 4 + c] = in[9 + c * 2]; /* the high byte of each UNORM16 */
        return 0;
    }
    if ((mode != 0x053u && mode != 0x042u) || getBits(in, 11, 2) != 0) return -1;
    const uint32_t cem = getBits(in, 13, 4);
    const int nc = cem == 8 ? 3 : cem == 12 ? 4 : 0;
    if (nc == 0) return -1;
    const int wbits = mode == 0x053u ? 3 : 2;
    const uint8_t *wtab = wbits == 3 ? kW3 : kW2;
    int e[2][4] = {{0, 0, 0, 255}, {0, 0, 0, 255}};
    for (int c = 0; c < nc; c++) {
        e[0][c] = (int)getBits(in, 17u + (uint32_t)c * 16u, 8);
        e[1][c] = (int)getBits(in, 17u + (uint32_t)c * 16u + 8u, 8);
    }
    if (e[1][0] + e[1][1] + e[1][2] < e[0][0] + e[0][1] + e[0][2]) return -1; /* blue contraction: not written by the encoder */
    for (int i = 0; i < 16; i++) {
        uint32_t w = 0;
        for (int j = 0; j < wbits; j++) w |= getBits(in, 127u - (uint32_t)(i * wbits + j), 1) << j;
        const int f = wtab[w];
        for (int c = 0; c < 4; c++) {
            const int c0 = e[0][c] * 257, c1 = e[1][c] * 257;
            const int v = (c0 * (64 - f) + c1 * f + 32) >> 6;
            px[i * 4 + c] = (uint8_t)(v >> 8);
        }
    }
    return 0;
}

/* ---- blob ---- */

static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

size_t p4tx_blob_size(const P4TxImage *img)
{
    size_t n = 28u + 4u * img->levels;
    for (uint32_t i = 0; i < img->levels; i++) n += img->lv[i].size;
    return n;
}

size_t p4tx_blob_write(const P4TxImage *img, uint8_t *buf, size_t cap)
{
    const size_t n = p4tx_blob_size(img);
    if (cap < n) return 0;
    memcpy(buf, "P4TX", 4);
    wr32(buf + 4, P4TX_BLOB_VERSION);
    wr32(buf + 8, img->format);
    wr32(buf + 12, img->w);
    wr32(buf + 16, img->h);
    wr32(buf + 20, img->levels);
    wr32(buf + 24, 0); /* flags: none yet (alpha is the port's 0..0xFF) */
    size_t off = 28u + 4u * img->levels;
    for (uint32_t i = 0; i < img->levels; i++) {
        wr32(buf + 28u + 4u * i, (uint32_t)img->lv[i].size);
        memcpy(buf + off, img->lv[i].data, img->lv[i].size);
        off += img->lv[i].size;
    }
    return n;
}

int p4tx_blob_read(const uint8_t *buf, size_t size, P4TxImage *v)
{
    memset(v, 0, sizeof *v);
    if (size < 28 || memcmp(buf, "P4TX", 4) != 0 || rd32(buf + 4) != P4TX_BLOB_VERSION) return -1;
    v->format = rd32(buf + 8);
    v->w = rd32(buf + 12);
    v->h = rd32(buf + 16);
    const uint32_t levels = rd32(buf + 20);
    if (v->format == P4TX_NONE || v->format >= P4TX_FORMATS || v->w == 0 || v->h == 0 || v->w > 16384 || v->h > 16384 || levels == 0 ||
        levels > P4TX_MAX_LEVELS || size < 28u + 4u * levels) {
        return -1;
    }
    size_t off = 28u + 4u * levels;
    uint32_t w = v->w, h = v->h;
    for (uint32_t i = 0; i < levels; i++) {
        const size_t sz = rd32(buf + 28u + 4u * i);
        if (sz != p4tx_level_size(v->format, w, h) || off + sz > size) return -1;
        v->lv[i].w = w;
        v->lv[i].h = h;
        v->lv[i].size = sz;
        v->lv[i].data = (uint8_t *)(uintptr_t)(buf + off);
        off += sz;
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    v->levels = levels;
    return 0;
}
