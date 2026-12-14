/* Texture packs: p4gl_texpack.h, docs/p3/TEXTURE-REPLACE.md.
 *
 * Threads. The game thread fingerprints an upload (XXH3-128), looks it up in its own cache (no lock), and when it is unknown queues a
 * job and uploads the original. Worker threads (P4PC_TEXTURE_THREADS, default 2, below normal priority) compute the P4TEX-V1 key,
 * find the replacement in the native index (or, failing that, by its PCSX2 name, which is then remembered under the P4TEX-V1 key),
 * read its blob or convert the PCSX2 file into one, and post the GPU-ready image. The game thread collects the results once a frame
 * (p4gl_texpack_poll) and uploads them, compressed, within a per-frame budget. Between jobs the workers convert the rest of a PCSX2
 * pack (once; resumed after an interruption: a blob is written under a temporary name and renamed when complete).
 *
 * Files. A native pack folder (or the cache of a converted PCSX2 pack, <data>/texture-cache/<name>-<hash>/<bc|astc>/) holds
 * `p4texpack.idx` (text, versioned) and `blobs/<name>.p4tx` (p4texconv.h). The index lines are
 *     P4TEXPACK 1
 *     target bc|astc
 *     blob <name> <source size> <source mtime>      a converted (or shipped) texture
 *     map <p4tex-v1 hex> <name>                     the P4TEX-V1 key that names it
 * A blob whose name parses as a PCSX2 name can also be found by that name. */
#include "p4gl_texpack.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "p4gl_texreplace.h"
#include "p4texconv.h"
#include "../platform/config/p4cfg.h"
#include "p4pc/hostpath.h"
#include "p4pc/os.h"
#include "p4pc/platform.h"
#include "p4pc/texture_key.h"

#define XXH_INLINE_ALL
#define XXH_NO_STREAM_DEPRECATED
#include "xxhash/xxhash.h"

#define TP_GL_TEXTURE_MAX_LEVEL 0x813Du
#define TP_GL_LINEAR_MIPMAP_LINEAR 0x2703u
#define TP_GL_RGBA_S3TC_DXT1 0x83F1u
#define TP_GL_RGBA_S3TC_DXT3 0x83F2u
#define TP_GL_RGBA_S3TC_DXT5 0x83F3u
#define TP_GL_RGBA_BPTC_UNORM 0x8E8Cu
#define TP_GL_RGBA_ASTC_4x4 0x93B0u

int p4gl_texpack_on;

enum { BLOB_UNKNOWN = 0, BLOB_ONDISK, BLOB_FAILED, BLOB_CONVERTING };

typedef struct Blob {
    char name[72];
    uint32_t file;     /* the PCSX2 file it comes from, UINT32_MAX for a native blob */
    uint8_t state;
    uint8_t dup;  /* a later file of a key another file has (PCSX2 uses the first): never converted */
    uint8_t todo; /* counted in the bulk conversion's total */
    uint64_t srcSize;
    int64_t srcMtime;
} Blob;

typedef struct MapEnt {
    uint8_t key[32];
    uint32_t blob; /* + 1; 0 empty */
} MapEnt;

typedef struct Job {
    struct Job *next;
    P4TexPackFp fp;
    P4TexPackUpload u;
    uint8_t *mem; /* owns the copies u points at */
    uint64_t queuedNs;
} Job;

typedef struct Result {
    struct Result *next;
    P4TexPackFp fp;
    int state;
    P4TxImage img;   /* READY: the GPU-ready levels (owned) */
    char name[72];   /* the blob's name (the PCSX2 stem for a PCSX2 pack), or "" */
    char key[65];    /* the P4TEX-V1 key */
    uint8_t how;     /* 0 miss, 1 native map, 2 PCSX2 name (learned now), 3 converted now */
    uint32_t w, h;
    double workMs, waitMs;
} Result;

static struct {
    int inited, cli;
    char packDir[1024], cacheDir[1024], blobDir[1100], idxPath[1100];
    int native, target, threads;
    unsigned gpuFormats; /* 1 << P4TxFormat */
    SDL_Mutex *mu;
    SDL_Condition *cv;
    Job *jobHead, *jobTail;
    uint32_t jobs;
    Result *resHead, *resTail;
    int quit, setupDone, setupFailed;
    /* the index (workers, under mu) */
    P4TexReplacePack pcsx2;
    Blob *blobs;
    uint32_t nblobs, capBlobs;
    uint32_t *byName; /* open addressing over blob names: blob + 1 */
    uint32_t byNameMask;
    MapEnt *map;
    uint32_t mapMask, mapCount;
    int dirty;
    uint64_t lastSave;
    /* the bulk conversion */
    int bulk;
    int noConvert; /* [textures] convert = none (Android's default): a PCSX2 file without a converted blob is not converted, the original stays */
    uint32_t bulkNext, bulkDone, bulkTodo, bulkConverted;
    uint64_t bulkStart, bulkLastLog, bulkBytes;
    P4TxStats stats;
    FILE *log;
} T;

/* ---------------------------------------------------------------- small helpers */

static uint64_t nowNs(void) { return p4_os_now_ns(); }

static int hexByte(const char *s)
{
    int v = 0;
    for (int i = 0; i < 2; i++) {
        const char c = s[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0';
        else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
        else return -1;
    }
    return v;
}

static int keyFromHex(const char *hex, uint8_t key[32])
{
    for (int i = 0; i < 32; i++) {
        const int b = hexByte(hex + i * 2);
        if (b < 0) return -1;
        key[i] = (uint8_t)b;
    }
    return hex[64] == 0 || hex[64] == ' ' || hex[64] == '\n' || hex[64] == '\r' ? 0 : -1;
}

static void hexFromKey(const uint8_t key[32], char hex[65])
{
    static const char d[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        hex[i * 2] = d[key[i] >> 4];
        hex[i * 2 + 1] = d[key[i] & 15];
    }
    hex[64] = 0;
}

/* `pack`: a file of the pack folder (a PCSX2 source, a native pack's blob or index): the mods gate checks it against the launch plan first. The cache
 * this unit writes itself (a converted PCSX2 pack) is not the player's pack and is not in the plan. */
static uint8_t *readFile(const char *path, size_t *size, int pack)
{
    FILE *f;
    uint8_t *buf = NULL;
    long n;

    *size = 0;
    if (pack && p4gl_texreplace_guard != NULL && p4gl_texreplace_guard(path) != 0) return NULL; /* the mods gate refused it */
    f = p4_os_fopen_utf8(path, "rb");
    if (f == NULL) return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && n < (1L << 30) && fseek(f, 0, SEEK_SET) == 0) {
        buf = malloc((size_t)n);
        if (buf != NULL && fread(buf, 1, (size_t)n, f) != (size_t)n) {
            free(buf);
            buf = NULL;
        }
        if (buf != NULL) *size = (size_t)n;
    }
    fclose(f);
    return buf;
}

