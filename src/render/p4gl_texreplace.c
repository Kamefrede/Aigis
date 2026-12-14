/* PCSX2-format texture replacement packs: the names and keys (docs/p3/TEXTURE-REPLACE.md), the front end of p4gl_texpack.c.
 *
 * A PCSX2 pack names each replacement after the GS texture it replaces: <tex>[-<clut>][-r<W>x<H>]-<bits>.(png|dds), where
 *   tex  = XXH3-64 of the texture's GS memory: the 256-byte blocks of the TW x TH texture in block raster order (top to bottom, left to
 *          right), each block as the GS stores it (PSMCT32 / PSMT8 / PSMT4 at least one block in each direction); a texture smaller than
 *          a block, or a format whose texels do not fill the 32-bit word (16/24-bit), hashes its expanded texels instead (one byte per index,
 *          four per colour) in raster order;
 *   clut = XXH3-64 of the 16 / 256 CLUT entries in index order, 32-bit RGBA with the GS alpha (0x80 = opaque);
 *   bits = PSM | TW << 6 | TH << 10 (| TEXA TA0 << 15 | AEM << 23 | TA1 << 24 for 16/24-bit).
 * The texture's address (TBP0, TBW) is not part of the name, so the key depends on the texels only and can be computed from the port's
 * linear raster shadow by putting the texels back into GS block order. This file is written from the GS memory layout (the same
 * layout p4gl_nativetex.c undoes) and the file-name scheme; no PCSX2 code is used (PCSX2 is GPL-3, read for interoperability only).
 * XXH3 is the xxHash library (BSD-2-Clause, third_party/xxhash). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4gl_texreplace.h"
#include "p4pc/os.h"

#define XXH_INLINE_ALL
#define XXH_NO_STREAM_DEPRECATED
#include "xxhash/xxhash.h"

/* ---- GS block layout (the byte of a texel inside its 256-byte block) ---- */

/* PSMCT32: an 8 x 8 block is four 8 x 2 columns; the words of a column. */
static const uint8_t kCt32Word[2][8] = {{0, 1, 4, 5, 8, 9, 12, 13}, {2, 3, 6, 7, 10, 11, 14, 15}};
static uint16_t sOffT8[16 * 16];  /* byte offset of PSMT8 texel (x, y) of a 16 x 16 block */
static uint16_t sNibT4[32 * 16];  /* nibble offset of PSMT4 texel (x, y) of a 32 x 16 block */
static uint16_t sOffCt32[8 * 8];  /* byte offset of PSMCT32 texel (x, y) of an 8 x 8 block */
static int sTables;

static uint32_t ct32Byte(uint32_t x, uint32_t y)
{
    return ((y >> 1) * 16u + kCt32Word[y & 1u][x]) * 4u;
}

static void buildTables(void)
{
    if (sTables) {
        return;
    }
    for (uint32_t y = 0; y < 8; y++) {
        for (uint32_t x = 0; x < 8; x++) {
            sOffCt32[y * 8 + x] = (uint16_t)ct32Byte(x, y);
        }
    }
    /* PSMT8: a 16 x 16 block holds the bytes of an 8 x 8 PSMCT32 block (the page and block tables of the two are the same); texel (x, y)
     * is byte ((y >> 1) & 1) + ((x >> 2) & 2) of the PSMCT32 word at column (x + swap) & 7, row posY (p4gl_nativetex.c, unswizzle8). */
    for (uint32_t y = 0; y < 16; y++) {
        const uint32_t swap = (((y + 2u) >> 2) & 1u) * 4u;
        const uint32_t posY = (((y & ~3u) >> 1) + (y & 1u)) & 7u;
        for (uint32_t x = 0; x < 16; x++) {
            sOffT8[y * 16 + x] = (uint16_t)(ct32Byte((x + swap) & 7u, posY) + ((y >> 1) & 1u) + ((x >> 2) & 2u));
        }
    }
    /* PSMT4: a 32 x 16 block is four 32 x 4 columns of 128 nibbles (p4gl_nativetex.c, t4Nibble). */
    for (uint32_t y = 0; y < 16; y++) {
        for (uint32_t x = 0; x < 32; x++) {
            const uint32_t col = (y >> 2) & 3u;
            const uint32_t yy = y & 3u;
            uint32_t rot = (yy >> 1) * 4u;
            if (col & 1u) {
                rot = (rot + 4u) & 7u;
            }
            const uint32_t b = ((x & 7u) + rot) & 7u;
            const uint32_t f = (b & 1u) * 8u + (b >> 1) * 32u;
            sNibT4[y * 32 + x] = (uint16_t)(col * 128u + 2u * ((x >> 3) & 3u) + f + (yy >> 1) + (yy & 1u) * 16u);
        }
    }
    sTables = 1;
}

