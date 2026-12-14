/* Texture packs (docs/p3/TEXTURE-REPLACE.md): HD replacements for the game's textures, chosen by the player with one setting
 * (`[textures] pack` in orpheus.ini, P4PC_TEXTURE_PACK, `--textures FOLDER`). Off (the default) nothing of this file runs past
 * p4gl_texpack_init's first call and the raster upload path is the unchanged one.
 *
 * A pack is either native (a folder with `p4texpack.idx`: textures keyed by the P4TEX-V1 decoded-image key, GPU-compressed, mips
 * included) or a PCSX2 pack (`<tex>-<clut>-<bits>.dds|png` files), which is converted once into a native cache under the player's
 * data folder in the background, and served from its PCSX2 names until then.
 *
 * Loading never stalls the game: the original texture is uploaded as before; worker threads key the pixels, find, read or convert
 * the replacement, and the game thread swaps it in at the end of a later frame (p4gl_raster_texpack_frame). Replacements change
 * only what is drawn: no game state reads a texture. */
#ifndef P4GL_TEXPACK_H
#define P4GL_TEXPACK_H

#include <stddef.h>
#include <stdint.h>

#include "p4gl.h"
#include "p4gl_gl.h"

/* 1 when a pack is configured (decided once, at the first upload). */
extern int p4gl_texpack_on;
void p4gl_texpack_init(void);

/* The identity of an upload's pixels: XXH3-128 of its size, format, RGBA8 conversion and canonical palette (game thread, cheap). */
typedef struct P4TexPackFp {
    uint64_t lo, hi;
} P4TexPackFp;

enum { P4TEXPACK_UNKNOWN = 0, P4TEXPACK_PENDING, P4TEXPACK_MISS, P4TEXPACK_READY };

/* What the raster code knows about one upload. `rgba` is the RGBA8 conversion (width * height * 4), `palette` the canonical RGBA8
 * palette in index order (16 / 256 entries) or NULL; `shadow` / `stride` / `gsPalette` the raster's own pixels and GS-order palette
 * (the PCSX2 name's input); `texFormat` / `palFormat` the P4TEX-V1 format numbers. */
typedef struct P4TexPackUpload {
    uint32_t width, height, cFormat, texFormat, palFormat, paletteEntries;
    int32_t stride;
    const uint8_t *rgba, *palette, *shadow, *gsPalette;
} P4TexPackUpload;

P4TexPackFp p4gl_texpack_fingerprint(const P4TexPackUpload *u);
/* The state of a fingerprint in the game thread's cache. */
int p4gl_texpack_state(const P4TexPackFp *fp);
/* Queues the lookup of an upload whose state is UNKNOWN (copies what it needs). 1 when queued (the state is PENDING), 0 when the queue is full. */
int p4gl_texpack_submit(const P4TexPackFp *fp, const P4TexPackUpload *u);
/* Uploads a READY replacement into *texture (made when 0), with its mip levels. 1 on success. */
int p4gl_texpack_upload(const P4TexPackFp *fp, GLuint *texture);
/* Game thread, once a frame: the lookups that finished. `resolved` is called for each with READY or MISS (within an upload budget per frame). */
void p4gl_texpack_poll(void (*resolved)(const P4TexPackFp *fp, int state, void *user), void *user);

/* The alpha test of a draw that samples a replacement, as PCSX2 runs it (p4gl_raster.c, p4gl_atomic.c). PCSX2 decides whether the GS alpha test can
 * fail before it looks the texture up, from the ORIGINAL texture: the alpha range of the whole CLUT of a paletted texture times the vertex alpha
 * (GSState::CalcAlphaMinMax / TryAlphaTest). When no fragment can fail (or none can pass) it turns the test off for the draw and applies the outcome
 * as write masks, so the replacement's own alpha never meets the test. Packs rely on it: P3HD's FIELD/low_alpha images hold alpha 125-126 of 128 on
 * purpose, under the field's GEQUAL 0x7F, AFAIL FB_ONLY test, which every texel of the original CLUT passes.
 * 1 with the doubled (0..255, 0x80 -> 255) alpha range of every CLUT entry when the raster's texture is a texture pack replacement of a 4- or 8-bit texture, else 0. */
int p4gl_raster_replaced_alpha_range(const P4RwRaster *raster, unsigned *lo, unsigned *hi);

/* `p3pc --convert-textures PACK [--astc|--bc] [--cache DIR] [--threads N]`: converts a PCSX2 pack into the native cache without starting the game.
 * Returns the exit status, or -1 when the arguments are not this command. */
int p4gl_texpack_cli(int argc, char **argv);

#endif