/* writes `n` bytes to `path` through a temporary file of this thread, renamed over it when complete */
static int writeAtomic(const char *path, const void *data, size_t n)
{
    char tmp[1200];
    FILE *f;
    int ok;

    snprintf(tmp, sizeof tmp, "%s.%llx.tmp", path, (unsigned long long)SDL_GetCurrentThreadID());
    f = p4_os_fopen_utf8(tmp, "wb");
    if (f == NULL) return -1;
    ok = fwrite(data, 1, n, f) == n;
    ok = fclose(f) == 0 && ok;
    if (!ok || p4_os_replace_file(tmp, path) != 0) {
        p4_os_remove_utf8(tmp);
        return -1;
    }
    return 0;
}

/* ---------------------------------------------------------------- the index (under T.mu) */

static uint32_t nameHash(const char *s) { return (uint32_t)XXH3_64bits(s, strlen(s)); }

static void byNameRebuild(void)
{
    uint32_t size = 64;
    while (size < T.nblobs * 2u + 2u) size *= 2u;
    free(T.byName);
    T.byName = calloc(size, sizeof *T.byName);
    T.byNameMask = size - 1u;
    if (T.byName == NULL) return;
    for (uint32_t b = 0; b < T.nblobs; b++) {
        uint32_t i = nameHash(T.blobs[b].name) & T.byNameMask;
        while (T.byName[i] != 0) {
            if (strcmp(T.blobs[T.byName[i] - 1u].name, T.blobs[b].name) == 0) break;
            i = (i + 1u) & T.byNameMask;
        }
        if (T.byName[i] == 0) T.byName[i] = b + 1u;
    }
}

static int64_t blobByName(const char *name)
{
    if (T.byName == NULL) return -1;
    for (uint32_t i = nameHash(name) & T.byNameMask; T.byName[i] != 0; i = (i + 1u) & T.byNameMask) {
        if (strcmp(T.blobs[T.byName[i] - 1u].name, name) == 0) return (int64_t)T.byName[i] - 1;
    }
    return -1;
}

static int64_t addBlob(const char *name, uint32_t file)
{
    if (T.nblobs == T.capBlobs) {
        const uint32_t cap = T.capBlobs ? T.capBlobs * 2u : 1024u;
        Blob *b = realloc(T.blobs, (size_t)cap * sizeof *b);
        if (b == NULL) return -1;
        T.blobs = b;
        T.capBlobs = cap;
    }
    Blob *b = &T.blobs[T.nblobs];
    memset(b, 0, sizeof *b);
    snprintf(b->name, sizeof b->name, "%s", name);
    b->file = file;
    return T.nblobs++;
}

static uint32_t mapSlot(const uint8_t key[32])
{
    uint32_t h;
    memcpy(&h, key, 4); /* SHA-256 bytes: already uniform */
    return h & T.mapMask;
}

static int64_t mapFind(const uint8_t key[32])
{
    if (T.map == NULL) return -1;
    for (uint32_t i = mapSlot(key); T.map[i].blob != 0; i = (i + 1u) & T.mapMask) {
        if (memcmp(T.map[i].key, key, 32) == 0) return (int64_t)T.map[i].blob - 1;
    }
    return -1;
}

static void mapPut(const uint8_t key[32], uint32_t blob)
{
    if (T.map == NULL || (T.mapCount + 1u) * 2u > T.mapMask + 1u) {
        const uint32_t size = T.map == NULL ? 4096u : (T.mapMask + 1u) * 2u;
        MapEnt *old = T.map;
        const uint32_t oldSize = T.map == NULL ? 0 : T.mapMask + 1u;
        MapEnt *m = calloc(size, sizeof *m);
        if (m == NULL) return;
        T.map = m;
        T.mapMask = size - 1u;
        T.mapCount = 0;
        for (uint32_t i = 0; i < oldSize; i++) {
            if (old[i].blob != 0) mapPut(old[i].key, old[i].blob - 1u);
        }
        free(old);
    }
    uint32_t i = mapSlot(key);
    for (; T.map[i].blob != 0; i = (i + 1u) & T.mapMask) {
        if (memcmp(T.map[i].key, key, 32) == 0) {
            T.map[i].blob = blob + 1u;
            return;
        }
    }
    memcpy(T.map[i].key, key, 32);
    T.map[i].blob = blob + 1u;
    T.mapCount++;
}

static void blobPath(const Blob *b, char *out, size_t cap) { snprintf(out, cap, "%s/%s.p4tx", T.blobDir, b->name); }

static void sourceStat(const char *path, uint64_t *size, int64_t *mtime)
{
    SDL_PathInfo info;
    *size = 0;
    *mtime = 0;
    if (SDL_GetPathInfo(path, &info)) {
        *size = info.size;
        *mtime = (int64_t)(info.modify_time / 1000000000);
    }
}

/* Writes the index (under T.mu; the text is built under the lock, written after). */
static void saveIndex(void)
{
    size_t cap = 64 + (size_t)T.nblobs * 120u + (size_t)T.mapCount * 150u, n = 0;
    char *buf;

    if (T.native || T.cacheDir[0] == 0) {
        T.dirty = 0;
        return;
    }
    buf = malloc(cap);
    if (buf == NULL) return;
    n += (size_t)snprintf(buf + n, cap - n, "P4TEXPACK 1\ntarget %s\n", T.target == P4TX_TARGET_ASTC ? "astc" : "bc");
    for (uint32_t b = 0; b < T.nblobs; b++) {
        if (T.blobs[b].state != BLOB_ONDISK) continue;
        n += (size_t)snprintf(buf + n, cap - n, "blob %s %llu %lld\n", T.blobs[b].name, (unsigned long long)T.blobs[b].srcSize,
                              (long long)T.blobs[b].srcMtime);
    }
    for (uint32_t i = 0; T.map != NULL && i <= T.mapMask; i++) {
        char hex[65];
        if (T.map[i].blob == 0) continue;
        hexFromKey(T.map[i].key, hex);
        n += (size_t)snprintf(buf + n, cap - n, "map %s %s\n", hex, T.blobs[T.map[i].blob - 1u].name);
    }
    T.dirty = 0;
    T.lastSave = nowNs();
    SDL_UnlockMutex(T.mu);
    if (writeAtomic(T.idxPath, buf, n) != 0) {
        fprintf(stderr, "p4texpack: cannot write %s\n", T.idxPath);
    }
    SDL_LockMutex(T.mu);
    free(buf);
}