static uint32_t log2u(uint32_t v)
{
    uint32_t n = 0;
    while ((1u << n) < v) {
        n++;
    }
    return n;
}

int p4gl_texreplace_key(uint32_t psm, uint32_t tw, uint32_t th, const uint8_t *texels, const uint8_t *clut, P4TexReplaceKey *out)
{
    uint32_t bw, bh, bpp;
    XXH3_state_t st;
    uint8_t blk[256];

    if (texels == NULL || out == NULL || tw == 0 || th == 0 || tw > 1024 || th > 1024 || (tw & (tw - 1)) || (th & (th - 1))) {
        return -1;
    }
    switch (psm) {
    case P4_PSMT8: bw = 16; bh = 16; bpp = 1; break;
    case P4_PSMT4: bw = 32; bh = 16; bpp = 1; break;
    case P4_PSMCT32: bw = 8; bh = 8; bpp = 4; break;
    default: return -1;
    }
    if ((psm == P4_PSMT8 || psm == P4_PSMT4) && clut == NULL) {
        return -1;
    }
    buildTables();
    memset(out, 0, sizeof *out);
    out->bits = psm | (log2u(tw) << 6) | (log2u(th) << 10);
    XXH3_64bits_reset(&st);
    if (tw < bw || th < bh) {
        /* smaller than a block: the expanded texels */
        XXH3_64bits_update(&st, texels, (size_t)tw * th * bpp);
    } else {
        for (uint32_t by = 0; by < th; by += bh) {
            for (uint32_t bx = 0; bx < tw; bx += bw) {
                if (psm == P4_PSMT8) {
                    for (uint32_t y = 0; y < 16; y++) {
                        const uint8_t *row = texels + (size_t)(by + y) * tw + bx;
                        for (uint32_t x = 0; x < 16; x++) {
                            blk[sOffT8[y * 16 + x]] = row[x];
                        }
                    }
                } else if (psm == P4_PSMT4) {
                    memset(blk, 0, sizeof blk);
                    for (uint32_t y = 0; y < 16; y++) {
                        const uint8_t *row = texels + (size_t)(by + y) * tw + bx;
                        for (uint32_t x = 0; x < 32; x++) {
                            const uint32_t n = sNibT4[y * 32 + x];
                            blk[n >> 1] |= (uint8_t)((row[x] & 15u) << ((n & 1u) * 4u));
                        }
                    }
                } else {
                    for (uint32_t y = 0; y < 8; y++) {
                        const uint8_t *row = texels + ((size_t)(by + y) * tw + bx) * 4u;
                        for (uint32_t x = 0; x < 8; x++) {
                            memcpy(blk + sOffCt32[y * 8 + x], row + x * 4u, 4);
                        }
                    }
                }
                XXH3_64bits_update(&st, blk, sizeof blk);
            }
        }
    }
    out->tex = XXH3_64bits_digest(&st);
    if (psm == P4_PSMT8 || psm == P4_PSMT4) {
        out->clut = XXH3_64bits(clut, psm == P4_PSMT8 ? 1024u : 64u);
    }
    return 0;
}

void p4gl_texreplace_key_name(const P4TexReplaceKey *k, char *buf, size_t cap)
{
    char region[32] = "";

    if (k->rw || k->rh) {
        snprintf(region, sizeof region, "-r%ux%u", (unsigned)k->rw, (unsigned)k->rh);
    }
    if (k->clut) {
        snprintf(buf, cap, "%llx-%llx%s-%08x", (unsigned long long)k->tex, (unsigned long long)k->clut, region, (unsigned)k->bits);
    } else {
        snprintf(buf, cap, "%llx%s-%08x", (unsigned long long)k->tex, region, (unsigned)k->bits);
    }
}


