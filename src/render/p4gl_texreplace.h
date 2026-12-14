/* PCSX2-format texture replacement packs: the file names and their keys (docs/p3/TEXTURE-REPLACE.md "How PCSX2 names a replacement").
 * Pure code: the key of a raster's pixels and palette, and an index of a pack folder. The loading, conversion and upload of
 * replacements is p4gl_texpack.c's; this file is its PCSX2 front end. */
#ifndef P4GL_TEXREPLACE_H
#define P4GL_TEXREPLACE_H

#include <stddef.h>
#include <stdint.h>

/* PCSX2's GS texture key of a raster's current pixels and palette (the hash cache key that names a replacement file). */
typedef struct P4TexReplaceKey {
    uint64_t tex;   /* XXH3-64 of the GS memory blocks (or of the expanded texels) */
    uint64_t clut;  /* XXH3-64 of the index-ordered 32-bit CLUT, 0 without a palette */
    uint32_t bits;  /* PSM | TW << 6 | TH << 10 (| TEXA for 16/24-bit) */
    uint32_t rw, rh; /* region size, 0 for the whole TW x TH texture */
} P4TexReplaceKey;

/* GS PSM numbers of the formats the key covers. */
#define P4_PSMCT32 0x00u
#define P4_PSMCT24 0x01u
#define P4_PSMCT16 0x02u
#define P4_PSMT8 0x13u
#define P4_PSMT4 0x14u

/* Pure key computation (no GL, no files): `texels` are the GS texel values of a tw x th (powers of two) texture in raster order:
 * one byte per texel for PSMT8 / PSMT4 (the index), four (R, G, B, A as the GS stores them, PS2 alpha) for PSMCT32. `clut` is the
 * index-ordered CLUT as the GS CLUT buffer holds it (16 or 256 32-bit RGBA entries), NULL without a palette.
 * Returns 0, or -1 for a format / size it does not cover. Thread-safe. */
int p4gl_texreplace_key(uint32_t psm, uint32_t tw, uint32_t th, const uint8_t *texels, const uint8_t *clut, P4TexReplaceKey *out);
/* The PCSX2 file name stem of a key (no extension), e.g. "8f2c...-1b0e...-00005993". */
void p4gl_texreplace_key_name(const P4TexReplaceKey *k, char *buf, size_t cap);

/* The key of a raster's pixels: `format` is the raster's cFormat (PAL8 / PAL4 / 8888 are covered), `pixels` its linear shadow (`stride` bytes a row,
 * the port's 8888 alpha doubled), `palette` its palette as the raster holds it (GS CLUT memory order, PS2 alpha; NULL for 8888). `scratch` is the caller's
 * buffer of at least 1024 * 1024 * 4 bytes. Returns 0, or -1 for a raster the scheme does not cover. Thread-safe. */
int p4gl_texreplace_raster_key(uint32_t format, int32_t width, int32_t height, int32_t stride, const uint8_t *pixels, const uint8_t *palette,
                               uint8_t *scratch, P4TexReplaceKey *out);

/* A scanned pack folder. */
typedef struct P4TexReplaceFile {
    P4TexReplaceKey key;
    uint32_t path; /* offset into paths */
    uint8_t dds;
} P4TexReplaceFile;

typedef struct P4TexReplacePack {
    P4TexReplaceFile *files;
    uint32_t count, cap;
    uint32_t *index; /* open addressing: file + 1, 0 empty */
    uint32_t mask;
    char *paths;
    size_t pathsLen, pathsCap;
    uint32_t skipped, duplicates;
} P4TexReplacePack;

/* Scans `dir` (recursively, the way PCSX2 does: names it cannot parse are skipped, the first file of a key wins). 0, or -1 when nothing usable is there. */
int p4gl_texreplace_scan(const char *dir, P4TexReplacePack *pack);
void p4gl_texreplace_free(P4TexReplacePack *pack);
/* The file of a key, or NULL. */
const P4TexReplaceFile *p4gl_texreplace_find(const P4TexReplacePack *pack, const P4TexReplaceKey *k);
static inline const char *p4gl_texreplace_path(const P4TexReplacePack *pack, const P4TexReplaceFile *f) { return pack->paths + f->path; }

/* Set by the mods gate (src/platform/mod/modgate.h) when it armed a pack: called with the path of every file of the pack folder before it is read
 * (PCSX2 sources, a native pack's blobs and index; p4gl_texpack.c, worker threads). Nonzero = not the file the launch plan froze: the file is not
 * used, and the gate posts a stop that the game thread carries out at its next frame through p4gl_texreplace_guard_poll (called by
 * p4gl_raster_texpack_frame; never an exit from a worker). NULL: no check. The cache p4gl_texpack.c writes itself is not the pack and is not checked. */
extern int (*p4gl_texreplace_guard)(const char *path);
extern void (*p4gl_texreplace_guard_poll)(void);
/* Set by the mods gate: the pack folder its launch plan admitted (NULL: no pack this run, whatever the environment says: a refused or safe
 * run never starts the pack readers), and the readers' start reported back (on = 1; else why: the run shows the original textures, and the
 * gate's admission receipt says so). NULL pointers (a tool without the gate): the environment's pack, nothing reported. */
extern const char *(*p4gl_texpack_admitted)(void);
extern void (*p4gl_texpack_report)(int on, const char *why);

#endif