/* Parses an index read by the caller (under T.mu; the read itself is not: a slow disk must not hold the lock the game thread's submit takes): a native
 * pack's (its blobs are the pack) or a PCSX2 pack's cache (its blobs must match a pack file of the same size and time). Frees `text`. */
static void loadIndex(uint8_t *text, size_t size)
{
    char *line, *end;
    int version = 0;
    uint32_t blobs = 0, maps = 0, stale = 0;

    if (text == NULL) return;
    text = realloc(text, size + 1);
    if (text == NULL) return;
    text[size] = 0;
    for (line = (char *)text; line != NULL && *line; line = end) {
        end = strchr(line, '\n');
        if (end != NULL) *end++ = 0;
        size_t len = strlen(line);
        if (len && line[len - 1] == '\r') line[--len] = 0;
        if (strncmp(line, "P4TEXPACK ", 10) == 0) {
            version = atoi(line + 10);
        } else if (version != 1) {
            break;
        } else if (strncmp(line, "blob ", 5) == 0) {
            char name[72];
            unsigned long long sz = 0;
            long long mt = 0;
            if (sscanf(line + 5, "%71s %llu %lld", name, &sz, &mt) < 1) continue;
            int64_t b = blobByName(name);
            if (T.native) {
                if (b < 0) {
                    b = addBlob(name, UINT32_MAX);
                    if (b < 0) continue;
                    if (T.byName == NULL || T.nblobs * 2u > T.byNameMask) {
                        byNameRebuild();
                    } else {
                        uint32_t i = nameHash(name) & T.byNameMask;
                        while (T.byName[i] != 0) i = (i + 1u) & T.byNameMask;
                        T.byName[i] = (uint32_t)b + 1u;
                    }
                }
                T.blobs[b].state = BLOB_ONDISK;
                blobs++;
            } else if (b >= 0 && T.blobs[b].srcSize == sz && T.blobs[b].srcMtime == (int64_t)mt) {
                T.blobs[b].state = BLOB_ONDISK;
                blobs++;
            } else {
                stale++;
            }
        } else if (strncmp(line, "map ", 4) == 0 && len > 4 + 64 + 1) {
            uint8_t key[32];
            const int64_t b = blobByName(line + 4 + 65);
            if (keyFromHex(line + 4, key) == 0 && b >= 0) {
                mapPut(key, (uint32_t)b);
                maps++;
            }
        }
    }
    free(text);
    if (version != 1) {
        fprintf(stderr, "p4texpack: %s is not a version 1 index: ignored\n", T.idxPath);
        return;
    }
    fprintf(stderr, "p4texpack: index %s: %u textures ready, %u keys known%s\n", T.idxPath, blobs, maps,
            stale ? " (some converted textures are older than the pack's files: they are converted again)" : "");
    (void)stale;
}

/* ---------------------------------------------------------------- workers */

static int gpuHas(uint32_t format) { return (T.gpuFormats >> format) & 1u; }

/* The GPU-ready image of a blob: its file, else converted from its PCSX2 file now. Unlocked; may take seconds. */
static int blobImage(uint32_t b, P4TxImage *out, int *converted)
{
    char path[1200];
    size_t size;
    uint8_t *data;
    P4TxImage view;

    *converted = 0;
    SDL_LockMutex(T.mu);
    while (T.blobs[b].state == BLOB_CONVERTING) SDL_WaitCondition(T.cv, T.mu);
    const uint8_t state = T.blobs[b].state;
    const uint32_t file = T.blobs[b].file;
    if (state == BLOB_FAILED) {
        SDL_UnlockMutex(T.mu);
        return -1;
    }
    if (state != BLOB_ONDISK) T.blobs[b].state = BLOB_CONVERTING;
    blobPath(&T.blobs[b], path, sizeof path);
    SDL_UnlockMutex(T.mu);

    if (state == BLOB_ONDISK) {
        data = readFile(path, &size, T.native);
        if (data != NULL && p4tx_blob_read(data, size, &view) == 0) {
            /* copy the levels out of the file buffer (they are freed level by level later) */
            memset(out, 0, sizeof *out);
            out->format = view.format;
            out->w = view.w;
            out->h = view.h;
            for (uint32_t i = 0; i < view.levels; i++) {
                out->lv[i] = view.lv[i];
                out->lv[i].data = malloc(view.lv[i].size);
                if (out->lv[i].data == NULL) { p4tx_image_free(out); free(data); return -1; }
                memcpy(out->lv[i].data, view.lv[i].data, view.lv[i].size);
                out->levels = i + 1u;
            }
            free(data);
            return 0;
        }
        free(data);
        if (T.native || file == UINT32_MAX) {
            fprintf(stderr, "p4texpack: %s is missing or damaged\n", path);
            SDL_LockMutex(T.mu);
            T.blobs[b].state = BLOB_FAILED;
            SDL_UnlockMutex(T.mu);
            return -1;
        }
        SDL_LockMutex(T.mu);
        T.blobs[b].state = BLOB_CONVERTING; /* the index said converted, the file says no: again */
        SDL_UnlockMutex(T.mu);
    }
    if (file == UINT32_MAX || T.noConvert) {
        SDL_LockMutex(T.mu);
        T.blobs[b].state = BLOB_FAILED;
        SDL_BroadcastCondition(T.cv);
        SDL_UnlockMutex(T.mu);
        return -1;
    }
    /* convert the PCSX2 file */
    const char *src = p4gl_texreplace_path(&T.pcsx2, &T.pcsx2.files[file]);
    uint64_t srcSize;
    int64_t srcMtime;
    sourceStat(src, &srcSize, &srcMtime);
    data = readFile(src, &size, 1);
    P4TxStats st;
    memset(&st, 0, sizeof st);
    int rc = data != NULL ? p4tx_convert(data, size, 1, T.target, out, &st) : -1;
    free(data);
    size_t blobBytes = 0;
    if (rc == 0) {
        blobBytes = p4tx_blob_size(out);
        uint8_t *buf = malloc(blobBytes);
        if (buf == NULL || p4tx_blob_write(out, buf, blobBytes) != blobBytes || writeAtomic(path, buf, blobBytes) != 0) {
            if (T.cacheDir[0]) fprintf(stderr, "p4texpack: cannot write %s\n", path);
            blobBytes = 0;
        }
        free(buf);
    } else {
        fprintf(stderr, "p4texpack: cannot convert %s\n", src);
    }
    SDL_LockMutex(T.mu);
    T.blobs[b].state = rc != 0 ? BLOB_FAILED : blobBytes ? BLOB_ONDISK : BLOB_UNKNOWN;
    T.blobs[b].srcSize = srcSize;
    T.blobs[b].srcMtime = srcMtime;
    T.stats.files += st.files;
    T.stats.reusedFiles += st.reusedFiles;
    T.stats.reencodedFiles += st.reencodedFiles;
    T.stats.failed += st.failed + (data == NULL);
    T.stats.blocksKept += st.blocksKept;
    T.stats.blocksReencoded += st.blocksReencoded;
    T.stats.mipLevelsMade += st.mipLevelsMade;
    T.stats.texelsEncoded += st.texelsEncoded;
    if (st.maxErr > T.stats.maxErr) T.stats.maxErr = st.maxErr;
    T.bulkBytes += blobBytes;
    if (blobBytes) T.dirty = 1;
    SDL_BroadcastCondition(T.cv);
    SDL_UnlockMutex(T.mu);
    *converted = 1;
    return rc;
}