int p4gl_texreplace_raster_key(uint32_t format, int32_t w, int32_t h, int32_t stride, const uint8_t *pixels, const uint8_t *palette,
                               uint8_t *scratch, P4TexReplaceKey *out)
{
    const uint32_t fmt = format & 0x7Fu;
    uint32_t psm;
    uint8_t clut[256 * 4];

    if (fmt & 0x20u) psm = P4_PSMT8;
    else if (fmt & 0x40u) psm = P4_PSMT4;
    else if (fmt == 0x05u) psm = P4_PSMCT32;
    else return -1;
    if (pixels == NULL || scratch == NULL || w <= 0 || h <= 0 || w > 1024 || h > 1024) return -1;
    const uint32_t tw = 1u << log2u((uint32_t)w), th = 1u << log2u((uint32_t)h);
    const size_t bpp = psm == P4_PSMCT32 ? 4u : 1u;
    /* the texels in raster order; outside a non-power-of-two image the GS memory holds whatever was there: zero here */
    memset(scratch, 0, (size_t)tw * th * bpp);
    for (int32_t y = 0; y < h; y++) {
        const uint8_t *row = pixels + (size_t)y * (size_t)stride;
        uint8_t *o = scratch + (size_t)y * tw * bpp;
        if (psm == P4_PSMT8) {
            memcpy(o, row, (size_t)w);
        } else if (psm == P4_PSMT4) {
            for (int32_t x = 0; x < w; x++) o[x] = (uint8_t)((x & 1) ? row[x / 2] >> 4 : row[x / 2] & 15u);
        } else {
            for (int32_t x = 0; x < w; x++) {
                memcpy(o + x * 4, row + x * 4, 3);
                const uint8_t a = row[x * 4 + 3]; /* the shadow holds the GS alpha doubled (p4gl_native.c) */
                o[x * 4 + 3] = a == 0xFFu ? 0x80u : (uint8_t)(a >> 1);
            }
        }
    }
    if (psm != P4_PSMCT32) {
        const uint32_t entries = psm == P4_PSMT8 ? 256u : 16u;
        if (palette == NULL) return -1;
        for (uint32_t i = 0; i < entries; i++) {
            /* the raster palette is in GS CLUT memory order: an 8-bit texel reads entry csm1(i) (p4gl_raster.c paletteEntry) */
            const uint32_t j = psm == P4_PSMT8 ? ((i & ~0x18u) | ((i & 8u) << 1) | ((i & 16u) >> 1)) : i;
            memcpy(clut + i * 4u, palette + j * 4u, 4);
        }
    }
    return p4gl_texreplace_key(psm, tw, th, scratch, psm == P4_PSMCT32 ? NULL : clut, out);
}

int (*p4gl_texreplace_guard)(const char *path);
void (*p4gl_texreplace_guard_poll)(void);
const char *(*p4gl_texpack_admitted)(void);
void (*p4gl_texpack_report)(int on, const char *why);

/* ---- the pack: file names parsed into keys ---- */

static uint64_t keyHash(const P4TexReplaceKey *k)
{
    const uint64_t v[4] = {k->tex, k->clut, k->bits, ((uint64_t)k->rw << 32) | k->rh};
    return XXH3_64bits(v, sizeof v);
}

static int keyEq(const P4TexReplaceKey *a, const P4TexReplaceKey *b)
{
    return a->tex == b->tex && a->clut == b->clut && a->bits == b->bits && a->rw == b->rw && a->rh == b->rh;
}

const P4TexReplaceFile *p4gl_texreplace_find(const P4TexReplacePack *p, const P4TexReplaceKey *k)
{
    if (p == NULL || p->index == NULL) {
        return NULL;
    }
    for (uint32_t i = (uint32_t)keyHash(k) & p->mask;; i = (i + 1u) & p->mask) {
        if (p->index[i] == 0) {
            return NULL;
        }
        if (keyEq(&p->files[p->index[i] - 1u].key, k)) {
            return &p->files[p->index[i] - 1u];
        }
    }
}

static int parseHex(const char *s, size_t n, uint64_t *v)
{
    uint64_t r = 0;
    if (n == 0 || n > 16) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        const char c = s[i];
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else return 0;
        r = (r << 4) | d;
    }
    *v = r;
    return 1;
}

static int parseDec(const char *s, size_t n, uint32_t *v)
{
    uint32_t r = 0;
    if (n == 0 || n > 6) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        r = r * 10u + (uint32_t)(s[i] - '0');
    }
    *v = r;
    return 1;
}

static int extIs(const char *e, const char *want)
{
    for (; *e && *want; e++, want++) {
        char c = *e;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != *want) return 0;
    }
    return *e == 0 && *want == 0;
}