static void post(Result *r)
{
    SDL_LockMutex(T.mu);
    if (T.resTail) T.resTail->next = r;
    else T.resHead = r;
    T.resTail = r;
    SDL_UnlockMutex(T.mu);
}

static void runJob(Job *j)
{
    const uint64_t t0 = nowNs();
    Result *r = calloc(1, sizeof *r);
    P4TexturePixels px;
    char hex[P4_TEXTURE_KEY_HEX + 1];
    uint8_t key[32];
    int64_t b = -1;

    if (r == NULL) return;
    r->fp = j->fp;
    r->state = P4TEXPACK_MISS;
    r->w = j->u.width;
    r->h = j->u.height;
    r->waitMs = (double)(t0 - j->queuedNs) / 1e6;
    memset(&px, 0, sizeof px);
    px.width = j->u.width;
    px.height = j->u.height;
    px.format = j->u.texFormat;
    px.palette_format = j->u.palFormat;
    px.palette_entries = j->u.paletteEntries;
    px.rgba = j->u.rgba;
    px.palette = j->u.palette;
    if (p4_texture_key(&px, hex) == 0 && keyFromHex(hex, key) == 0) {
        memcpy(r->key, hex, sizeof r->key);
        SDL_LockMutex(T.mu);
        b = mapFind(key);
        SDL_UnlockMutex(T.mu);
        if (b >= 0) r->how = 1;
    }
    if (b < 0 && T.pcsx2.count != 0 && j->u.shadow != NULL) {
        uint8_t *scratch = malloc((size_t)1024 * 1024 * 4u);
        P4TexReplaceKey rk;
        if (scratch != NULL &&
            p4gl_texreplace_raster_key(j->u.cFormat, (int32_t)j->u.width, (int32_t)j->u.height, j->u.stride, j->u.shadow, j->u.gsPalette, scratch, &rk) == 0) {
            p4gl_texreplace_key_name(&rk, r->name, sizeof r->name);
            const P4TexReplaceFile *f = p4gl_texreplace_find(&T.pcsx2, &rk);
            if (f != NULL) {
                b = (int64_t)(f - T.pcsx2.files);
                r->how = 2;
                if (r->key[0]) {
                    SDL_LockMutex(T.mu);
                    mapPut(key, (uint32_t)b);
                    T.dirty = 1;
                    SDL_UnlockMutex(T.mu);
                }
            }
        }
        free(scratch);
    }
    if (b >= 0) {
        int converted = 0;
        snprintf(r->name, sizeof r->name, "%s", T.blobs[b].name);
        if (blobImage((uint32_t)b, &r->img, &converted) == 0) {
            if (converted) r->how = 3;
            if (!gpuHas(r->img.format)) { /* a GPU without the format: decoded here */
                P4TxImage rgba;
                if (p4tx_decode(&r->img, &rgba) == 0) {
                    p4tx_image_free(&r->img);
                    r->img = rgba;
                } else {
                    p4tx_image_free(&r->img);
                }
            }
            if (r->img.levels) r->state = P4TEXPACK_READY;
        }
    }
    r->workMs = (double)(nowNs() - t0) / 1e6;
    post(r);
}

static void logBulk(int final)
{
    const double s = (double)(nowNs() - T.bulkStart) / 1e9;
    fprintf(stderr, "p4texpack: converting %s for %s: %u / %u textures (%.0f%%), %.1f MB written, %.0f s%s\n", T.packDir,
            T.target == P4TX_TARGET_ASTC ? "ASTC" : "BC", T.bulkDone, T.bulkTodo, T.bulkTodo ? 100.0 * T.bulkDone / T.bulkTodo : 100.0,
            (double)T.bulkBytes / 1048576.0, s, final ? " (done)" : "");
    if (final) {
        fprintf(stderr, "p4texpack: conversion: %llu files read, %llu kept their BC blocks (%llu blocks remapped in place, %llu encoded again, largest difference %u), "
                        "%llu encoded (%llu Mtexels through an encoder, %llu mip levels made), %llu failed\n",
                (unsigned long long)T.stats.files, (unsigned long long)T.stats.reusedFiles, (unsigned long long)T.stats.blocksKept,
                (unsigned long long)T.stats.blocksReencoded, (unsigned)T.stats.maxErr, (unsigned long long)T.stats.reencodedFiles,
                (unsigned long long)(T.stats.texelsEncoded / 1000000u), (unsigned long long)T.stats.mipLevelsMade, (unsigned long long)T.stats.failed);
    }
    T.bulkLastLog = nowNs();
}

/* one bulk step: the next PCSX2 file without a blob (called with T.mu held; returns with it held) */
static void bulkStep(void)
{
    const uint32_t b = T.bulkNext++;
    if (!T.blobs[b].todo) return;
    if (T.blobs[b].state != BLOB_UNKNOWN) { /* a lookup converted it first */
        T.bulkDone++;
        return;
    }
    SDL_UnlockMutex(T.mu);
    P4TxImage img;
    int converted = 0;
    if (blobImage(b, &img, &converted) == 0) p4tx_image_free(&img);
    SDL_LockMutex(T.mu);
    T.bulkDone++;
    if (converted) T.bulkConverted++;
}

static int setup(void);

static int SDLCALL worker(void *arg)
{
    const int first = (int)(intptr_t)arg == 0;

    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    if (first) {
        const int rc = setup();
        SDL_LockMutex(T.mu);
        T.setupDone = 1;
        T.setupFailed = rc != 0;
        SDL_BroadcastCondition(T.cv);
        SDL_UnlockMutex(T.mu);
    }
    SDL_LockMutex(T.mu);
    while (!T.setupDone) SDL_WaitCondition(T.cv, T.mu);
    while (!T.quit && !T.setupFailed) {
        if (T.jobHead != NULL) {
            Job *j = T.jobHead;
            T.jobHead = j->next;
            if (T.jobHead == NULL) T.jobTail = NULL;
            T.jobs--;
            SDL_UnlockMutex(T.mu);
            runJob(j);
            free(j->mem);
            free(j);
            SDL_LockMutex(T.mu);
        } else if (T.bulk && T.bulkNext < T.nblobs) {
            bulkStep();
            if (T.cli || nowNs() - T.bulkLastLog > 10000000000ull) logBulk(0);
        } else {
            if (T.bulk && T.bulkNext >= T.nblobs && T.bulkDone >= T.bulkTodo) {
                T.bulk = 0;
                logBulk(1);
                saveIndex();
                SDL_BroadcastCondition(T.cv);
            }
            if (T.dirty && nowNs() - T.lastSave > 5000000000ull) {
                saveIndex();
                continue;
            }
            SDL_WaitConditionTimeout(T.cv, T.mu, 1000);
        }
        if (T.dirty && nowNs() - T.lastSave > 30000000000ull) saveIndex();
    }
    SDL_UnlockMutex(T.mu);
    return 0;
}

/* ---------------------------------------------------------------- setup (the first worker) */

static int setup(void)
{
    char probe[1200];
    const uint64_t t0 = nowNs();

    p4tx_init();
    snprintf(probe, sizeof probe, "%s/p4texpack.idx", T.packDir);
    T.native = SDL_GetPathInfo(probe, NULL);
    if (T.native) {
        snprintf(T.cacheDir, sizeof T.cacheDir, "%s", T.packDir);
    } else {
        if (p4gl_texreplace_scan(T.packDir, &T.pcsx2) != 0) {
            fprintf(stderr, "p4texpack: %s holds no texture pack (no p4texpack.idx, no PCSX2 replacement files): texture packs are off\n", T.packDir);
            return -1;
        }
        for (uint32_t i = 0; i < T.pcsx2.count; i++) {
            char name[72];
            p4gl_texreplace_key_name(&T.pcsx2.files[i].key, name, sizeof name);
            if (addBlob(name, i) < 0) return -1;
            T.blobs[i].dup = p4gl_texreplace_find(&T.pcsx2, &T.pcsx2.files[i].key) != &T.pcsx2.files[i];
            sourceStat(p4gl_texreplace_path(&T.pcsx2, &T.pcsx2.files[i]), &T.blobs[i].srcSize, &T.blobs[i].srcMtime);
        }
        fprintf(stderr, "p4texpack: PCSX2 pack %s: %u replacement files (%u names skipped, %u duplicate keys), scanned in %.0f ms\n", T.packDir,
                (unsigned)T.pcsx2.count, (unsigned)T.pcsx2.skipped, (unsigned)T.pcsx2.duplicates, (double)(nowNs() - t0) / 1e6);
    }
    byNameRebuild();
    snprintf(T.blobDir, sizeof T.blobDir, "%s/blobs", T.cacheDir);
    snprintf(T.idxPath, sizeof T.idxPath, "%s/p4texpack.idx", T.cacheDir);
    if (!T.native && T.cacheDir[0]) {
        if (!SDL_CreateDirectory(T.blobDir)) {
            fprintf(stderr, "p4texpack: cannot make %s (%s): converted textures are not kept\n", T.blobDir, SDL_GetError());
        }
    }
    size_t idxSize;
    uint8_t *idxText = readFile(T.idxPath, &idxSize, T.native);
    SDL_LockMutex(T.mu);
    loadIndex(idxText, idxSize);
    if (!T.native) {
        uint32_t todo = 0;
        for (uint32_t b = 0; b < T.nblobs; b++) {
            T.blobs[b].todo = T.blobs[b].file != UINT32_MAX && !T.blobs[b].dup && T.blobs[b].state == BLOB_UNKNOWN;
            todo += T.blobs[b].todo;
        }
        T.bulkTodo = todo;
        T.bulkStart = T.bulkLastLog = nowNs();
        if (todo && T.noConvert) {
            fprintf(stderr, "p4texpack: %u of %u textures of %s are not converted, and this device does not convert ([textures] convert = none, the "
                            "default on Android): they keep the game's textures. Convert the pack on a desktop (p3pc --convert-textures FOLDER --astc) and "
                            "copy the result to the phone, or set convert = used (docs/p3/TEXTURE-REPLACE.md \"Android\")\n",
                    todo, T.nblobs, T.packDir);
            T.bulk = 0;
        } else if (todo && T.bulk) {
            fprintf(stderr, "p4texpack: converting %u textures of %s into %s in the background (%d threads; once: kept for later runs)\n", todo,
                    T.packDir, T.cacheDir, T.threads);
        } else {
            if (todo)
                fprintf(stderr, "p4texpack: %u of %u textures of %s not converted yet: each is converted when the game first shows it (kept in %s; "
                                "[textures] convert = all, or p3pc --convert-textures, converts the whole pack)\n",
                        todo, T.nblobs, T.packDir, T.cacheDir);
            T.bulk = 0;
        }
    }
    SDL_UnlockMutex(T.mu);
    return 0;
}