/* Parses a pack file name; 1 with *k and *dds set, 0 for a name the pack format does not load (PCSX2 skips those too, e.g. "..._.dds"). */
static int parseName(const char *name, P4TexReplaceKey *k, uint8_t *dds)
{
    const char *dot = strrchr(name, '.');
    const char *tok[5];
    size_t len[5];
    int n = 0;

    if (dot == NULL) return 0;
    if (extIs(dot + 1, "dds")) *dds = 1;
    else if (extIs(dot + 1, "png")) *dds = 0;
    else return 0;
    for (const char *p = name; p < dot && n < 5;) {
        const char *q = p;
        while (q < dot && *q != '-') q++;
        tok[n] = p;
        len[n] = (size_t)(q - p);
        n++;
        p = q < dot ? q + 1 : dot;
    }
    if (n < 2 || n > 4) return 0;
    memset(k, 0, sizeof *k);
    uint64_t v;
    if (!parseHex(tok[0], len[0], &k->tex)) return 0;
    if (len[n - 1] > 8 || !parseHex(tok[n - 1], len[n - 1], &v)) return 0;
    k->bits = (uint32_t)v & ~(1u << 14); /* the bit PCSX2 no longer uses */
    for (int i = 1; i < n - 1; i++) {
        if (tok[i][0] == 'r') {
            const char *x = memchr(tok[i], 'x', len[i]);
            if (x == NULL || !parseDec(tok[i] + 1, (size_t)(x - tok[i] - 1), &k->rw) ||
                !parseDec(x + 1, len[i] - (size_t)(x - tok[i]) - 1, &k->rh)) return 0;
        } else if (i == 1) {
            if (!parseHex(tok[i], len[i], &k->clut)) return 0;
        } else {
            return 0;
        }
    }
    return 1;
}

static uint32_t addPath(P4TexReplacePack *p, const char *path)
{
    const size_t n = strlen(path) + 1;
    if (p->pathsLen + n > p->pathsCap) {
        size_t cap = p->pathsCap ? p->pathsCap * 2 : 1u << 20;
        while (cap < p->pathsLen + n) cap *= 2;
        char *q = realloc(p->paths, cap);
        if (q == NULL) return UINT32_MAX;
        p->paths = q;
        p->pathsCap = cap;
    }
    memcpy(p->paths + p->pathsLen, path, n);
    p->pathsLen += n;
    return (uint32_t)(p->pathsLen - n);
}

typedef struct ScanCtx {
    P4TexReplacePack *pack;
    const char *dir;
    int depth;
} ScanCtx;

static void scanDir(P4TexReplacePack *pack, const char *dir, int depth);

static void visitEntry(const char *name, void *user)
{
    const ScanCtx *c = user;
    P4TexReplacePack *p = c->pack;
    char path[1024];
    P4TexReplaceKey k;
    uint8_t dds = 0;

    if (name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0))) return;
    if ((size_t)snprintf(path, sizeof path, "%s/%s", c->dir, name) >= sizeof path) return;
    if (p4_os_is_dir_nofollow(path)) {
        if (c->depth < 16) scanDir(p, path, c->depth + 1);
        return;
    }
    if (!parseName(name, &k, &dds)) {
        p->skipped++;
        return;
    }
    if (p->count == p->cap) {
        const uint32_t cap = p->cap ? p->cap * 2u : 4096u;
        P4TexReplaceFile *f = realloc(p->files, (size_t)cap * sizeof *f);
        if (f == NULL) return;
        p->files = f;
        p->cap = cap;
    }
    const uint32_t off = addPath(p, path);
    if (off == UINT32_MAX) return;
    P4TexReplaceFile *f = &p->files[p->count++];
    memset(f, 0, sizeof *f);
    f->key = k;
    f->path = off;
    f->dds = dds;
}

static void scanDir(P4TexReplacePack *pack, const char *dir, int depth)
{
    ScanCtx c = {pack, dir, depth};
    p4_os_list_dir(dir, visitEntry, &c);
}

void p4gl_texreplace_free(P4TexReplacePack *p)
{
    free(p->files);
    free(p->index);
    free(p->paths);
    memset(p, 0, sizeof *p);
}

int p4gl_texreplace_scan(const char *dir, P4TexReplacePack *p)
{
    uint32_t size = 16;

    memset(p, 0, sizeof *p);
    buildTables();
    scanDir(p, dir, 0);
    if (p->count == 0) {
        p4gl_texreplace_free(p);
        return -1;
    }
    while (size < p->count * 2u) size *= 2u;
    p->index = calloc(size, sizeof *p->index);
    if (p->index == NULL) {
        p4gl_texreplace_free(p);
        return -1;
    }
    p->mask = size - 1u;
    for (uint32_t n = 0; n < p->count; n++) {
        uint32_t i = (uint32_t)keyHash(&p->files[n].key) & p->mask;
        int dup = 0;
        for (; p->index[i] != 0; i = (i + 1u) & p->mask) {
            if (keyEq(&p->files[p->index[i] - 1u].key, &p->files[n].key)) {
                dup = 1; /* the first file found wins, as in PCSX2 */
                break;
            }
        }
        if (dup) {
            p->duplicates++;
            continue;
        }
        p->index[i] = n + 1u;
    }
    return 0;
}