/* <data>/texture-cache/<folder name>-<hash of the path>/<bc|astc> */
static void cacheDirFor(const char *pack, int target, const char *base)
{
    const char *name = pack + strlen(pack);
    char clean[48];
    size_t n = 0;
    char *pref = NULL;

    while (name > pack && (name[-1] == '/' || name[-1] == '\\')) name--;
    const char *end = name;
    while (name > pack && name[-1] != '/' && name[-1] != '\\') name--;
    for (const char *p = name; p < end && n + 1 < sizeof clean; p++) clean[n++] = (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ? *p : '_';
    clean[n] = 0;
    if (base == NULL || base[0] == 0) {
        pref = p4cfg_pref_dir();
        base = pref;
    }
    if (base == NULL) {
        T.cacheDir[0] = 0;
        return;
    }
    snprintf(T.cacheDir, sizeof T.cacheDir, "%s%stexture-cache/%s-%08x/%s", base,
             base[strlen(base) - 1] == '/' || base[strlen(base) - 1] == '\\' ? "" : "/", clean[0] ? clean : "pack",
             (unsigned)XXH3_64bits(pack, strlen(pack)), target == P4TX_TARGET_ASTC ? "astc" : "bc");
    if (pref) SDL_free(pref);
}

static int start(const char *dir, int target, const char *cacheBase, int threads, int bulk)
{
    snprintf(T.packDir, sizeof T.packDir, "%s", dir);
    T.target = target;
    T.threads = threads < 1 ? 1 : threads > 8 ? 8 : threads;
    T.bulk = bulk;
    cacheDirFor(T.packDir, target, cacheBase);
    T.mu = SDL_CreateMutex();
    T.cv = SDL_CreateCondition();
    if (T.mu == NULL || T.cv == NULL) return -1;
    for (int i = 0; i < T.threads; i++) {
        SDL_Thread *t = SDL_CreateThread(worker, "p4texpack", (void *)(intptr_t)i);
        if (t == NULL) return i == 0 ? -1 : 0;
        SDL_DetachThread(t);
    }
    return 0;
}

static void atExit(void)
{
    if (T.mu != NULL && SDL_TryLockMutex(T.mu)) {
        T.quit = 1;
        if (T.dirty) saveIndex();
        SDL_UnlockMutex(T.mu);
    }
}

void p4gl_texpack_init(void)
{
    const char *dir, *v;
    unsigned caps;

    if (T.inited) return;
    T.inited = 1;
    /* the environment only: the loader puts `[textures] pack` and `--textures` there and the mods gate (src/platform/mod/modgate.h) admits, freezes or
     * clears it (safe mode, a refused plan) before the first upload */
    if (p4gl_texpack_admitted != NULL) {
        dir = p4gl_texpack_admitted(); /* the plan's pack folder, never an ambient variable */
    } else {
        dir = p4_host_getenv("P4PC_TEXTURE_PACK");
        if (dir == NULL || dir[0] == 0) dir = p4_host_getenv("P4PC_TEXTURE_REPLACE"); /* the prototype's name */
    }
    if (dir == NULL || dir[0] == 0) return;
    caps = p4gl_gl_caps();
    {
        /* a software renderer (Mesa llvmpipe / softpipe, SwiftShader) decodes a compressed texel at every fetch: a mipmapped BC7 bust-up took minutes
         * a frame on llvmpipe. It gets RGBA8, decoded once by the workers. P4PC_TEXTURE_GPU=rgba does the same anywhere. */
        const char *rend = (const char *)p4gl_glGetString(GL_RENDERER);
        const char *force = getenv("P4PC_TEXTURE_GPU");
        if ((rend != NULL && (strstr(rend, "llvmpipe") || strstr(rend, "softpipe") || strstr(rend, "SwiftShader"))) || (force != NULL && strcmp(force, "rgba") == 0)) {
            caps &= ~(unsigned)(P4GL_CAP_S3TC | P4GL_CAP_BPTC | P4GL_CAP_ASTC);
        }
    }
    T.gpuFormats = 1u << P4TX_RGBA8;
    if (caps & P4GL_CAP_S3TC) T.gpuFormats |= (1u << P4TX_BC1) | (1u << P4TX_BC2) | (1u << P4TX_BC3);
    if (caps & P4GL_CAP_BPTC) T.gpuFormats |= 1u << P4TX_BC7;
    if (caps & P4GL_CAP_ASTC) T.gpuFormats |= 1u << P4TX_ASTC4;
    int target = (caps & P4GL_CAP_ASTC) && !(caps & P4GL_CAP_BPTC) ? P4TX_TARGET_ASTC : P4TX_TARGET_BC;
    v = getenv("P4PC_TEXTURE_TARGET");
    if (v != NULL && strcmp(v, "astc") == 0) target = P4TX_TARGET_ASTC;
    if (v != NULL && strcmp(v, "bc") == 0) target = P4TX_TARGET_BC;
    v = getenv("P4PC_TEXTURE_LOG");
    if (v == NULL || v[0] == 0) v = getenv("P4PC_TEXTURE_REPLACE_LOG");
    if (v != NULL && v[0] != 0) {
        T.log = p4_os_fopen_utf8(v, "w");
        if (T.log) fprintf(T.log, "flip,event,w,h,name,p4tex,how,wait_ms,work_ms,levels,format,bytes\n");
    }
    const char *threads = getenv("P4PC_TEXTURE_THREADS");
    /* [textures] convert: "used" (the default) converts what the game shows, when it first shows it; "all" converts the rest of the pack in the
     * background as well (docs/p3/TEXTURE-REPLACE.md "Disk use") */
    const char *conv = p4cfg_get("textures.convert"); /* P4PC_TEXTURE_CONVERT first */
#ifdef __ANDROID__
    const int convDefault = 0; /* a phone does not convert a PCSX2 pack unless asked: the desktop converts, the phone reads the copy (owner, 12/13) */
#else
    const int convDefault = 1;
#endif
    const int convMode = conv == NULL || conv[0] == 0 ? convDefault : strcmp(conv, "all") == 0 ? 2 : strcmp(conv, "used") == 0 ? 1 : strcmp(conv, "none") == 0 ? 0 : convDefault;
    T.noConvert = convMode == 0;
    if (start(dir, target, getenv("P4PC_TEXTURE_CACHE"), threads != NULL && atoi(threads) > 0 ? atoi(threads) : 2, convMode == 2) != 0) {
        fprintf(stderr, "p4texpack: cannot start the texture pack workers: texture packs are off\n");
        if (p4gl_texpack_report != NULL) p4gl_texpack_report(0, "the texture pack workers cannot start");
        return;
    }
    fprintf(stderr, "p4texpack: texture pack %s (GPU formats:%s%s%s, %s cache %s)\n", dir, (caps & P4GL_CAP_S3TC) ? " bc1-3" : "",
            (caps & P4GL_CAP_BPTC) ? " bc7" : "", (caps & P4GL_CAP_ASTC) ? " astc" : "", target == P4TX_TARGET_ASTC ? "astc" : "bc",
            T.cacheDir[0] ? T.cacheDir : "(none)");
    atexit(atExit);
    p4gl_texpack_on = 1;
    if (p4gl_texpack_report != NULL) p4gl_texpack_report(1, target == P4TX_TARGET_ASTC ? "astc" : "bc");
}

/* ---------------------------------------------------------------- the game thread's cache */

typedef struct CacheEnt {
    P4TexPackFp fp;
    int state;
    P4TxImage img;
    size_t bytes;
    uint64_t lastUse;
    int32_t next; /* chain, -1 end */
    uint8_t used;
} CacheEnt;

#define CACHE_ENTRIES 16384u
#define CACHE_BUCKETS 32768u
static CacheEnt *sCache;
static int32_t *sBucket;
static uint32_t sCacheUsed;
static size_t sCacheBytes, sCacheLimit;
static uint64_t sClock;
static uint64_t cHits, cMisses, cReady, cUploadBytes, cSubmits;

static int cacheInit(void)
{
    if (sCache != NULL) return 0;
    sCache = calloc(CACHE_ENTRIES, sizeof *sCache);
    sBucket = malloc(CACHE_BUCKETS * sizeof *sBucket);
    if (sCache == NULL || sBucket == NULL) return -1;
    for (uint32_t i = 0; i < CACHE_BUCKETS; i++) sBucket[i] = -1;
    const char *mb = getenv("P4PC_TEXTURE_CACHE_MB");
    sCacheLimit = (size_t)(mb != NULL && atoi(mb) > 0 ? atoi(mb) : 384) << 20;
    return 0;
}

static uint32_t bucketOf(const P4TexPackFp *fp) { return (uint32_t)(fp->lo ^ (fp->lo >> 32)) & (CACHE_BUCKETS - 1u); }

static CacheEnt *cacheFind(const P4TexPackFp *fp)
{
    if (sCache == NULL) return NULL;
    for (int32_t i = sBucket[bucketOf(fp)]; i >= 0; i = sCache[i].next) {
        if (sCache[i].fp.lo == fp->lo && sCache[i].fp.hi == fp->hi) return &sCache[i];
    }
    return NULL;
}

static void cacheDrop(CacheEnt *e)
{
    const uint32_t b = bucketOf(&e->fp);
    const int32_t idx = (int32_t)(e - sCache);
    for (int32_t *p = &sBucket[b]; *p >= 0; p = &sCache[*p].next) {
        if (*p == idx) {
            *p = e->next;
            break;
        }
    }
    p4tx_image_free(&e->img);
    sCacheBytes -= e->bytes;
    memset(e, 0, sizeof *e);
    sCacheUsed--;
}

/* the least recently used entry that is not PENDING (its result is still to come) */
static CacheEnt *cacheVictim(int wantImage)
{
    CacheEnt *v = NULL;
    for (uint32_t i = 0; i < CACHE_ENTRIES; i++) {
        CacheEnt *e = &sCache[i];
        if (!e->used || e->state == P4TEXPACK_PENDING || (wantImage && e->bytes == 0)) continue;
        if (v == NULL || e->lastUse < v->lastUse) v = e;
    }
    return v;
}

static CacheEnt *cacheAdd(const P4TexPackFp *fp)
{
    if (cacheInit() != 0) return NULL;
    if (sCacheUsed >= CACHE_ENTRIES - 1u) {
        CacheEnt *v = cacheVictim(0);
        if (v == NULL) return NULL;
        cacheDrop(v);
    }
    for (uint32_t i = 0; i < CACHE_ENTRIES; i++) {
        CacheEnt *e = &sCache[i];
        if (e->used) continue;
        e->used = 1;
        e->fp = *fp;
        e->lastUse = ++sClock;
        e->next = sBucket[bucketOf(fp)];
        sBucket[bucketOf(fp)] = (int32_t)i;
        sCacheUsed++;
        return e;
    }
    return NULL;
}

P4TexPackFp p4gl_texpack_fingerprint(const P4TexPackUpload *u)
{
    XXH3_state_t st;
    const uint32_t head[5] = {u->width, u->height, u->texFormat, u->palFormat, u->paletteEntries};
    XXH128_hash_t h;
    P4TexPackFp fp;

    XXH3_128bits_reset(&st);
    XXH3_128bits_update(&st, head, sizeof head);
    XXH3_128bits_update(&st, u->rgba, (size_t)u->width * u->height * 4u);
    if (u->palette != NULL && u->paletteEntries) XXH3_128bits_update(&st, u->palette, (size_t)u->paletteEntries * 4u);
    h = XXH3_128bits_digest(&st);
    fp.lo = h.low64;
    fp.hi = h.high64;
    return fp;
}

int p4gl_texpack_state(const P4TexPackFp *fp)
{
    CacheEnt *e = cacheFind(fp);
    if (e == NULL) return P4TEXPACK_UNKNOWN;
    e->lastUse = ++sClock;
    return e->state;
}

int p4gl_texpack_submit(const P4TexPackFp *fp, const P4TexPackUpload *u)
{
    const size_t rgbaBytes = (size_t)u->width * u->height * 4u, palBytes = u->palette ? (size_t)u->paletteEntries * 4u : 0;
    const size_t shadowBytes = u->shadow ? (size_t)u->stride * u->height : 0, gsPalBytes = u->gsPalette ? (size_t)u->paletteEntries * 4u : 0;
    Job *j;

    if (!p4gl_texpack_on) return 0;
    SDL_LockMutex(T.mu);
    const int full = T.jobs >= 512 || T.setupFailed;
    SDL_UnlockMutex(T.mu);
    if (full) return 0;
    CacheEnt *e = cacheFind(fp);
    if (e == NULL) e = cacheAdd(fp);
    if (e == NULL) return 0;
    j = calloc(1, sizeof *j);
    if (j == NULL) return 0;
    j->mem = malloc(rgbaBytes + palBytes + shadowBytes + gsPalBytes + 1);
    if (j->mem == NULL) {
        free(j);
        return 0;
    }
    j->fp = *fp;
    j->u = *u;
    uint8_t *p = j->mem;
    memcpy(p, u->rgba, rgbaBytes); j->u.rgba = p; p += rgbaBytes;
    if (palBytes) { memcpy(p, u->palette, palBytes); j->u.palette = p; p += palBytes; }
    if (shadowBytes) { memcpy(p, u->shadow, shadowBytes); j->u.shadow = p; p += shadowBytes; }
    if (gsPalBytes) { memcpy(p, u->gsPalette, gsPalBytes); j->u.gsPalette = p; p += gsPalBytes; }
    j->queuedNs = nowNs();
    e->state = P4TEXPACK_PENDING;
    cSubmits++;
    SDL_LockMutex(T.mu);
    if (T.jobTail) T.jobTail->next = j;
    else T.jobHead = j;
    T.jobTail = j;
    T.jobs++;
    SDL_SignalCondition(T.cv);
    SDL_UnlockMutex(T.mu);
    return 1;
}

static GLenum glFormat(uint32_t f)
{
    switch (f) {
    case P4TX_BC1: return TP_GL_RGBA_S3TC_DXT1;
    case P4TX_BC2: return TP_GL_RGBA_S3TC_DXT3;
    case P4TX_BC3: return TP_GL_RGBA_S3TC_DXT5;
    case P4TX_BC7: return TP_GL_RGBA_BPTC_UNORM;
    case P4TX_ASTC4: return TP_GL_RGBA_ASTC_4x4;
    default: return 0;
    }
}

int p4gl_texpack_upload(const P4TexPackFp *fp, GLuint *texture)
{
    CacheEnt *e = cacheFind(fp);
    GLuint tex = *texture;

    if (e == NULL || e->state != P4TEXPACK_READY || e->img.levels == 0) return 0;
    e->lastUse = ++sClock;
    if (tex == 0) p4gl_glGenTextures(1, &tex);
    p4gl_glBindTexture(GL_TEXTURE_2D, tex);
    p4gl_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (uint32_t i = 0; i < e->img.levels; i++) {
        const P4TxLevel *l = &e->img.lv[i];
        if (e->img.format == P4TX_RGBA8) {
            p4gl_glTexImage2D(GL_TEXTURE_2D, (GLint)i, GL_RGBA8, (GLsizei)l->w, (GLsizei)l->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, l->data);
        } else {
            p4gl_glCompressedTexImage2D(GL_TEXTURE_2D, (GLint)i, glFormat(e->img.format), (GLsizei)l->w, (GLsizei)l->h, 0, (GLsizei)l->size, l->data);
        }
        cUploadBytes += l->size;
    }
    p4gl_glTexParameteri(GL_TEXTURE_2D, TP_GL_TEXTURE_MAX_LEVEL, (GLint)(e->img.levels - 1u));
    p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, TP_GL_LINEAR_MIPMAP_LINEAR);
    p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    *texture = tex;
    cHits++;
    return 1;
}

static void logResult(const Result *r)
{
    static const char *const how[] = {"miss", "native", "pcsx2", "converted"};
    if (T.log == NULL) return;
    fprintf(T.log, "%u,%s,%u,%u,%s,%s,%s,%.2f,%.2f,%u,%s,%llu\n", (unsigned)p4pc_flip_count(), r->state == P4TEXPACK_READY ? "hit" : "miss",
            (unsigned)r->w, (unsigned)r->h, r->name, r->key, how[r->how & 3u], r->waitMs, r->workMs, (unsigned)r->img.levels,
            p4tx_format_name(r->img.format), (unsigned long long)p4tx_blob_size(&r->img));
    fflush(T.log);
}

void p4gl_texpack_poll(void (*resolved)(const P4TexPackFp *fp, int state, void *user), void *user)
{
    static uint64_t lastReport;
    Result *list, *r;
    size_t budget = 48u << 20, spent = 0;

    if (!p4gl_texpack_on) return;
    SDL_LockMutex(T.mu);
    list = T.resHead;
    T.resHead = T.resTail = NULL;
    SDL_UnlockMutex(T.mu);
    while ((r = list) != NULL) {
        if (spent >= budget) break; /* the rest next frame */
        list = r->next;
        logResult(r);
        CacheEnt *e = cacheFind(&r->fp);
        if (e == NULL) e = cacheAdd(&r->fp);
        if (e != NULL) {
            p4tx_image_free(&e->img);
            sCacheBytes -= e->bytes;
            e->bytes = 0;
            e->state = r->state;
            if (r->state == P4TEXPACK_READY) {
                const size_t bytes = p4tx_blob_size(&r->img);
                while (sCacheBytes + bytes > sCacheLimit) {
                    CacheEnt *v = cacheVictim(1);
                    if (v == NULL || v == e) break;
                    cacheDrop(v);
                }
                e->img = r->img;
                memset(&r->img, 0, sizeof r->img);
                e->bytes = bytes;
                sCacheBytes += bytes;
                spent += bytes;
                cReady++;
            } else {
                cMisses++;
            }
            resolved(&r->fp, r->state, user);
        }
        p4tx_image_free(&r->img);
        free(r);
    }
    if (list != NULL) { /* put the rest back in front */
        SDL_LockMutex(T.mu);
        Result *tail = list;
        while (tail->next) tail = tail->next;
        tail->next = T.resHead;
        T.resHead = list;
        if (T.resTail == NULL) T.resTail = tail;
        SDL_UnlockMutex(T.mu);
    }
    if (nowNs() - lastReport > 30000000000ull && (cReady || cMisses)) {
        lastReport = nowNs();
        fprintf(stderr, "p4texpack: %llu lookups, %llu found, %llu not in the pack, %llu replacement uploads (%.1f MB), cache %.1f MB\n",
                (unsigned long long)cSubmits, (unsigned long long)cReady, (unsigned long long)cMisses, (unsigned long long)cHits,
                (double)cUploadBytes / 1048576.0, (double)sCacheBytes / 1048576.0);
    }
}

/* ---------------------------------------------------------------- the command line converter */

int p4gl_texpack_cli(int argc, char **argv)
{
    const char *pack = NULL, *cache = NULL;
    int target = P4TX_TARGET_BC, threads = 0;

    if (argc < 2 || strcmp(argv[1], "--convert-textures") != 0) return -1;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--astc") == 0) target = P4TX_TARGET_ASTC;
        else if (strcmp(argv[i], "--bc") == 0) target = P4TX_TARGET_BC;
        else if (strcmp(argv[i], "--cache") == 0 && i + 1 < argc) cache = argv[++i];
        else if (strcmp(argv[i], "--threads") == 0 && i + 1 < argc) threads = atoi(argv[++i]);
        else if (pack == NULL) pack = argv[i];
        else {
            fprintf(stderr, "usage: p3pc --convert-textures PACK_FOLDER [--bc|--astc] [--cache DATA_FOLDER] [--threads N]\n");
            return 2;
        }
    }
    if (pack == NULL) {
        fprintf(stderr, "usage: p3pc --convert-textures PACK_FOLDER [--bc|--astc] [--cache DATA_FOLDER] [--threads N]\n");
        return 2;
    }
    if (threads <= 0) threads = SDL_GetNumLogicalCPUCores() > 2 ? SDL_GetNumLogicalCPUCores() - 1 : 1;
    T.inited = 1;
    T.cli = 1;
    T.gpuFormats = ~0u;
    const uint64_t t0 = nowNs();
    if (start(pack, target, cache, threads, 1) != 0) return 1;
    SDL_LockMutex(T.mu);
    while (!T.setupDone || (!T.setupFailed && (T.bulk || T.bulkDone < T.bulkTodo))) SDL_WaitConditionTimeout(T.cv, T.mu, 500);
    const int failed = T.setupFailed;
    if (!failed && T.dirty) saveIndex();
    T.quit = 1;
    SDL_BroadcastCondition(T.cv);
    SDL_UnlockMutex(T.mu);
    if (failed) return 1;
    fprintf(stderr, "p4texpack: %s ready in %s: %.1f s, %u textures converted now (%.1f MB)\n", pack, T.cacheDir, (double)(nowNs() - t0) / 1e9,
            T.bulkConverted, (double)T.bulkBytes / 1048576.0);
    return T.stats.failed ? 3 : 0;
}
