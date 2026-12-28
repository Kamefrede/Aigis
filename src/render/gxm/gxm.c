/* The GXM back half: reads one flip's packet stream (format 4), uploads its rasters, builds its draws
 * (meshes skinned and placed per draw in the vertex program, every frame), and replays it at 960x544 with GPU timing. The replay app
 * (tools/p3vita/replay/main.c) only reads the files. */
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/shacccg.h>
#include <shacccg_ext.h>

#include <arm_neon.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../p4gl_envcolor.h"
#include "../p4gl_envuv.h"
#include "../p4gl_fogdepth.h"
#include "../p4gl_rigidlight.h"
#include "../packet/p4pkt.h"
#include "alphatest.h"
#include "camera.h"
#include "cover.h"
#include "fog.h"
#include "gouraud.h"
#include "gpuslow.h"
#include "gxm.h"
#include "hazedepth.h"
#include "hazejoin.h"
#include "hazemesh.h"
#include "im2d.h"
#include "indices.h"
#include "join.h"
#include "mapbox.h"
#include "maps.h"

#include "png.h"
#include "pace.h"
#include "quadcut.h"
#include "raycut.h"
#include "sprites.h"
#include "lastframe.h"
#include "ring.h"
#include "shadercache.h"
#include "state.h"
#include "support.h"
#include "testpair.h"
#define WIDTH 960
#define HEIGHT 544
#define DATA_DIR "ux0:data/p3replay"

/* One sceIoWrite per line, unbuffered. Through stdio, newlib wrote 512-byte chunks: the harness only sees a chunk's first line (it greps
 * "*** TTY: "), and the chunks after the first never reached the Vita3K log, though the app ran to its end. */
static int sLive; /* the game drives the back half (p3gxm_live_*); lines go to its log */
static SceUID sLogFile = -1; /* p3gxm_log_to: every line also goes here, for a hardware run that collects a log file */

void p3gxm_log_to(const char *path)
{
    sLogFile = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (sLogFile < 0) p3gxm_say("p3replay: no log at %s (0x%08x)\n", path, (unsigned)sLogFile);
}

void p3gxm_say(const char *format, ...)
{
    char line[512];
    va_list args;
    va_start(args, format);
    const int n = vsnprintf(line, sizeof line, format, args);
    va_end(args);
    if (n <= 0) return;
    if (sLive) {
        fputs(line, stderr);
        return;
    }
    const SceSize bytes = n < (int)sizeof line ? (SceSize)n : sizeof line - 1;
    sceIoWrite(sceKernelGetStdout(), line, bytes);
    if (sLogFile >= 0) sceIoWrite(sLogFile, line, bytes);
}

#define say p3gxm_say

void (*p3gxm_failed)(const char *what, int code);

static void fail(const char *what, int code)
{
    say("p3replay: %s failed: 0x%08x\n", what, (unsigned)code);
    if (p3gxm_failed != NULL) p3gxm_failed(what, code);
    sceKernelExitProcess(1);
}

static P3GxmMemory sMemory;

/* P3VITA_DIAG=waits: the render thread's first-use work in the live frame being built, in microseconds and counts, for the slow-frame line
 * (live_first_use). The raster and geometry times include the memory blocks they take. */
enum { FIRST_MEMBLOCK, FIRST_RASTER, FIRST_GEOMETRY, FIRST_MESH_INDEX, FIRST_FRAGMENT_PROGRAM, FIRST_KINDS };
static struct {
    SceUInt64 us[FIRST_KINDS];
    unsigned count[FIRST_KINDS];
    size_t rasterBytes, geometryBytes;
} sFirst;

static void first_use(unsigned kind, SceUInt64 since)
{
    sFirst.us[kind] += sceKernelGetProcessTimeWide() - since;
    sFirst.count[kind]++;
}

static void memory_add(size_t *now, size_t *peak, size_t bytes)
{
    *now += bytes;
    if (*now > *peak) *peak = *now;
}

/* GPU-visible memory: one block per use, mapped for the GPU (or the USSE, for shader code); NULL when the kernel has no block to give
 * (its error in *err). */
static void *gpu_try_alloc(SceKernelMemBlockType type, SceSize size, SceGxmMemoryAttribFlags attribs, int *err)
{
    const SceSize align = type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW ? 256 * 1024 : 4 * 1024;
    const SceUInt64 start = sceKernelGetProcessTimeWide();
    const SceUID uid = sceKernelAllocMemBlock("p3replay", type, (size + align - 1) & ~(align - 1), NULL);
    void *base = NULL;

    if (uid < 0) {
        *err = uid;
        return NULL;
    }
    sceKernelGetMemBlockBase(uid, &base);
    memory_add(&sMemory.gpuBlocks, &sMemory.gpuBlocksPeak, (size + align - 1) & ~(align - 1));
    if (attribs != 0) {
        const int mapErr = sceGxmMapMemory(base, (size + align - 1) & ~(align - 1), attribs);
        if (mapErr < 0) fail("sceGxmMapMemory", mapErr);
    }
    first_use(FIRST_MEMBLOCK, start);
    return base;
}

static void *gpu_alloc(SceKernelMemBlockType type, SceSize size, SceGxmMemoryAttribFlags attribs)
{
    int err = 0;
    void *base = gpu_try_alloc(type, size, attribs, &err);
    if (base == NULL) fail("sceKernelAllocMemBlock", err);
    return base;
}

static void gpu_free(void *base)
{
    const SceUInt64 start = sceKernelGetProcessTimeWide();
    SceKernelMemBlockInfo info = {.size = sizeof info};
    if (sceKernelGetMemBlockInfoByAddr(base, &info) >= 0) sMemory.gpuBlocks -= info.mappedSize;
    sceGxmUnmapMemory(base);
    sceKernelFreeMemBlock(sceKernelFindMemBlockByAddr(base, 0));
    first_use(FIRST_MEMBLOCK, start);
}

/* A pool: first fit over mapped blocks, so many small copies stay out of newlib's heap (os_vita.c) and cost no memblock each. A span's
 * first 16 bytes hold its size; free spans are kept in address order per block and merge with their free neighbours. What a span holds
 * starts at a multiple of 64 bytes, as GXM wants a palette. */
#define POOL_BLOCKS 32
#define SPAN_HEADER 16
#define SPAN_ALIGN 64

typedef struct Span { size_t size; struct Span *next; } Span;
typedef struct {
    SceKernelMemBlockType type;
    size_t blockSize, bytes;
    struct { uint8_t *base; size_t size; Span *free; } block[POOL_BLOCKS];
    int count;
} Pool;

/* Geometry copies: cached, as the CPU reads them. */
static Pool sGeomPool = {.type = SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, .blockSize = 4 * 1024 * 1024};
/* Mesh index blocks (mesh_indices): uncached, as only the GPU reads them once they are written. */
static Pool sIndexPool = {.type = SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, .blockSize = 1024 * 1024};
/* Mesh vertices (mesh_vertices), uncached for the same reason. Vertex-animating effects send their geometry again every flip: a memblock
 * each cost an allocation, a map, an unmap and a free per send (scratch-resend: about 10 sends per flip in Tartarus). */
static Pool sVertexPool = {.type = SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, .blockSize = 1024 * 1024};
/* Textures and their palettes (raster_alloc). The kernel took about 0.44 ms for each block and 17 ms for each MiB it cleared, so a scene's
 * 48 new textures held the render thread 22 ms (Kyoto, 24 December): the first block is taken as the renderer opens. */
#define TEXEL_RESERVE (8 * 1024 * 1024)
static Pool sTexelPool = {.type = SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, .blockSize = 1024 * 1024};

/* The triangles of quads of four vertices each, corners 0 to 3 around a quad: two a quad, in order, for as many as 16-bit indices reach. */
#define QUAD_CORNERS 65536u
static const uint16_t *sQuadIndices;
/* 0, 1, 2 and on: a strip of as many vertices (haze_cells). */
static const uint16_t *sStripIndices;

static int pool_grow(Pool *p, size_t need)
{
    if (p->count == POOL_BLOCKS) return 0;
    const size_t lead = SPAN_ALIGN - SPAN_HEADER;
    const size_t size = need + lead > p->blockSize ? (need + lead + 4095) & ~(size_t)4095 : p->blockSize;
    int err = 0;
    uint8_t *base = gpu_try_alloc(p->type, size, SCE_GXM_MEMORY_ATTRIB_READ, &err);
    if (base == NULL) return 0;
    Span *all = (Span *)(base + lead);
    all->size = (size - lead) & ~(size_t)(SPAN_ALIGN - 1);
    all->next = NULL;
    p->block[p->count].base = base;
    p->block[p->count].size = size;
    p->block[p->count].free = all;
    p->count++;
    p->bytes += size;
    return 1;
}

/* NULL when the pool is out of blocks or the kernel out of memory. */
static void *pool_alloc(Pool *p, size_t bytes)
{
    const size_t need = (bytes + SPAN_HEADER + SPAN_ALIGN - 1) & ~(size_t)(SPAN_ALIGN - 1);
    for (int b = 0;; b++) {
        if (b == p->count && !pool_grow(p, need)) return NULL;
        for (Span **link = &p->block[b].free; *link != NULL; link = &(*link)->next) {
            Span *span = *link;
            if (span->size < need) continue;
            if (span->size == need) {
                *link = span->next;
            } else {
                Span *rest = (Span *)((uint8_t *)span + need);
                rest->size = span->size - need;
                rest->next = span->next;
                *link = rest;
            }
            span->size = need;
            return (uint8_t *)span + SPAN_HEADER;
        }
    }
}

static void pool_free(Pool *p, void *payload)
{
    if (payload == NULL) return;
    Span *span = (Span *)((uint8_t *)payload - SPAN_HEADER);
    int b = 0;
    while ((uint8_t *)span < p->block[b].base || (uint8_t *)span >= p->block[b].base + p->block[b].size) b++;
    Span *before = NULL, *after = p->block[b].free;
    while (after != NULL && after < span) {
        before = after;
        after = after->next;
    }
    span->next = after;
    if (after != NULL && (uint8_t *)span + span->size == (uint8_t *)after) {
        span->size += after->size;
        span->next = after->next;
    }
    if (before != NULL && (uint8_t *)before + before->size == (uint8_t *)span) {
        before->size += span->size;
        before->next = span->next;
    } else if (before != NULL) {
        before->next = span;
    } else {
        p->block[b].free = span;
    }
}

/* The frame's own memory: what reading a frame builds for its Im draws and clears (vertices, indices, cells, support polygons) and its
 * scratch, all dead at frame_reset. Each allocation is a bump in one block; a frame that outgrows the block spills into blocks of their own,
 * and the next frame gets one block twice what the last one needed. newlib's malloc and free cost the render thread 0.76 M instructions a
 * flip on date94's Entrance menu (3,600 allocations and 6,700 frees a flip, Vita3K block counts, date94-1050). */
typedef union Spill { union Spill *next; max_align_t align; } Spill;
static struct { uint8_t *base; size_t size, used, spilled; Spill *spills; } sFrameMemory;

static void *frame_alloc(size_t bytes)
{
    const size_t need = (bytes + _Alignof(max_align_t) - 1) & ~(_Alignof(max_align_t) - 1);
    if (sFrameMemory.size - sFrameMemory.used >= need) {
        void *at = sFrameMemory.base + sFrameMemory.used;
        sFrameMemory.used += need;
        return at;
    }
    Spill *spill = malloc(sizeof *spill + need);
    if (spill == NULL) return NULL;
    spill->next = sFrameMemory.spills;
    sFrameMemory.spills = spill;
    sFrameMemory.spilled += need;
    return spill + 1;
}

static void *frame_calloc(size_t count, size_t size)
{
    void *at = frame_alloc(count * size);
    if (at != NULL) memset(at, 0, count * size);
    return at;
}

static void frame_memory_reset(void)
{
    const size_t needed = sFrameMemory.used + sFrameMemory.spilled;
    while (sFrameMemory.spills != NULL) {
        Spill *next = sFrameMemory.spills->next;
        free(sFrameMemory.spills);
        sFrameMemory.spills = next;
    }
    sFrameMemory.spilled = 0;
    sFrameMemory.used = 0;
    if (needed <= sFrameMemory.size) return;
    free(sFrameMemory.base);
    sFrameMemory.base = malloc(2 * needed);
    sFrameMemory.size = sFrameMemory.base != NULL ? 2 * needed : 0;
}

static int pool_holds(const Pool *p, const uint8_t *at, size_t bytes)
{
    for (int b = 0; b < p->count; b++)
        if (at >= p->block[b].base && at + bytes <= p->block[b].base + p->block[b].size) return 1;
    return 0;
}

P3GxmMemory p3gxm_memory(void)
{
    sMemory.geometryBlocks = sGeomPool.bytes;
    sMemory.texelBlocks = sTexelPool.bytes;
    return sMemory;
}

static void *geom_alloc(size_t bytes)
{
    void *copy = pool_alloc(&sGeomPool, bytes);
    if (copy == NULL) fail("geometry block", sGeomPool.count);
    return copy;
}

static void *usse_alloc(SceSize size, int fragment, unsigned int *offset)
{
    void *base = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, size, 0);
    const int err = fragment ? sceGxmMapFragmentUsseMemory(base, size, offset) : sceGxmMapVertexUsseMemory(base, size, offset);
    if (err < 0) fail("sceGxmMapUsseMemory", err);
    return base;
}

#define PATCHER_BUFFER (64 * 1024)
#define PATCHER_USSE (64 * 1024) /* each of vertex and fragment */

static void *patcher_host_alloc(void *user, SceSize size) { (void)user; return malloc(size); }
static void patcher_host_free(void *user, void *mem) { (void)user; free(mem); }

/* A bump allocator over one mapped block for start-up data that lives for the whole run (the white texture). */
static uint8_t *sArena;
static SceSize sArenaUsed;
#define ARENA_SIZE (4 * 1024)

static void *arena(SceSize size)
{
    void *p = sArena + sArenaUsed;
    sArenaUsed += (size + 63) & ~63u; /* 64: GXM palettes */
    if (sArenaUsed > ARENA_SIZE) fail("arena", (int)sArenaUsed);
    return p;
}

/* ---- Shaders: Cg compiled on the device by SceShaccCg, binaries kept in p3gxm_shader_dir. ---- */

static const char *sSource;
static SceShaccCgSourceFile sSourceFile;

static SceShaccCgSourceFile *open_source(const char *name, const SceShaccCgSourceLocation *from, const SceShaccCgCompileOptions *options, const char **error)
{
    (void)from; (void)options; (void)error;
    sSourceFile.fileName = name;
    sSourceFile.text = sSource;
    sSourceFile.size = strlen(sSource);
    return &sSourceFile;
}

static int sCompilerLoaded;
void (*p3gxm_no_compiler)(void);
void (*p3gxm_compiling)(void);
const char *p3gxm_shader_dir = DATA_DIR "/gxp";
/* The programs a package carries (tools/p3vita/pack-shaders.sh): with all of them there, the game never asks for the compiler. */
#define PACKED_SHADER_DIR "app0:shaders"

static void load_compiler(void)
{
    static const char *paths[] = {"ur0:data/libshacccg.suprx", "ur0:data/external/libshacccg.suprx", "ux0:data/libshacccg.suprx"};
    for (unsigned i = 0; i < sizeof paths / sizeof *paths; i++) {
        const SceUID id = sceKernelLoadStartModule(paths[i], 0, NULL, 0, NULL, NULL);
        if (id >= 0) {
            /* The retail module has the Vita's Cg extensions (__regformat, __nativecolor) switched off. SceShaccCgExt patches the switch back
             * on through taiHEN, as vitaShaRK's shark_init does (vitaShaRK source/vitashark.c:72). */
            const int ext = sceShaccCgExtEnableExtensions();
            sceShaccCgSetDefaultAllocator(malloc, free);
            say("p3replay: shader compiler %s from %s, extensions %s\n", sceShaccCgGetVersionString(), paths[i], ext == 0 ? "on" : "failed");
            sCompilerLoaded = 1;
            return;
        }
        say("p3replay: no shader compiler at %s (0x%08x)\n", paths[i], (unsigned)id);
    }
    if (p3gxm_no_compiler != NULL) p3gxm_no_compiler();
}

static char sDiagnostics[1024]; /* the last compile's diagnostics, joined by "; " */

static void cache_path(char *path, size_t size, const char *dir, const char *name, const char *source)
{
    snprintf(path, size, "%s/%s-%08x.gxp", dir, name, (unsigned)gxm_cache_hash(source, strlen(source)));
}

/* Returns the program, from the cache (unless fresh) or compiled now; NULL when the compiler rejects it (its diagnostics printed and kept in
 * sDiagnostics). After a "fatal internal error" SceShaccCg fails every later compile in the process, also of sources it compiled before, and
 * neither sceShaccCgReleaseCompiler (it calls sceClibAbort) nor unloading and reloading the module clears it in Vita3K: only the
 * first failure in a process is real, so the bisect compiles one variant per process. */
static SceGxmProgram *compile(const char *name, const char *source, int fragment, int fresh)
{
    char path[128];
    size_t kept;
    cache_path(path, sizeof path, PACKED_SHADER_DIR, name, source);
    SceGxmProgram *hit = fresh ? NULL : gxm_cache_read(path, &kept);
    cache_path(path, sizeof path, p3gxm_shader_dir, name, source);
    if (hit == NULL && !fresh) hit = gxm_cache_read(path, &kept);
    if (hit != NULL) {
        say("p3replay: shader %s from the cache (%u bytes)\n", name, (unsigned)sceGxmProgramGetSize(hit));
        return hit;
    }
    if (!sCompilerLoaded) {
        load_compiler();
        if (!sCompilerLoaded) return NULL;
        sceIoMkdir(p3gxm_shader_dir, 0777);
        if (p3gxm_compiling != NULL) p3gxm_compiling();
    }

    SceShaccCgCompileOptions options;
    SceShaccCgCallbackList callbacks;
    sceShaccCgInitializeCompileOptions(&options);
    options.mainSourceFile = name;
    options.targetProfile = fragment ? SCE_SHACCCG_PROFILE_FP : SCE_SHACCCG_PROFILE_VP;
    options.entryFunctionName = "main";
    options.optimizationLevel = 3;
    options.useFx = 1;
    sceShaccCgInitializeCallbackList(&callbacks, SCE_SHACCCG_TRIVIAL);
    callbacks.openFile = open_source;
    sSource = source;

    const SceUInt64 start = sceKernelGetProcessTimeWide();
    const SceShaccCgCompileOutput *out = sceShaccCgCompileProgram(&options, &callbacks, 0);
    const SceUInt64 took = sceKernelGetProcessTimeWide() - start;
    if (out == NULL) {
        say("p3replay: shader %s: the compiler returned nothing\n", name);
        snprintf(sDiagnostics, sizeof sDiagnostics, "the compiler returned nothing");
        return NULL;
    }
    sDiagnostics[0] = 0;
    for (int i = 0; i < out->diagnosticCount; i++) {
        const SceShaccCgDiagnosticMessage *d = &out->diagnostics[i];
        const size_t used = strlen(sDiagnostics);
        snprintf(sDiagnostics + used, sizeof sDiagnostics - used, "%sline %u: %s", used ? "; " : "",
                 d->location ? (unsigned)d->location->lineNumber : 0u, d->message);
        say("p3replay: shader %s line %u: %s\n", name, d->location ? (unsigned)d->location->lineNumber : 0u, d->message);
    }
    if (out->programData == NULL) {
        sceShaccCgDestroyCompileOutput(out);
        return NULL;
    }
    SceGxmProgram *program = malloc(out->programSize);
    memcpy(program, out->programData, out->programSize);
    say("p3replay: shader %s compiled in %.1f ms (%u bytes)\n", name, (double)took / 1000.0, (unsigned)out->programSize);
    if (!gxm_cache_write(path, program, out->programSize)) say("p3replay: shader %s not kept: %s cannot be written, so the next start compiles it again\n", name, path);
    sceShaccCgDestroyCompileOutput(out);
    return program;
}

static SceGxmProgram *shader(const char *name, const char *source, int fragment)
{
    return compile(name, source, fragment, 0);
}

/* Every mesh and Im draw, and every colour clear, runs one of these fragment programs, holding only what the draw uses: the texture times
 * the vertex colour (the colour alone for a draw with no texture, whose white texel is 1), the GS alpha test as a discard, then fog, then the
 * colour times `fix` (GS ALPHA C = FIX, see new_draw). A draw with fog off has a fog factor of 1 at every vertex and fog colour 0, and FIX 1
 * multiplies by 1: the variant without them gives the same colour. The one uber program ran all of it for every fragment: on the menu,
 * its texture-only stand-in took 34.6 ms of the uber's 82.8 on a Vita, and a discard costs the GPU its early depth work.
 * Alpha everywhere is the GS alpha doubled (0x80 is 1.0), as the GL back half keeps it: the blend factor is then the source alpha, and DATE's
 * "bit 7 set" is a stored 255. The test keeps alpha >= the draw's threshold, or, for the failing half of a two-pass test, alpha below it
 * (fragment_uniforms). It is one compare, a CMP and a KILL: two discards joined by && compiled to a CMPMSK/SHL/AND predicate chain that
 * Vita3K ran as "always discard". Every variant is built at start (build_programs), so no draw waits for a compile.
 * FP_SUBTRACT is an Im3D draw's blended Cd - Cs * As: the alpha the blend takes for the GS's whole one (alphatest.h GXM_GS_SUBTRACT_ALPHA), as
 * p4gl_im3d.c floors every Im3D alpha. It never comes with FP_FIX, whose draws blend by FIX.
 * FP_FOG_ADDED is the fog as the vertex program left it (MV_FOG_ADDED): the texel times one colour plus another. Only textured rigid meshes
 * whose colour it keeps within a level draw with it (Draw.fogAdded), and it comes with the test alone.
 * The colours are half floats where SceShaccCg makes fewer instructions of them: the plain texture times colour is 1 for 3, the fog added 2
 * for 5. A half moves the stored byte by one level at most (gxm_halves_test.c). An alpha test compares in floats, as a half's rounding is as
 * large as the margin of its threshold (alphatest.h) and moved town-1300 by 11 levels. Reading the colour as float4 and again as half4 from
 * the one TEXCOORD2 is an instruction fewer there, but Vita3K drew it wrong, by up to 194 levels. The fog factor is a half too, which makes
 * the fog 4 for 6: it is within 0..1, so 11 bits move the colour by an eighth of a level at most. With a test it stays a float, and so does
 * FP_SUBTRACT's whole alpha, but for FP_SUBTRACT_SCALED: its vertex program (kImSubtractSource) hands it the alpha times 128, which makes it 4
 * instructions for 6. The other variants shaded_in_halves leaves out take as many instructions in halves as in floats, or more; only an
 * untextured FP_SUBTRACT with fog would take one fewer.
 * FP_PROJECTED takes its colour times w, and w, from kProjectedSource (gouraud.h). It comes with a texture and the test alone. Texture
 * coordinates over w for tex2Dproj to divide cost a Vita 2.7 ns a pixel more than the plain program's 2.1 (two draws
 * of the same mesh, one by each). */
enum { FP_TEXTURE = 1, FP_FOG = 2, FP_FIX = 4, FP_SUBTRACT = 8, FP_FOG_ADDED = 16, FP_PROJECTED = 32, FP_TEST_SHIFT = 6 };
#define FP_SUBTRACT_SCALED (FP_TEXTURE | FP_SUBTRACT)
static int fragment_variant_built(unsigned v)
{
    const unsigned features = v & ((1u << FP_TEST_SHIFT) - 1u);
    if (v & FP_FOG_ADDED) return features == (FP_TEXTURE | FP_FOG_ADDED);
    if (v & FP_PROJECTED) return features == (FP_TEXTURE | FP_PROJECTED);
    return !((v & FP_SUBTRACT) && (v & FP_FIX));
}
enum { TEST_NONE, TEST_KEEP_PASSING, TEST_KEEP_FAILING };
#define FRAGMENT_VARIANTS (3 << FP_TEST_SHIFT)

static char sFragmentText[FRAGMENT_VARIANTS][640];

static int shaded_in_halves(unsigned v)
{
    if (v >> FP_TEST_SHIFT != TEST_NONE) return (v & FP_FOG_ADDED) || (v & (FP_TEXTURE | FP_FIX)) == FP_FIX;
    return !(v & FP_SUBTRACT) || v == FP_SUBTRACT_SCALED;
}

/* The type of the fog factor and the fog colour of a variant whose colours are half floats or not. */
static const char *fog_type(unsigned v, int halves) { return halves && v >> FP_TEST_SHIFT == TEST_NONE ? "half" : "float"; }

static const char *shade_source(unsigned v, int halves)
{
    if (v & FP_FOG_ADDED) return "    c.rgb = c.rgb + fogAdded;\n";
    if (!halves)
        return (v & FP_FOG) && (v & FP_FIX) ? "    c.rgb = lerp(fogColour.rgb, c.rgb, fog) * fix;\n"
               : (v & FP_FOG)               ? "    c.rgb = lerp(fogColour.rgb, c.rgb, fog);\n"
               : (v & FP_FIX)               ? "    c.rgb = c.rgb * fix;\n"
                                            : "";
    if ((v & FP_FOG) && v >> FP_TEST_SHIFT != TEST_NONE) /* with FP_FIX: shaded_in_halves */
        return "    c.rgb = half3(lerp(fogColour.rgb, float3(c.rgb), fog));\n    c.rgb = c.rgb * fix;\n";
    return (v & FP_FOG) && (v & FP_FIX) ? "    c.rgb = lerp(fogColour.rgb, c.rgb, fog);\n    c.rgb = c.rgb * fix;\n"
           : (v & FP_FOG)               ? "    c.rgb = lerp(fogColour.rgb, c.rgb, fog);\n"
           : (v & FP_FIX)               ? "    c.rgb = c.rgb * fix;\n"
                                        : "";
}

static const char *fragment_source(unsigned v)
{
    const unsigned test = v >> FP_TEST_SHIFT;
    const int textured = v & FP_TEXTURE, halves = shaded_in_halves(v), floatAlpha = halves && test != TEST_NONE;
    const char *type = halves ? "half" : "float", *shade = shade_source(v, halves);
    const char *texel = "tex2D(tex, uv)";
    char lookup[40], product[40];
    snprintf(lookup, sizeof lookup, "    half4 t = %s;\n", texel);
    snprintf(product, sizeof product, "%s * %s", texel, v & FP_PROJECTED ? "(col / w)" : "col");
    const char *discard = test == TEST_KEEP_PASSING ? "    if (%s < test) discard;\n" : test == TEST_KEEP_FAILING ? "    if (%s > test) discard;\n" : "";
    char fix[24], fog[32], fogColour[32], tested[40], body[320];
    snprintf(fix, sizeof fix, ", uniform %s fix", type);
    snprintf(fog, sizeof fog, ", %s fog : TEXCOORD1", fog_type(v, halves));
    snprintf(fogColour, sizeof fogColour, ", uniform %s4 fogColour", fog_type(v, halves));
    snprintf(tested, sizeof tested, discard, floatAlpha ? "alpha" : "c.a");
    if (floatAlpha)
        snprintf(body, sizeof body, "%s%s    float alpha = %scol.a;\n%s    half4 c;\n    c.rgb = %shalf3(col.rgb);\n%s    c.a = half(alpha);\n",
                 v & FP_PROJECTED ? "    col = col / w;\n" : "", textured ? lookup : "", textured ? "float(t.a) * " : "", tested, textured ? "t.rgb * " : "", shade);
    else
        snprintf(body, sizeof body, "    %s4 c = %s;\n%s%s%s", type, textured ? product : "col", tested, shade,
                 v == FP_SUBTRACT_SCALED ? "    c.a = " GXM_GS_SUBTRACT_ALPHA_SCALED ";\n"
                 : v & FP_SUBTRACT       ? "    c.a = " GXM_TEXT(GXM_GS_SUBTRACT_ALPHA(c.a)) ";\n" : "");
    snprintf(sFragmentText[v], sizeof sFragmentText[v], "%s4 main(%s4 col : TEXCOORD2%s%s%s%s%s%s) : COLOR\n{\n%s    return c;\n}\n", type, floatAlpha ? "float" : type,
             !textured ? "" : ", float2 uv : TEXCOORD0", v & FP_PROJECTED ? floatAlpha ? ", float w : TEXCOORD1" : ", half w : TEXCOORD1" : v & FP_FOG_ADDED ? ", half3 fogAdded : TEXCOORD1" : v & FP_FOG ? fog : "",
             textured ? ", uniform sampler2D tex" : "", v & FP_FOG ? fogColour : "", test != TEST_NONE ? ", uniform float test" : "",
             v & FP_FIX ? fix : "", body);
    return sFragmentText[v];
}

/* Stamp and layer fusion (fuse_pairs): a stamp writes Ad = As alone and its layer blends by that Ad, so where the layer's own alpha write
 * is dead the pair can be one draw: the layer's program also samples the stamp's texture with the stamp's coordinates and colour, and puts
 * the stamp's alpha in its own, and the blend takes it as the source alpha (SRC_ALPHA where the layer had DST_ALPHA). Unfused, that alpha
 * reaches the blend as the byte the stamp's colour output stored; whether a fused draw's source alpha reaches the blend as the byte its
 * output conversion makes, or as the float before it, is the hardware's (Vita3K blends on the host GPU, in floats). P3GXM_FUSE picks:
 *   0 FUSE_OFF    each pair drawn as two draws, as before;
 *   1 FUSE_RAW    the stamp's float alpha: exact when the blend reads the converted byte, which the stamp's output conversion also made;
 *   2 FUSE_ROUND  floor(a * 255 + 0.5) / 255: exact when the blend reads the float and the stamp's conversion rounds to nearest;
 *   3 FUSE_FLOOR  floor(a * 255) / 255: exact when the blend reads the float and the stamp's conversion truncates.
 * The replay app's fusion.txt tells which holds on a Vita: p3gxm_fusion_probe draws captures each way and compares the surfaces.
 * FUSE_RAW is the default: it is exact under the first rule, and under the others it differs from two draws only by the stamp's alpha
 * rounding to a byte, at most one level of alpha. That keeps date94's Morning Star frame (flip 1370) within 33.3 ms on the GPU. */
#ifndef P3GXM_FUSE
#define P3GXM_FUSE 1
#endif
enum { FUSE_OFF, FUSE_RAW, FUSE_ROUND, FUSE_FLOOR, FUSE_MODES };
static int sFuse = P3GXM_FUSE;
#define FUSED_VARIANTS ((FP_TEXTURE | FP_FOG | FP_FIX) + 1)

/* A haze drawn at reduced resolution (P3GXM_HAZE_LOWRES=1, the default; 0 draws it at full size). The Thebel guardian's fight draws 62 PTank smoke
 * sprites of a 32 x 32 texture, each larger than the screen, one after another (Cs - Cd) * As + Cd: about ten screens of fragments for a
 * haze with nothing finer than a texel 30 pixels wide. Over-blending N layers onto Cd gives P + Cd * T, where T is the product of every
 * (1 - As) and P the layers blended the same way onto black, so the group (find_haze) is drawn on a smaller target cleared to black with
 * alpha 1: colour blended as the draws blend it, alpha multiplied by (1 - As) (P in RGB, T in A). A full-size draw then blends that
 * target, filtered, onto the frame as Cs + Cd * As. An additive layer, Cs * As + Cd, adds to P and leaves T. That target is drawn untested, in its own scene before the main scene, so the
 * composite stands only for the pixels behind every layer of the group, where each of them passes its depth test: it is drawn at the
 * farthest layer's depth (haze_depth), depth-tested, and marks the pixels it reaches in the stencil (HAZE_BEHIND). The group's draws then
 * follow at full size, as draw_pass draws them, outside that mark: there a layer may fail its test, and each pixel gets every layer's own.
 * No pixel takes a quarter-size pixel's depth test, so the boss's spikes in front of the haze keep their edge.
 * The first full-moon boss's spell smoke is cut by hard-edged ribbon and ray meshes, so a frame may take several groups (HazeSegment), each
 * composited where it stood in the order, with the meshes between them crisp at full size. They share one target, a slot each, and its one
 * scene; a composite covers only the rows its smoke reaches.
 * A Vita team would draw a haze this soft at a fraction of the screen's size: at a quarter it differs from full size by at most 11 levels
 * and by no more than 16 anywhere, and keeps the fight within 33.3 ms on the GPU. */
#ifndef P3GXM_HAZE_LOWRES
#define P3GXM_HAZE_LOWRES 1
#endif
static const int sHazeLowres = P3GXM_HAZE_LOWRES;
/* P3GXM_HAZE_MESHES (1 on, 0 off): under a flash, meshes that only add or only subtract are layers too (hazemesh.h). */
#ifndef P3GXM_HAZE_MESHES
#define P3GXM_HAZE_MESHES 1
#endif
/* The target's width and height are a 1/P3GXM_HAZE_SCALE of the frame's: 2 or 4. */
#ifndef P3GXM_HAZE_SCALE
#define P3GXM_HAZE_SCALE 4
#endif
#define HAZE_W (WIDTH / P3GXM_HAZE_SCALE)
#define HAZE_H (HEIGHT / P3GXM_HAZE_SCALE)
/* What drawing at a quarter saves and costs, as gpu-model.py prices the 88 captures with such smoke, all of it drawn at full size and then all
 * of it at a quarter, by the programs in halves. A segment saves HAZE_PIXEL_NS per on-screen pixel its draws cover, a cut one inside its
 * cells: what the full-size layers shade, less the quarter-size layers and the full-size redraw outside HAZE_BEHIND (the median, 1.00; half of
 * them 0.74 to 1.26). Its composite costs HAZE_COMPOSITE_NS per pixel, the two stencil resets with it (the median, 1.82). The target's scene
 * costs HAZE_SCENE_NS whatever is on it: its vertex phase (0.62 ms), clear, tile setup and store, 0.70 with one segment and 0.78 with two. */
#define HAZE_PIXEL_NS 1.0f
/* The same for layers blended Cd - Cs * As, and what their redraw costs against GXM_HAZE_REDRAW_NS: their program takes 3.5 ns a pixel at full
 * size where the added one takes 1.8. */
#define HAZE_SUBTRACT_WEIGHT 1.9f
#define HAZE_COMPOSITE_NS 1.8f
#define HAZE_SCENE_NS 0.8e6f
/* The most segments of a frame. The full-moon boss's frames have three. */
#define HAZE_SEGMENTS 4u
/* A segment's slot of the haze target: whole tiles, for the region clip that keeps its layers out of the next one. */
#define HAZE_SLOT_H ((HAZE_H + SCE_GXM_TILE_SIZEY - 1) / SCE_GXM_TILE_SIZEY * SCE_GXM_TILE_SIZEY)
/* A composite is a rectangle a row of HAZE_ROW pixels, each as wide as the segment's cells there. */
#define HAZE_ROW 32
#define HAZE_ROWS ((HEIGHT + HAZE_ROW - 1) / HAZE_ROW)
/* Where a texel spans fewer than P3GXM_HAZE_SCALE pixels along some direction, the target samples the texture more coarsely than its
 * texels and loses their detail, so find_haze takes a group only when that is at most this share of its triangles' area (haze_area). The
 * guardian's haze, bossfine-2813 to -2829, keeps it at 0.5% or less at a quarter (its texels span 3.6 to 158 pixels). boss-2921 at 0.75%
 * and bossfine-2831 and -2834 at 0.55 and 0.62% change no pixel by more than 6 levels; boss-2926 (1.7%) and -2931 (3.6%) stay at full size. */
#define HAZE_FINE_SHARE (1.0f / 64.0f)
/* A layer that only adds is judged by itself, and finer where a texel spans fewer than HAZE_ADD_FINE_SCALE pixels. */
#define HAZE_ADD_FINE_SCALE 3
#define HAZE_ADD_FINE_SHARE (1.0f / 8.0f)
/* The same in a frame that needs the time (gxm_haze_finer): a blast's sparks and flames, whose texels span two pixels or more. */
#define HAZE_ADD_FINER_SCALE 2
#define HAZE_ADD_FINER_SHARE (1.0f / 3.0f)
/* The same for layers blended Cd - Cs * As. june-28884 to -28908's smoke has 0.4 to 4.6 % of its area finer, and its sum at a quarter is
 * within 12 levels of full size, 0.5 on average. Jin's fight, jin-4643, has a layer with 7 % finer under the summon's flash: at a quarter 428 pixels of
 * the frame move by more than 10 levels, at figures' outlines, and none of june-28864's by more than 6. */
#define HAZE_SUBTRACT_FINE_SHARE (1.0f / 8.0f)
/* The stencil bit the composite sets where it is drawn. A segment's cells take the values below it, over and over (draw_haze). */
#define HAZE_BEHIND 0x80u
/* P3GXM_HAZE_FUSED (1 on, 0 off): a run of fused stamp and layer pairs (fuse_pairs) blending (Cs - Cd) * As + Cd, date94's Morning Star
 * fire, drawn as a haze group at half size: its two streams through fused_source's program with the haze target's blend, the composite and
 * the stencil clears over the run's bounding box. 2 leaves out the full-size redraw outside HAZE_BEHIND, to count its pixels by difference.
 * Its own gates: what half size saves against what it costs (FUSED_HAZE_LAYER_NS), and the share of the layers' area finer than
 * FUSED_HAZE_SCALE (FUSED_HAZE_FINE_SHARE). */
#ifndef P3GXM_HAZE_FUSED
#define P3GXM_HAZE_FUSED 1
#endif
/* P3GXM_SWIZZLE (1 on, 0 off): the replay draws the frame's heavily sampled palettised textures (texel_layout) from swizzled copies of their
 * texels instead of the linear ones upload_raster makes. The same texels either way, so the frame is the same; only the texture cache's
 * reads change. The bench times both layouts in one run whatever this says. */
#ifndef P3GXM_SWIZZLE
#define P3GXM_SWIZZLE 0
#endif
#define FUSED_HAZE_SCALE 2
#define FUSED_HAZE_W (WIDTH / FUSED_HAZE_SCALE)
#define FUSED_HAZE_H (HEIGHT / FUSED_HAZE_SCALE)
/* What drawing a run at half size saves and costs, as gpu-model.py prices the fire at date94-1366 to -1381 and boss-2229's pairs, each at its
 * least favourable: it saves FUSED_HAZE_LAYER_NS per pixel of its layers (haze_area; 0.79 to 1.01: what the full-size pairs shade, less the
 * half-size pairs, untested, and the full-size redraw where the depth test fails), and costs FUSED_HAZE_BOX_NS per pixel of its box (1.78
 * to 2.17: the composite and the two stencil resets) and FUSED_HAZE_SCENE_NS for the half-size scene (its vertex phase, 0.62 ms, and its
 * tile setup and store, 0.32). The fire at date94-1366 and -1370 saves 1.0 and 1.1 ms of the frame by the model; at -1381 it would cost 0.1
 * more and boss-2229 0.6, so those two stay at full size. */
#define FUSED_HAZE_LAYER_NS 0.8f
#define FUSED_HAZE_BOX_NS 2.2f
#define FUSED_HAZE_SCENE_NS 0.94e6f
/* Nearly every pixel half size changes by more than 2 levels lies on a layer triangle whose texels span fewer than FUSED_HAZE_SCALE pixels
 * (93 to 99%, date94-1351 to -1381). Where those are a small share of the layers, the coarse layers drawn over them hide what they lose.
 * What reads as blur is how many pixels move by more than 2 levels. Over date94-1355 to -1380 that count follows the share: at most 2,633
 * from 3.1 to 7.2% (-1363 to -1379; up to 8 pixels over 16, in one spot), 3,454 at -1362 (8.41%) and 5,956 at -1361 (8.43%), each at most
 * 2 pixels over 16 and a softening the eye barely finds side by side; 8,601 at -1360 (8.97%), whose fine red stripes visibly soften, and
 * 11,335 at -1351 (12.3%), whose moire blurs. The bound sits between -1361 and -1360. */
#define FUSED_HAZE_FINE_SHARE (1.0f / 11.5f)

static char sFusedText[FUSE_MODES][FUSED_VARIANTS][768];

/* A fused pair's program: fragment_source's variant v of the layer (no test: a layer has none), then the alpha of the stamp's texel times its
 * colour, as fragment_source computes it, in the place of the layer's. In halves with FUSE_RAW (the textured one 3 instructions for 5); the
 * other modes round that alpha on purpose, in floats. */
static const char *fused_source(unsigned mode, unsigned v)
{
    const int halves = mode == FUSE_RAW;
    const char *type = halves ? "half" : "float";
    const char *alpha = mode == FUSE_ROUND ? "    float4 s = tex2D(stampTex, stampUv) * stampCol;\n    c.a = floor(s.a * 255.0f + 0.5f) / 255.0f;\n"
                        : mode == FUSE_FLOOR ? "    float4 s = tex2D(stampTex, stampUv) * stampCol;\n    c.a = floor(s.a * 255.0f) / 255.0f;\n"
                                             : "    c.a = half(tex2D(stampTex, stampUv).a) * stampCol.a;\n";
    char fix[24], fog[32], fogColour[32];
    snprintf(fix, sizeof fix, ", uniform %s fix", type);
    snprintf(fog, sizeof fog, ", %s fog : TEXCOORD1", fog_type(v, halves));
    snprintf(fogColour, sizeof fogColour, ", uniform %s4 fogColour", fog_type(v, halves));
    snprintf(sFusedText[mode][v], sizeof sFusedText[mode][v],
             "%s4 main(%s4 col : TEXCOORD2, %s4 stampCol : TEXCOORD4, float2 stampUv : TEXCOORD3%s%s%s, uniform sampler2D stampTex%s%s) : COLOR\n"
             "{\n"
             "    %s4 c = %s;\n"
             "%s%s"
             "    return c;\n"
             "}\n",
             type, type, type, v & FP_TEXTURE ? ", float2 uv : TEXCOORD0" : "", v & FP_FOG ? fog : "",
             v & FP_TEXTURE ? ", uniform sampler2D tex" : "", v & FP_FOG ? fogColour : "", v & FP_FIX ? fix : "", type,
             v & FP_TEXTURE ? "tex2D(tex, uv) * col" : "col", shade_source(v, halves), alpha);
    return sFusedText[mode][v];
}

/* A mesh with an RpMatFX dual texture blended over its own (add_mesh, Draw.dual) as one draw. As two, the base leaves Cb = Tb * V, and the
 * dual pass, over the same triangles and vertex colour V, leaves (Cs - Cb) * As + Cb with Cs = Td * V and As = Td.a * V.a, and As in the
 * alpha: lerp(Tb, Td, As) * V. Fog moves both colours toward one fog colour by one factor, so it can follow. The one draw rounds to a byte
 * once where the two do twice: a pixel may differ by one level. A dual pass that adds leaves lerp(F, Tb * V, f) + lerp(F, Td * V, f) * As,
 * for fog colour F and factor f, which is lerp(F + F * As, (Tb + Td * As) * V, f). Each has a program with fog and one without. They run in halves, the
 * fog factor too: 4 instructions for 6 blended over and 3 for 5 added, with fog 7 for 9 and 6 for 7. */
enum { DUAL_NONE, DUAL_OVER, DUAL_ADD, DUAL_KINDS };
#define DUAL_SOURCE(fogInput, fogUniform, colour)                                                                                          \
    "half4 main(half4 col : TEXCOORD2, float2 uv : TEXCOORD0, float2 dualUv : TEXCOORD3" fogInput ", uniform sampler2D tex,\n"             \
    "            uniform sampler2D dualTex" fogUniform ") : COLOR\n"                                                                       \
    "{\n"                                                                                                                                  \
    "    half4 d = tex2D(dualTex, dualUv);\n"                                                                                              \
    "    half4 c;\n"                                                                                                                       \
    "    c.a = d.a * col.a;\n"                                                                                                             \
    "    half3 b = tex2D(tex, uv).rgb;\n"                                                                                                  \
    "    c.rgb = " colour ";\n"                                                                                                            \
    "    return c;\n"                                                                                                                      \
    "}\n"
#define DUAL_FOG_SOURCE(colour) DUAL_SOURCE(", half fog : TEXCOORD1", ", uniform half4 fogColour", colour)
static const char *const kDualSource[DUAL_KINDS][2] = { /* without fog, with it */
    [DUAL_OVER] = {DUAL_SOURCE("", "", "lerp(b, d.rgb, c.a) * col.rgb"), DUAL_FOG_SOURCE("lerp(fogColour.rgb, lerp(b, d.rgb, c.a) * col.rgb, fog)")},
    [DUAL_ADD] = {DUAL_SOURCE("", "", "(b + d.rgb * c.a) * col.rgb"),
                  DUAL_FOG_SOURCE("lerp(fogColour.rgb + fogColour.rgb * c.a, (b + d.rgb * c.a) * col.rgb, fog)")},
};

/* Meshes: geometry-space vertices, skinned (or placed, as bone 0 with weight 1) per draw on the GPU from the draw's bone palette, then
 * RenderWare lighting as p4gl_atomic.c does it. The in-game driver skins here every frame, so the replay times it. bones: three rows per
 * bone (skinToBone times the node matrix, composed at load); a bone index past the draw's bones has a zero matrix, as RW drops it.
 * u[0..3] clip rows, u[4] ambient (w: lit), u[5] at0, u[6] colour0, u[7] at1, u[8] colour1, u[9] material colour, u[10] fog start, end, on and the share of clip z (p4gl_fogdepth.h),
 * u[11] and u[12] the rows the environment pass looks the world normal up along (envRows), u[13] the UV transform's first two columns, u[14] its third column,
 * the UV set (z: 1 the second) and the environment-map pass (w: 0 off). The RpMatFX passes (p4gl_atomic.c draw_dual_pass and draw_env_pass)
 * are draws of their own on the same vertices: the dual pass reads the second UV set, the environment pass looks its texture up by the
 * world normal and draws it in the first pass's vertex colour times u[9], the material's times the coefficient (p4gl_envcolor.h). */
/* The palette lives in vertex uniform buffer 0 (BUFFER[0]), copied per draw into the frame ring, sized for the largest index a vertex can
 * carry (U8): every RenderWare skin fits, where the default uniform block held 94 bones and dropped town's characters (99 to 142). */
#define MAX_BONES 256

/* The mesh program is "mesh". SceShaccCg (SDK 3.0.0, shacc r13225) dies with "fatal internal error" on a float2 built from two dot()s of
 * uniform swizzles with a float2 ("xform"; one such dot compiles), and the same transform as multiply-adds compiles ("xform-mul"): write 2x2
 * transforms and lookups as multiply-adds. The two bisect variants (bisect.sh, compiled one per process: see compile()) keep the proof. */
enum { V_UV2 = 1, V_ENV = 2 };
typedef struct {
    const char *name;
    unsigned flags;
    const char *uv;
} MeshVariant;
static const MeshVariant kMeshVariants[] = {
    {"mesh", V_UV2 | V_ENV, "u[13].xy * t.x + u[13].zw * t.y + u[14].xy"},
    {"xform", 0, "float2(dot(u[13].xz, t), dot(u[13].yw, t)) + u[14].xy"},
    {"xform-mul", 0, "u[13].xy * t.x + u[13].zw * t.y + u[14].xy"},
};
#define MESH_VARIANTS (sizeof kMeshVariants / sizeof *kMeshVariants)

static char sMeshText[MESH_VARIANTS][4096];

static const char *mesh_source(unsigned v)
{
    const MeshVariant *mv = &kMeshVariants[v];
    const unsigned flags = mv->flags;
    const char *env = flags & V_ENV ? "    if (u[14].w > 0.0f) {\n"
                                      "        float2 e = float2(u[11].x, u[12].x) * sn.x + float2(u[11].y, u[12].y) * sn.y + float2(u[11].z, u[12].z) * sn.z;\n"
                                      "        oUv = float2(" P4GL_ENV_UV_TEXT(P4GL_ENV_UV(e.x, e.y)) ");\n"
                                      "        oCol = float4(c.rgb * u[9].rgb, u[9].a);\n"
                                      "    }\n"
                                    : "";
    snprintf(sMeshText[v], sizeof sMeshText[v],
             "uniform Bones { float4 m[%u]; } palette : BUFFER[0];\n"
             "void main(float3 position, float3 normal, float2 uv, float4 prelit, float4 boneIndex, float4 boneWeight%s, uniform float4 u[15],\n"
             "          float4 out oPos : POSITION, float4 out oCol : TEXCOORD2, float2 out oUv : TEXCOORD0, float out oFog : TEXCOORD1)\n"
             "{\n"
             "    float4 g = float4(position, 1.0f);\n"
             "    float3 sp = float3(0.0f, 0.0f, 0.0f), sn = float3(0.0f, 0.0f, 0.0f);\n"
             "    for (int k = 0; k < 4; k++) {\n"
             "        int b = (int)boneIndex[k] * 3;\n"
             "        float w = boneWeight[k];\n"
             "        sp += w * float3(dot(palette.m[b], g), dot(palette.m[b + 1], g), dot(palette.m[b + 2], g));\n"
             "        sn += w * float3(dot(palette.m[b].xyz, normal), dot(palette.m[b + 1].xyz, normal), dot(palette.m[b + 2].xyz, normal));\n"
             "    }\n"
             "    float4 p = float4(sp, 1.0f);\n"
             "    oPos = float4(dot(u[0], p), dot(u[1], p), dot(u[2], p), dot(u[3], p));\n"
             "    float3 n = sn * rsqrt(max(dot(sn, sn), 1e-12f));\n"
             "    float3 l = u[4].rgb + u[6].rgb * max(-dot(n, u[5].xyz), 0.0f) + u[8].rgb * max(-dot(n, u[7].xyz), 0.0f);\n"
             "    float4 c = prelit;\n"
             "    if (u[4].w > 0.5f) c.rgb = min(prelit.rgb + l, float3(1.0f, 1.0f, 1.0f));\n"
             "    oCol = c * u[9];\n"
             "    float2 t = %s;\n"
             "    oUv = %s;\n"
             "%s"
             "    oFog = u[10].z > 0.5f ? saturate((u[10].y - (oPos.w + oPos.z * u[10].w)) / max(u[10].y - u[10].x, 1e-3f)) : 1.0f;\n"
             "}\n",
             3 * MAX_BONES, flags & V_UV2 ? ", float2 uv2" : "", flags & V_UV2 ? "u[14].z > 0.5f ? uv2 : uv" : "uv", mv->uv, env);
    return sMeshText[v];
}

/* Each mesh draw runs the mesh program with its uniform switches decided at compile time, as each draw's fragment program holds only what
 * it uses (fragment_source): the generic program ran its every feature for every vertex, 111 instructions where a rigid unlit draw needs
 * 11. Each program is the generic program's arithmetic in its order for the switches' values, so its outputs are the generic program's
 * for the draws it serves, but for a lit rigid one: it takes the normal as it is, for lights that p4gl_rigid_lights made for that (no draw
 * runs the generic program). A rigid geometry's vertices are bone 0 with weight 1 (mesh_vertices): the generic sum adds 1 * the row and three
 * 0 * (finite) terms, and the rigid program takes the row alone, from the three palette rows the shader loads once per draw rather than
 * through each vertex's index. A skinned program sums only the weight slots its bucket's vertices use (GxmBucketBones.weights): every
 * slot past them holds weight 0 in every vertex, where the generic sum adds 0 * (finite). A program with MV_ENV is the environment pass's (u[14].w): the normal, its texture coordinates, the lit colour
 * and the fog. Another order of the compiler's own moved one date94-1583 pixel by 1. Every program writes the generic program's outputs, so the fragment programs, patched against the
 * generic program, serve them all. A rigid program with MV_DUAL also writes the second UV set, moved by the dual texture's transform
 * (u[11] and u[12].xy, which only the environment pass reads otherwise), for kDualSource. A rigid program with MV_FOG_ADDED writes its colour
 * times the fog factor, and in the factor's place the fog colour (u[5].w, u[6].w and u[7].w) times what the factor leaves of 1. Its outputs
 * are not the generic program's, so its fragment programs are patched against it (added_fog_program). */
enum { MV_SKINNED = 1, MV_LIT = 2, MV_FOG = 4, MV_UV2 = 8, MV_WEIGHTS_SHIFT = 4, MV_DUAL = 64, MV_FOG_ADDED = 128, MV_ENV = 256, MESH_PROGRAMS = 512 };
/* A skinned program's weight slots, 1 to 4, held as the slots - 1 in the two bits from MV_WEIGHTS_SHIFT. */
static unsigned mesh_weights(unsigned s)
{
    return (s >> MV_WEIGHTS_SHIFT & 3u) + 1u;
}

static char sMeshProgramText[4096];

/* The vertex colour and texture coordinates of an environment pass, and of any other draw. */
static const char kEnvironmentOutputs[] =
    "    float2 e = float2(u[11].x, u[12].x) * sn.x + float2(u[11].y, u[12].y) * sn.y + float2(u[11].z, u[12].z) * sn.z;\n"
    "    oUv = float2(" P4GL_ENV_UV_TEXT(P4GL_ENV_UV(e.x, e.y)) ");\n"
    "    oCol = float4(c.rgb * u[9].rgb, u[9].a);\n";

#define MESH_LIGHT "    float3 l = u[4].rgb + u[6].rgb * max(-dot(n, u[5].xyz), 0.0f) + u[8].rgb * max(-dot(n, u[7].xyz), 0.0f);\n"

static const char *mesh_program_source(unsigned s)
{
    const int normals = (s & (MV_LIT | MV_ENV)) != 0;
    const char *normal = normals ? ", float3 normal" : "";
    char skin[768];
    if (s & MV_SKINNED)
        snprintf(skin, sizeof skin,
                 "    float3 sp = float3(0.0f, 0.0f, 0.0f), sn = float3(0.0f, 0.0f, 0.0f);\n"
                 "    for (int k = 0; k < %u; k++) {\n"
                 "        int b = (int)boneIndex[k] * 3;\n"
                 "        float w = boneWeight[k];\n"
                 "        sp += w * float3(dot(palette.m[b], g), dot(palette.m[b + 1], g), dot(palette.m[b + 2], g));\n"
                 "%s"
                 "    }\n",
                 mesh_weights(s), normals ? "        sn += w * float3(dot(palette.m[b].xyz, normal), dot(palette.m[b + 1].xyz, normal), dot(palette.m[b + 2].xyz, normal));\n" : "");
    else
        snprintf(skin, sizeof skin,
                 "    float3 sp = float3(dot(palette.m[0], g), dot(palette.m[1], g), dot(palette.m[2], g));\n"
                 "%s",
                 normals ? "    float3 sn = float3(dot(palette.m[0].xyz, normal), dot(palette.m[1].xyz, normal), dot(palette.m[2].xyz, normal));\n" : "");
    char outputs[512];
    snprintf(outputs, sizeof outputs,
             "    oCol = c * u[9];\n"
             "    float2 t = %s;\n"
             "    oUv = u[13].xy * t.x + u[13].zw * t.y + u[14].xy;\n",
             s & MV_UV2 ? "uv2" : "uv");
    snprintf(sMeshProgramText, sizeof sMeshProgramText,
             "uniform Bones { float4 m[%u]; } palette : BUFFER[0];\n"
             "void main(float3 position%s, float2 %s, float4 prelit%s%s, uniform float4 u[15],\n"
             "          float4 out oPos : POSITION, float4 out oCol : TEXCOORD2, float2 out oUv : TEXCOORD0, float%s out oFog : TEXCOORD1%s)\n"
             "{\n"
             "    float4 g = float4(position, 1.0f);\n"
             "%s"
             "    float4 p = float4(sp, 1.0f);\n"
             "    oPos = float4(dot(u[0], p), dot(u[1], p), dot(u[2], p), dot(u[3], p));\n"
             "%s"
             "    float4 c = prelit;\n"
             "%s"
             "%s"
             "    float fog = %s;\n"
             "%s"
             "%s"
             "}\n",
             s & MV_SKINNED ? 3 * MAX_BONES : 3, normal, s & MV_UV2 ? "uv2" : "uv", s & MV_SKINNED ? ", float4 boneIndex, float4 boneWeight" : "",
             s & MV_DUAL ? ", float2 uv2" : "", s & MV_FOG_ADDED ? "3" : "", s & MV_DUAL ? ", float2 out oDualUv : TEXCOORD3" : "", skin,
             !(s & MV_LIT) ? "" : s & MV_SKINNED ? "    float3 n = sn * rsqrt(max(dot(sn, sn), 1e-12f));\n" MESH_LIGHT : "    float3 n = sn;\n" MESH_LIGHT,
             s & MV_LIT ? "    c.rgb = min(prelit.rgb + l, float3(1.0f, 1.0f, 1.0f));\n" : "",
             s & MV_ENV ? kEnvironmentOutputs : outputs,
             s & MV_FOG ? "saturate((u[10].y - (oPos.w + oPos.z * u[10].w)) / max(u[10].y - u[10].x, 1e-3f))" : "1.0f",
             s & MV_FOG_ADDED ? "    oCol.rgb = oCol.rgb * fog;\n"
                                "    oFog = float3(u[5].w, u[6].w, u[7].w) * (1.0f - fog);\n"
                              : "    oFog = fog;\n",
             s & MV_DUAL ? "    oDualUv = u[11].xy * uv2.x + u[11].zw * uv2.y + u[12].xy;\n" : "");
    return sMeshProgramText;
}

/* Im2D (converted to clip space on the CPU) and Im3D (clip space as recorded), streamed through the per-frame ring, with each vertex's fog
 * factor (1: none), computed on the CPU (add_im). */
static const char kImSource[] =
    "void main(float4 position, float4 colour, float2 uv, float fog,\n"
    "          float4 out oPos : POSITION, float4 out oCol : TEXCOORD2, float2 out oUv : TEXCOORD0, float out oFog : TEXCOORD1)\n"
    "{\n"
    "    oPos = position;\n"
    "    oCol = colour;\n"
    "    oUv = uv;\n"
    "    oFog = fog;\n"
    "}\n";

/* kImSource for FP_SUBTRACT_SCALED's fragments. */
static const char kImSubtractSource[] =
    "void main(float4 position, float4 colour, float2 uv, float fog,\n"
    "          float4 out oPos : POSITION, float4 out oCol : TEXCOORD2, float2 out oUv : TEXCOORD0, float out oFog : TEXCOORD1)\n"
    "{\n"
    "    oPos = position;\n"
    "    oCol = float4(colour.rgb, colour.a * " GXM_SUBTRACT_SCALED_ALPHA ");\n"
    "    oUv = uv;\n"
    "    oFog = fog;\n"
    "}\n";

/* kImSource for FP_FOG_ADDED's fragments: what an Im draw adds to its colour is its vertices' fog (gxm_last_frame_offset). */
static const char kImAddedSource[] =
    "void main(float4 position, float4 colour, float2 uv, float fog,\n"
    "          float4 out oPos : POSITION, float4 out oCol : TEXCOORD2, float2 out oUv : TEXCOORD0, float3 out oAdded : TEXCOORD1)\n"
    "{\n"
    "    oPos = position;\n"
    "    oCol = colour;\n"
    "    oUv = uv;\n"
    "    oAdded = float3(fog, fog, fog);\n"
    "}\n";

/* A textured mesh whose colour goes straight across the screen (gouraud.h): the texture coordinates in the SGX's own perspective, and the colour
 * times w beside w, which the fragment divides it by. w is a share of the mesh's largest (gxm_gouraud_share_w), for halves to hold it. */
static const char kProjectedSource[] =
    "void main(float4 position, float4 colour, float2 uv, float fog,\n"
    "          float4 out oPos : POSITION, float4 out oCol : TEXCOORD2, float2 out oUv : TEXCOORD0, float out oW : TEXCOORD1)\n"
    "{\n"
    "    oPos = position;\n"
    "    oCol = colour * position.w;\n"
    "    oUv = uv;\n"
    "    oW = position.w * fog;\n"
    "}\n";

/* A fused pair: kImSource's outputs from the layer's vertices (stream 0), and the stamp's colour and texture coordinates from the stamp's
 * vertices (stream 1), which the same indices select (fuse_pairs). */
static const char kFusedVertexSource[] =
    "void main(float4 position, float4 colour, float2 uv, float fog, float4 stampColour, float2 stampUv,\n"
    "          float4 out oPos : POSITION, float4 out oCol : TEXCOORD2, float2 out oUv : TEXCOORD0, float out oFog : TEXCOORD1,\n"
    "          float4 out oStampCol : TEXCOORD4, float2 out oStampUv : TEXCOORD3)\n"
    "{\n"
    "    oPos = position;\n"
    "    oCol = colour;\n"
    "    oUv = uv;\n"
    "    oFog = fog;\n"
    "    oStampCol = stampColour;\n"
    "    oStampUv = stampUv;\n"
    "}\n";

/* The stencil seed: passes (writes the stencil reference) only where the live pixel's alpha has GS bit 7 (stored 255). */
static const char kSeedSource[] =
    "varying in __regformat unsigned char4 dst : FRAGCOLOR;\n"
    "varying out __regformat unsigned char4 col : COLOR;\n"
    "void __nativecolor main()\n"
    "{\n"
    "    if (dst.a < 255) discard;\n"
    "    col = dst;\n"
    "}\n";

/* DATE by the native colour read (the switch): the GS test, then ALPHA 0x44's (Cs - Cd) * As + Cd, and the source alpha written. It has no alpha
 * test (TEST_1 ATE), which the stencil route has: a fragment that fails one is drawn and closes its pixel to the shadows after it. */
static const char kDateSource[] =
    "varying in __regformat unsigned char4 dst : FRAGCOLOR;\n"
    "varying out __regformat unsigned char4 col : COLOR;\n"
    "void __nativecolor main(float4 vcol : TEXCOORD2)\n"
    "{\n"
    "    if (dst.a < 255) discard;\n"
    "    float f = saturate(vcol.a);\n"
    "    float3 rgb = saturate(vcol.rgb) * (255.0f * f) + float3(dst.rgb) * (1.0f - f);\n"
    "    col = (unsigned char4)float4(rgb + 0.5f, f * 255.0f + 0.5f);\n"
    "}\n";

/* A fused pair adding Cs * Ad with the one-colour flash that adds over the whole screen after it (fold_flashes), as one draw, inside the
 * stamp's support when the pair is cut: Cs * Ad + flash, blended ONE, ONE (Draw.blend 3), and the flash's alpha, which it wrote last. flash holds the flash's
 * colour times its alpha, and its alpha. The sum rounds to a byte once instead of twice: a pixel may differ by one level. */
static const char kFlashSource[] =
    "half4 main(half4 col : TEXCOORD2, half4 stampCol : TEXCOORD4, float2 stampUv : TEXCOORD3, float2 uv : TEXCOORD0,\n"
    "            uniform sampler2D tex, uniform sampler2D stampTex, uniform half4 flash) : COLOR\n"
    "{\n"
    "    half4 layer = tex2D(tex, uv) * col;\n"
    "    half alpha = tex2D(stampTex, stampUv).a * stampCol.a;\n"
    "    half4 c;\n"
    "    c.rgb = layer.rgb * alpha + flash.rgb;\n"
    "    c.a = flash.a;\n"
    "    return c;\n"
    "}\n";

/* A textured layer blended (Cs - Cd) * As + Cd and then added again, Cs * As + Cd (fold_again), as one draw: 2 * Cs * As, blended ONE,
 * 1 - As. The sum rounds to a byte once instead of twice: a pixel may differ by one level (date94-1370's finished frame in Vita3K: two at
 * most). Clamping 2 * Cs * As changes nothing, as the target clamps the sum too. Cs is clamped first, as the two draws' output was. */
static const char kTwiceSource[] =
    "half4 main(half4 col : TEXCOORD2, float2 uv : TEXCOORD0, uniform sampler2D tex) : COLOR\n"
    "{\n"
    "    half4 c = saturate(tex2D(tex, uv) * col);\n"
    "    c.rgb = c.rgb * (2.0h * c.a);\n"
    "    return c;\n"
    "}\n";

/* RW matrices are row-vector (right, up, at, pos rows of four words; the fourth word is not a float). The bone is a then b (v * a * b),
 * written as the three rows of a column-vector matrix, as the mesh program reads them. */
static void bone_rows(const float *a, const float *b, float rows[12])
{
    /* Each of a's rows over b's, a column of the result, then turned: the scalar loop's operations in its order. */
    const float32x4_t b0 = vld1q_f32(b), b1 = vld1q_f32(b + 4), b2 = vld1q_f32(b + 8), zero = vdupq_n_f32(0.0f);
    float32x4_t column[4];
#pragma GCC unroll 4
    for (int i = 0; i < 4; i++) {
        const float32x2_t xy = vld1_f32(a + i * 4), z = vld1_dup_f32(a + i * 4 + 2);
        column[i] = vmlaq_lane_f32(vmlaq_lane_f32(vmlaq_lane_f32(i == 3 ? vld1q_f32(b + 12) : zero, b0, xy, 0), b1, xy, 1), b2, z, 0);
    }
    const float32x4x2_t even = vzipq_f32(column[0], column[2]), odd = vzipq_f32(column[1], column[3]);
    const float32x4x2_t top = vzipq_f32(even.val[0], odd.val[0]);
    vst1q_f32(rows, top.val[0]);
    vst1q_f32(rows + 4, top.val[1]);
    vst1q_f32(rows + 8, vzipq_f32(even.val[1], odd.val[1]).val[0]);
}

/* ---- The capture ---- */

typedef struct {
    const P4PktGeometry *head;
    const float *positions, *normals, *uv, *uv2;
    const uint8_t *prelit, *triangles, *skinToBone, *boneIndices;
    const float *boneWeights;
} Geometry;

/* Assets are numbered in stream order; the packet build numbers them across streams for the whole run and releases each when no key
 * holds it. An asset keeps its slot from its send to its release, however many assets come between: a calendar raster sent at boot is
 * still drawn thousands of assets later, and a slot of index % MAX_ASSETS drew it white, a box. Only with
 * every slot held is one taken from an asset never released, which is then lost. */
#define MAX_ASSETS 4096
#define MAX_DRAWS 4096

static Geometry sGeometry[MAX_ASSETS];
static SceGxmTexture sTexture[MAX_ASSETS];
static int sHasTexture[MAX_ASSETS];
static uint8_t sTextureSampler[MAX_ASSETS]; /* the filter and address modes sTexture has now (sampler_key); 0: none set since its upload */
static SceGxmTexture sWhite;
static uint32_t sAssetKey[MAX_ASSETS];  /* index + 1; 0: empty */
static void *sAssetBody[MAX_ASSETS];    /* a geometry's packet, copied into a geometry block (the stream buffer is reused) */
static void *sAssetGpu[MAX_ASSETS];     /* a raster's palette and texels */
static size_t sAssetBodyBytes[MAX_ASSETS];
static uint32_t sNextAsset;
static uint32_t sAssetGuest[MAX_ASSETS]; /* a raster's guest address: the movie picture names its raster by it */
/* A raster's smallest texel alpha as the sampler reads it (doubled, 0..255), from every texel of its one level, for the alpha test (alphatest.h);
 * -1 unknown: a target the GPU renders into, a raster not scanned. */
static int16_t sAlphaMin[MAX_ASSETS];
/* A raster's alpha support (support.h): its outline, the outline's vertex count (0: none to clip to, unknown or not worth a stencil draw),
 * and the hull's share of the unit square. */
static GxmSupportVertex *sSupport[MAX_ASSETS];
static uint8_t sSupportCount[MAX_ASSETS];
static float sSupportArea[MAX_ASSETS];
/* The same support as rectangles of UV (support.h gxm_alpha_bands), concave edges kept out; their count (0: none) and their share of the
 * unit square. */
static GxmBandCuts sBands[MAX_ASSETS];
static uint16_t sBandCount[MAX_ASSETS];
static float sBandArea[MAX_ASSETS];
/* The bands of the texels with alpha above each level (gxm_dead_alpha) an Im3D draw of the raster asked for (NULL: not asked yet), their
 * cuts and share; and the raster's texel alphas (doubled, a byte a texel, rows of its width), from a cached copy of its GPU memory
 * (raster_copy) when a draw first asks for a level. The boss's haze asks for a new level at nearly every draw, and a frame asks for dozens: keeping only the
 * last level rebuilt the bands at 53 of its 65 draws (Vita3K block counts, bossfine-2819: 0.46 M instructions a flip). */
typedef struct {
    GxmBandCuts *cuts[256]; /* their bands behind them; cuts 0: no texel is above the level */
    float area[256];
} DeadBands;
static DeadBands *sDeadBands[MAX_ASSETS];
static uint8_t *sAlphaPlane[MAX_ASSETS];
/* The shapes of the raster's light rays (raycut.h), one per rectangle of UV and fade that drew; a mesh asking for one more stays whole. */
#define RAY_SHAPES 4
typedef struct {
    GxmRayShape shape[RAY_SHAPES];
    int count;
} RayShapes;
static RayShapes *sRayShapes[MAX_ASSETS];
/* The same for its single quads (quadcut.h), one per rectangle of UV. */
#define QUAD_SHAPES 4
typedef struct {
    GxmQuadShape shape[QUAD_SHAPES];
    int count;
} QuadShapes;
static QuadShapes *sQuadShapes[MAX_ASSETS];
/* Whether a raster's support and bands are built (alpha_facts): NONE for a raster that has none to build (not P8 or P4, or a width the
 * scan cannot read). */
enum { ALPHA_FACTS_NONE, ALPHA_FACTS_UNBUILT, ALPHA_FACTS_BUILT };
static uint8_t sAlphaFacts[MAX_ASSETS];

/* Frames in flight: live frame F, numbered from 1 as frames are submitted, is built in context F % 2, which owns
 * the frees asset_free queues while building it. sBuildSerial: the frame being built (0 outside the live path). */
#define CONTEXTS 2
static unsigned sBuildSerial, sFrameContext;
static unsigned sLiveSerial; /* the live frames submitted */

/* P3GXM_AUDIT builds check the fence: each asset remembers the last frame that drew it. */
#ifndef P3GXM_AUDIT
#define P3GXM_AUDIT 0
#endif
#if P3GXM_AUDIT
static unsigned sAssetUse[MAX_ASSETS];
static void asset_used(int slot) { sAssetUse[slot] = sBuildSerial; }
#else
static void asset_used(int slot) { (void)slot; }
#endif

/* Index to slot: open addressing with linear probing, twice MAX_ASSETS entries so it stays at most half full; a removal shifts the
 * entries after it back, so a probe ends at the first empty entry. */
#define INDEX_SLOTS (2 * MAX_ASSETS)
static uint32_t sIndexKey[INDEX_SLOTS]; /* index + 1; 0: empty */
static uint16_t sIndexSlot[INDEX_SLOTS];
static uint16_t sFreeSlot[MAX_ASSETS];
static unsigned sFreeSlots;
static int sSlotsReady;

static uint32_t index_home(uint32_t index) { return (index * 2654435761u) % INDEX_SLOTS; }

static int asset_slot(uint32_t index)
{
    for (uint32_t at = index_home(index); sIndexKey[at] != 0; at = (at + 1u) % INDEX_SLOTS)
        if (sIndexKey[at] == index + 1u) return sIndexSlot[at];
    return -1;
}

static void index_put(uint32_t index, int slot)
{
    uint32_t at = index_home(index);
    while (sIndexKey[at] != 0) at = (at + 1u) % INDEX_SLOTS;
    sIndexKey[at] = index + 1u;
    sIndexSlot[at] = (uint16_t)slot;
}

static void index_remove(uint32_t index)
{
    uint32_t hole = index_home(index);
    while (sIndexKey[hole] != index + 1u) {
        if (sIndexKey[hole] == 0) return;
        hole = (hole + 1u) % INDEX_SLOTS;
    }
    for (uint32_t at = (hole + 1u) % INDEX_SLOTS; sIndexKey[at] != 0; at = (at + 1u) % INDEX_SLOTS) {
        const uint32_t home = index_home(sIndexKey[at] - 1u);
        /* The entry at `at` may move into the hole when its home is not cyclically inside (hole, at]. */
        const int stays = hole <= at ? home > hole && home <= at : home > hole || home <= at;
        if (stays) continue;
        sIndexKey[hole] = sIndexKey[at];
        sIndexSlot[hole] = sIndexSlot[at];
        hole = at;
    }
    sIndexKey[hole] = 0;
}

/* PSMT8 and PSMT4 rasters become GXM P8 and P4 with their palettes: an 8-bit texel reads CLUT entry csm1(index) (bits 3 and 4 swapped), so the
 * palette is reordered once here, and its alpha doubled, as p4gl_raster.c paletteEntry does. Other formats are not in date94 and are reported. */
static int sFrameAsset[MAX_ASSETS];
/* The game's one frame raster is the display raster, the frame presented last (RpSkyGetDisplayBufferRaster). RenderWare makes its TEX0 with
 * TCC 0 (rwcore.c FUN_004e3320), so the GS reads its colour alone and its As is the vertex's: the alpha in the surface is never read. */
#define FRAME_FORMAT SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1BGR
static int samples_last_frame(uint32_t asset)
{
    const int slot = asset_slot(asset);
    return slot >= 0 && sFrameAsset[slot];
}
/* The replay's stand-in for a frame raster: a copy of the main surface (white until a variant fills it), and the first draw sampling it. */
static uint32_t *sFrameCopy;
static unsigned sFrameDraw = ~0u;
/* The live path's display surfaces, used round robin; sLiveBuffer is the one submitted last. Three, with two swaps pending: the GPU draws
 * frame F + 1 while F waits for its flip and F - 1 is on screen. */
#define LIVE_SURFACES 3
static uint32_t *sLiveMem[LIVE_SURFACES];
static unsigned sLiveBuffer;
/* The replay's main surface. The live path draws into its display surfaces instead and keeps the cut's crossfade here (upload_target). */
static uint32_t *sColourMem;

/* A camera-texture raster (gxm_target_kind: a shadow map, a camera cut's crossfade) is a GXM colour surface over the texture's own memory; a target
 * pass renders straight into it as its own scene, with no copy. Its width and height, 0 for no surface. */
static SceGxmColorSurface sTargetSurface[MAX_ASSETS];
static uint16_t sTargetW[MAX_ASSETS], sTargetH[MAX_ASSETS];
static GxmTargetHeld sTargetHeld[MAX_ASSETS];
static uint8_t sTargetEdgeClear[MAX_ASSETS]; /* the draws read so far leave the target's edge texels at alpha 0 (edge_after) */

/* The 128x128 targets, the field's shadow maps, are rows of one surface, so that one scene draws several (gxm_maps_joined). */
#define MAP_BYTES (GXM_MAP_SIZE * GXM_MAP_SIZE * 4u)
static uint8_t *sMaps;
static uint8_t sMapHeld[GXM_MAP_ROWS];
static SceGxmColorSurface sMapSurface[GXM_MAP_ROWS][GXM_MAPS_JOINED]; /* from a row on, one map more each */

/* The row of a map's texels, -1 for any other address. */
static int map_row(const void *texels)
{
    const uintptr_t at = (uintptr_t)texels - (uintptr_t)sMaps;
    return sMaps != NULL && at < GXM_MAP_ROWS * MAP_BYTES ? (int)(at / MAP_BYTES) : -1;
}

static void maps_open(void)
{
    sMaps = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, GXM_MAP_ROWS * MAP_BYTES, SCE_GXM_MEMORY_ATTRIB_RW);
    for (unsigned row = 0; row < GXM_MAP_ROWS; row++)
        for (unsigned maps = 1; maps <= GXM_MAPS_JOINED && row + maps <= GXM_MAP_ROWS; maps++) {
            const int err = sceGxmColorSurfaceInit(&sMapSurface[row][maps - 1], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                                   SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, GXM_MAP_SIZE, GXM_MAP_SIZE * maps,
                                                   GXM_MAP_SIZE, sMaps + row * MAP_BYTES);
            if (err < 0) fail("sceGxmColorSurfaceInit (maps)", err);
        }
}

/* A target's texels: a free row for a map, its own memory for any other target or when no row is free. */
static uint32_t *target_alloc(int32_t width, int32_t height, SceSize bytes)
{
    if (width == GXM_MAP_SIZE && height == GXM_MAP_SIZE) {
        if (sMaps == NULL) maps_open();
        for (unsigned row = 0; row < GXM_MAP_ROWS; row++)
            if (!sMapHeld[row]) {
                sMapHeld[row] = 1;
                return (uint32_t *)(sMaps + row * MAP_BYTES);
            }
    }
    return gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, bytes, SCE_GXM_MEMORY_ATTRIB_RW);
}

/* A texture's texels and palette. At a width that is not a multiple of 16 GXM's row stride may differ from the copy's, and the sampler read
 * past the copy: such a texture keeps a block of its own, whose rest is zero. */
static uint8_t *raster_alloc(int32_t width, size_t bytes)
{
    uint8_t *texels = width % 16 == 0 ? pool_alloc(&sTexelPool, bytes) : NULL;
    return texels != NULL ? texels : gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, bytes, SCE_GXM_MEMORY_ATTRIB_READ);
}

/* Frees a raster's texels: a map's row, a pool's span, or the memory they own. */
static void texels_free(void *texels)
{
    const int row = map_row(texels);
    if (texels == sColourMem) return;
    if (row >= 0) sMapHeld[row] = 0;
    else if (pool_holds(&sTexelPool, texels, 1)) pool_free(&sTexelPool, texels);
    else gpu_free(texels);
}

static int upload_target(uint32_t asset, const P4PktRaster *r, const uint8_t *pixels)
{
    const uint32_t rowTexels = ((uint32_t)r->width + 7u) & ~7u;
    /* The crossfade's texture, the game's one 16-bit target, comes and goes at every cut, one at a time, where a new block would cost the frame
     * milliseconds. Nothing clears it: a scene may still read the last cut's, and the game fills it before it draws it. */
    const int kept = sLive && r->depth == 16;
    uint32_t *texels = kept ? sColourMem : target_alloc(r->width, r->height, rowTexels * 4u * (uint32_t)r->height);
    sAssetGpu[asset] = texels;
    /* The game's own pixels are the start, cleared when it sent none; GS alpha 0x80 is 1.0, doubled as every alpha here. */
    if (pixels == NULL && !kept) memset(texels, 0, rowTexels * 4u * (uint32_t)r->height);
    for (int32_t y = 0; pixels != NULL && y < r->height; y++)
        for (int32_t x = 0; x < r->width; x++) {
            uint32_t c;
            memcpy(&c, pixels + (uint32_t)y * (uint32_t)r->stride + (uint32_t)x * 4u, 4);
            const uint32_t a = c >> 24;
            texels[(uint32_t)y * rowTexels + (uint32_t)x] = (c & 0x00ffffffu) | ((a >= 128u ? 255u : a * 2u) << 24);
        }
    int err = sceGxmTextureInitLinearStrided(&sTexture[asset], texels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, (unsigned)r->width, (unsigned)r->height, rowTexels * 4u);
    if (err >= 0)
        err = sceGxmColorSurfaceInit(&sTargetSurface[asset], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                     SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, (unsigned)r->width, (unsigned)r->height, rowTexels, texels);
    if (err < 0) {
        say("p3replay: raster %u: %dx%d target surface 0x%08x\n", (unsigned)asset, (int)r->width, (int)r->height, (unsigned)err);
        return 0;
    }
    sTargetHeld[asset] = (GxmTargetHeld){0};
    sTargetW[asset] = (uint16_t)r->width;
    sTargetH[asset] = (uint16_t)r->height;
    sHasTexture[asset] = 1;
    if (r->depth == 16) sAlphaMin[asset] = 255; /* the crossfade's copy leaves 1.0, so the fade's first frame, at full alpha, needs no blend */
    return 1;
}

static void upload_raster(uint32_t asset, const P4PktRaster *r)
{
    sTextureSampler[asset] = 0;
    sAssetGuest[asset] = r->guest;
    const uint8_t *pixels = (const uint8_t *)(r + 1), *palette = pixels + r->pixelBytes;
    /* A frame raster (p4rw_raster.c: 640x448, 32-bit, no pixels): an effect samples the presented frame. The design's display raster is
     * the colour surface last presented, sampled in place (sampled() binds it per frame), with no copy. */
    const GxmTargetKind target = gxm_target_kind(r, WIDTH, HEIGHT);
    if (target != GXM_TARGET_NONE) {
        upload_target(asset, r, target == GXM_TARGET_PIXELS ? pixels : NULL);
        return;
    }
    if (r->pixelBytes == 0 && r->depth == 32) {
        sFrameAsset[asset] = 1;
        return;
    }
    /* PSMCT16 (format 0x1): A1B5G5R5 with red in the low bits, GXM's U1U5U5U5_ABGR; the GS alpha bit expands to 0x80, 1.0 doubled. */
    if (r->depth == 16 && r->pixelBytes >= (uint32_t)r->stride * (uint32_t)r->height && r->stride >= r->width * 2) {
        const uint32_t rowTexels = ((uint32_t)r->width + 7u) & ~7u;
        uint8_t *texels = raster_alloc(r->width, rowTexels * 2u * (uint32_t)r->height);
        sAssetGpu[asset] = texels;
        for (int32_t y = 0; y < r->height; y++) memcpy(texels + (uint32_t)y * rowTexels * 2u, pixels + (uint32_t)y * (uint32_t)r->stride, (size_t)r->width * 2u);
        const int err = sceGxmTextureInitLinearStrided(&sTexture[asset], texels, SCE_GXM_TEXTURE_FORMAT_U1U5U5U5_ABGR, (unsigned)r->width, (unsigned)r->height, rowTexels * 2u);
        if (err < 0) {
            say("p3replay: raster %u: 16-bit sceGxmTextureInitLinearStrided 0x%08x\n", (unsigned)asset, (unsigned)err);
            return;
        }
        sHasTexture[asset] = 1;
        sAlphaMin[asset] = 255;
        for (int32_t y = 0; y < r->height; y++)
            for (int32_t x = 0; x < r->width; x++)
                if ((pixels[(uint32_t)y * (uint32_t)r->stride + (uint32_t)x * 2u + 1u] & 0x80u) == 0u) sAlphaMin[asset] = 0;
        return;
    }
    /* PSMCT24, the card pictures' TMX: the GS reads it with the alpha TEXA gives, 1.0. */
    if (r->depth == 24 && r->stride >= r->width * 3 && r->pixelBytes >= (uint32_t)r->stride * (uint32_t)r->height) {
        const uint32_t rowTexels = ((uint32_t)r->width + 7u) & ~7u;
        uint32_t *texels = (uint32_t *)raster_alloc(r->width, rowTexels * 4u * (uint32_t)r->height);
        sAssetGpu[asset] = texels;
        for (int32_t y = 0; y < r->height; y++)
            for (int32_t x = 0; x < r->width; x++) {
                const uint8_t *c = pixels + (uint32_t)y * (uint32_t)r->stride + (uint32_t)x * 3u;
                texels[(uint32_t)y * rowTexels + (uint32_t)x] = 0xff000000u | (uint32_t)c[2] << 16 | (uint32_t)c[1] << 8 | c[0];
            }
        const int err = sceGxmTextureInitLinearStrided(&sTexture[asset], texels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, (unsigned)r->width, (unsigned)r->height, rowTexels * 4u);
        if (err < 0) {
            say("p3replay: raster %u: 24-bit sceGxmTextureInitLinearStrided 0x%08x\n", (unsigned)asset, (unsigned)err);
            return;
        }
        sHasTexture[asset] = 1;
        sAlphaMin[asset] = 255;
        return;
    }
    /* The PTank rasters (26, 32, 33 in v5) record depth 0; their format still says PSMT4 (0x45) or PSMT8 (0x25). */
    const int32_t depth = r->format == 0x25u ? 8 : r->format == 0x45u ? 4 : r->depth;
    const uint32_t entries = depth == 8 ? 256u : 16u;
    const uint32_t rowBytes = depth == 8 ? (uint32_t)r->width : (uint32_t)r->width / 2;

    if ((depth != 8 && depth != 4) || r->paletteBytes < entries * 4 || (uint32_t)r->stride < rowBytes ||
        r->pixelBytes < (uint32_t)r->stride * (uint32_t)r->height) {
        say("p3replay: raster %u: depth %d format 0x%x not uploaded\n", (unsigned)asset, (int)depth, (unsigned)r->format);
        return;
    }
    uint8_t *gxmPalette = raster_alloc(r->width, 1024 + rowBytes * (uint32_t)r->height);
    uint8_t *texels = gxmPalette + 1024;
    sAssetGpu[asset] = gxmPalette;
    if ((uint32_t)r->stride == rowBytes) memcpy(texels, pixels, rowBytes * (uint32_t)r->height);
    else
        for (int32_t y = 0; y < r->height; y++) memcpy(texels + (uint32_t)y * rowBytes, pixels + (uint32_t)y * (uint32_t)r->stride, rowBytes);
    /* The scan below reads cached copies, the palette built here and the stream's texels: reading the GPU's uncached copy costs a memory
     * access a byte. */
    uint8_t rgba[256 * 4];
    const uint8_t paletteAlphaMin = gxm_palette(palette, depth, rgba);
    memcpy(gxmPalette, rgba, entries * 4u);
    const SceGxmTextureFormat format = depth == 8 ? SCE_GXM_TEXTURE_FORMAT_P8_ABGR : SCE_GXM_TEXTURE_FORMAT_P4_ABGR;
    int err = sceGxmTextureInitLinear(&sTexture[asset], texels, format, (unsigned)r->width, (unsigned)r->height, 0);
    if (err < 0) {
        say("p3replay: raster %u: sceGxmTextureInitLinear 0x%08x\n", (unsigned)asset, (unsigned)err);
        return;
    }
    sceGxmTextureSetPalette(&sTexture[asset], gxmPalette);
    sHasTexture[asset] = 1;
    /* The palette entries the texels use. At a width that is not a multiple of 16, GXM's row stride may differ from the copy's rowBytes,
     * and the sampler read bytes the scan did not: unknown. Where their alpha lies waits for a draw that asks (alpha_facts). */
    if (r->width % 16 != 0) return;
    sAlphaMin[asset] = gxm_palette_alpha_min(rgba, paletteAlphaMin, pixels, rowBytes, (uint32_t)r->height, (uint32_t)r->stride, depth);
    sAlphaFacts[asset] = ALPHA_FACTS_UNBUILT;
}

/* The raster's palette and texels as GXM reads them, copied whole out of its uncached GPU memory into a cached block, which the caller frees:
 * a bulk copy reads many bytes an access, where a scan of the GPU copy reads one. */
static uint8_t *raster_copy(int slot)
{
    const SceGxmTexture *t = &sTexture[slot];
    const int p8 = sceGxmTextureGetFormat(t) == SCE_GXM_TEXTURE_FORMAT_P8_ABGR;
    const uint32_t w = sceGxmTextureGetWidth(t), h = sceGxmTextureGetHeight(t);
    const size_t bytes = 1024u + (p8 ? w : w / 2u) * h;
    uint8_t *copy = malloc(bytes);
    memcpy(copy, sAssetGpu[slot], bytes);
    return copy;
}

/* The raster's texel alphas (sAlphaPlane), of a raster with alpha facts. */
static const uint8_t *alpha_plane(int slot)
{
    if (sAlphaPlane[slot] != NULL) return sAlphaPlane[slot];
    const SceGxmTexture *t = &sTexture[slot];
    const size_t texelCount = (size_t)sceGxmTextureGetWidth(t) * sceGxmTextureGetHeight(t);
    const int p8 = sceGxmTextureGetFormat(t) == SCE_GXM_TEXTURE_FORMAT_P8_ABGR;
    uint8_t *copy = raster_copy(slot);
    const uint8_t *palette = copy, *texels = copy + 1024;
    uint8_t *plane = malloc(texelCount);
    uint8_t alpha[256];
    for (int k = 0; k < (p8 ? 256 : 16); k++) alpha[k] = palette[k * 4 + 3];
    if (p8) {
        for (size_t k = 0; k < texelCount; k++) plane[k] = alpha[texels[k]];
    } else {
        uint16_t both[256]; /* a byte's two texels */
        for (int k = 0; k < 256; k++) both[k] = (uint16_t)(alpha[k & 15] | alpha[k >> 4] << 8);
        for (size_t k = 0; k < texelCount / 2u; k++) memcpy(plane + k * 2u, &both[texels[k]], 2);
    }
    free(copy);
    return sAlphaPlane[slot] = plane;
}

/* A P8 or P4 raster's alpha support and bands (support.h), from its palette and texels, at the first draw that asks: only Im draws read
 * them, and they sample about half the rasters an area sends (boss2819 26 of 60, rooftop-25449 9 of 32, battle-2780 50 of 87). */
static void alpha_facts(int slot)
{
    if (sAlphaFacts[slot] != ALPHA_FACTS_UNBUILT) return;
    sAlphaFacts[slot] = ALPHA_FACTS_BUILT;
    const SceGxmTexture *t = &sTexture[slot];
    const int depth = sceGxmTextureGetFormat(t) == SCE_GXM_TEXTURE_FORMAT_P8_ABGR ? 8 : 4;
    const int w = (int)sceGxmTextureGetWidth(t), h = (int)sceGxmTextureGetHeight(t);
    uint8_t *copy = raster_copy(slot);
    int *lo = malloc((size_t)(2 * (h + 1)) * sizeof *lo), *hi = lo + h + 1;
    gxm_alpha_cells(copy, copy + 1024, depth, w, h, 0, lo, hi);
    free(copy);
    GxmSupportBand *bands = malloc((size_t)(h + 1) * 2u * sizeof *bands);
    const int bandCount = gxm_cells_bands(lo, hi, w, h, bands, &sBandArea[slot]);
    if (bandCount > 0) {
        gxm_band_cuts(bands, bandCount, &sBands[slot]);
        sBandCount[slot] = (uint16_t)bandCount;
    } else {
        free(bands);
    }
    GxmSupportVertex outline[GXM_SUPPORT_MAX];
    const int count = gxm_cells_support(lo, hi, w, h, outline, &sSupportArea[slot]);
    free(lo);
    if (count == 0) return;
    sSupport[slot] = malloc((size_t)count * sizeof *outline);
    memcpy(sSupport[slot], outline, (size_t)count * sizeof *outline);
    sSupportCount[slot] = (uint8_t)count;
}

/* ---- Draws, resolved once at load; the frame loop only issues them. ---- */

enum Kind { MESH, IM2D, IM3D, CLEAR };
enum Group { G_MESH, G_IM, G_DATE, G_COUNT };
/* Alpha-support clipping (clip_to_support): the stamp of a pair drawn only over its support's pixels, and the layer after it. */
enum Clip { CLIP_NONE, CLIP_STAMP, CLIP_LAYER };
/* Stamp and layer fusion (fuse_pairs): the stamp of a pair drawn as one draw, and its layer, which draws it. */
enum Fused { FUSED_NONE, FUSED_STAMP, FUSED_LAYER, FUSED_FLASH, FUSED_TWICE, FUSED_AGAIN };

typedef GxmImVertex ImVertex;

/* A run of a cut draw's triangles (cut_to_cells): its map from UV to its target's pixels and the growth of its cells (gxm_support_map), and
 * its texture's alpha cells above its own dead level, the raster's own; bands 0: no texel gives its fragments alpha, nothing drawn. */
typedef struct {
    float map[6], growU, growV;
    const GxmSupportBand *cells;
    uint32_t bands;
    const GxmSupportBand *strip; /* what haze_cells draws of them: a cut of the same cells, those on the target (fit_strip) */
    uint32_t strips;
    const GxmSupportBand *hull;
    float area, box[4]; /* its triangles' area in pixels, and the box that holds them */
} CellMap;

/* Draws of the haze group as one draw (batch_haze): those before `end`, their cells in the ring, `corners` vertices. end 0: none, the draw on
 * its own. */
typedef struct {
    const ImVertex *vertices;
    uint32_t corners;
    unsigned end;
} HazeBatch;

typedef struct {
    SceGxmPrimitiveType primitive;
    uint8_t kind, group, date, blend; /* an index into blended_with()'s table: 0 opaque (clears), 1 (Cs - Cd) * As + Cd, 2 Cs * As + Cd, 3 Cs + Cd,
                                       * 4 Cd - Cs * As, 5 Cd - Cs * Ad, 6 (Cs - Cd) * Ad + Cd, 7 Cs * Ad + Cd, 8 Cd, 9 Cd - Cs,
                                       * 11 Cs - Cd * As, 12 Cs - Cd * Ad (10: BLEND_HAZE_SUM) */
    uint8_t depthTest, depthWrite, mask;
    uint8_t testMode; /* alphatest.h ALPHA_TEST_*: none; the failing half drawn again (FB_ONLY or RGB_ONLY); a plain discard */
    uint8_t failRgbOnly;
    uint8_t onePass; /* alphatest.h ONE_PASS_*: why TEST_1's test is not drawn */
    uint8_t pass; /* 0 the main target; n: sPass[n], a camera-texture target's scene */
    float alphaThreshold; /* a fragment passes the alpha test when its alpha >= this */
    SceGxmTexture texture; /* a copy, with the draw's filter and address modes */
    uint8_t dual;        /* MESH: how dualTexture is blended on texture in the one draw (DUAL_OVER, DUAL_ADD: kDualSource), or DUAL_NONE */
    SceGxmTexture dualTexture;
    uint8_t fog;         /* rwRENDERSTATEFOGENABLE, and not a mesh wholly nearer than the fog (add_mesh); off: factor 1, colour 0 */
    uint8_t fogAdded;    /* MESH: its fog may be the vertex program's (FP_FOG_ADDED): it moves no pixel by more than GXM_FOG_BEND_MOST levels.
                          * IM2D: its vertices' fog is what it adds to its colour (gxm_last_frame_offset) */
    uint8_t variant[2];  /* the fragment programs (fragment_source) of the draw, and of the failing half of a two-pass test */
    SceGxmFragmentProgram *fp[2];
    SceGxmVertexProgram *vp;
    const SceGxmProgramParameter *uniforms; /* MESH: vp's u */
    uint8_t weights;     /* MESH: the weight slots its bucket's vertices use (GxmBucketBones.weights); 0: an unskinned geometry, every vertex
                          * bone 0 with weight 1 (mesh_vertices) */
    void *vertices;      /* MESH: a GPU-visible interleaved array unless rays; IM: a CPU array copied into the ring each frame */
    uint16_t *indices;   /* MESH: GPU-visible unless heapIndices or rays; IM: CPU, copied into the ring */
    uint8_t heapIndices; /* MESH: a CPU copy (its geometry has no index block), copied into the ring as an Im draw's */
    uint32_t vertexBytes, indexCount;
    float u[60];         /* MESH vertex uniforms */
    float *bones;        /* MESH: boneCount * 12 floats */
    uint32_t boneCount;
    uint8_t cull;        /* SceGxmCullMode */
    float fogColour[4];
    float fix;           /* the fragment colour's factor: GS ALPHA FIX / 128 when C = FIX, else 1 */
    uint16_t box[4];     /* DATE, a mesh on a target whose edge is clear, and an Im draw blended by Ad (reads_dest_alpha): x0, y0, x1, y1 (ends exclusive), pixels of its target
                          * holding every fragment it can draw */
    uint16_t alphaStain[4]; /* DATE, alphaKnown: every pixel of its run's box outside this one holds alpha 1 before the run (known_alphas) */
    uint8_t alphaKnown;
    uint8_t textureOpaque; /* every texel alpha the texture can give is 1 (or no texture) */
    float alphaMin;        /* the smallest alpha a fragment of the draw can have (the texel's times the vertex colour's), -1 unknown */
    uint8_t clip;          /* enum Clip */
    uint8_t afterStamp;    /* Im2D blended by Ad over the pixels of a stamp drawn just before: reads only the alpha the stamp wrote */
    uint8_t alphaRewritten; /* afterStamp: a later draw rewrites every pixel's alpha before any draw reads it (alpha_reads) */
    uint8_t fused;          /* enum Fused */
    uint8_t alphaUnread;    /* no later draw reads the alpha it writes before a rewrite (alpha_reads) */
    uint8_t segment;        /* the haze segment that draws it, 1 for sSegments[0]; 0: none (find_im3d_haze) */
    uint8_t alphaAlone;     /* writes alpha alone, and no stamp's layer reads it: drawn only over alphaRead (alpha_reads) */
    uint8_t alphaReads;     /* the boxes of alphaRead, 0 when no later draw reads its alpha before a draw rewrites it all */
    uint16_t (*alphaRead)[4]; /* alphaAlone: x0, y0, x1, y1 (ends exclusive) in whole tiles, holding every pixel whose alpha one does read */
    uint16_t *seen;         /* Im: its triangles that can change a colour, when the rest write only an alpha nothing reads (drop_unseen) */
    uint32_t seenCount;     /* the indices in seen */
    uint8_t noAlpha;        /* MESH: every vertex alpha is 0, so every fragment's is (drop_unseen) */
    uint8_t supportCount;  /* Im2D writing alpha alone: the vertices of supportPolygon, 0 for none */
    ImVertex *supportPolygon; /* its texture's support on its target (clip_to_support), a convex fan */
    SceGxmFragmentProgram *fill; /* CLIP_LAYER: the program that writes its alpha outside the stamp's support; restoreAlpha: its alpha */
    CellMap *cellMaps;      /* Im blended by As: each run of its triangles' alpha cells, and where it puts them on its target (cut_to_cells) */
    uint8_t cellRuns;       /* 0: not cut */
    uint8_t restoreAlpha;   /* cut, and a later draw reads the alpha it writes: draw_pass writes it again after the run of such draws
                             * (restore_alpha), through `fill` */
    uint8_t *cellRunEnd;    /* the triangle each run ends before */
    float cutPixels;        /* cut: its triangles' area times its cells' share of the texture (P3GXM_HAZE_LOWRES's estimate) */
    uint32_t cutTexture;    /* Im, MESH: its texture's asset index, for alpha_reads to cut it */
    int geometry;           /* MESH: its geometry's slot */
    uint32_t bucket;        /* MESH: its bucket there */
    uint8_t rays;           /* MESH: its light rays cut to what shows (cut_rays): its vertices and indices are the frame's, an Im draw's */
    uint8_t quadCut;        /* MESH: its vertices and indices are its quad's cut to what shows (cut_quad) */
    float sphere[4];        /* MESH: P4PktState.sphere */
    uint8_t projected;      /* rays: its vertices are on the screen already, for its colour to go straight across it (gouraud.h) */
    uint8_t sprites;        /* Im3D: a list of sprites (gxm_sprites_read): six indices and four vertices each, two triangles a run once cut */
    GxmSprite *placed;      /* sprites: each on its target, by its vertices' number over 4; NULL until something asks (place_sprites) */
    uint8_t map;            /* Im3D blended by As with a clamped camera texture whose edge has alpha 0 (add_im), and no later draw reads its alpha
                             * (alpha_reads): drawn only over mapBox */
    uint16_t mapBox[4];     /* x0, y0, x1, y1 (ends exclusive) in whole tiles, holding every pixel with UV in 0..1; empty: no pixel */
    GxmPairGroup *pairGroup; /* MESH, a two-pass test: how its triangles are drawn (test_pairs), or NULL: the two halves whole */
    uint8_t pairGroups;
    const uint8_t *pairKind;   /* its triangles' classes */
    const uint16_t *pairIndex; /* its indices, in cached memory */
    uint32_t test1;
    SceGxmFragmentProgram *pairFp[2]; /* its colour with no test, and the test alone writing no colour */
    uint8_t pairVariant[2];
    uint8_t hazeMesh;       /* MESH: a layer of a haze segment, which reaches hazeBox (mark_mesh_layers) */
    uint16_t hazeBox[4];
    HazeBatch hazeBatch;    /* the haze group's draws from this one that one draw draws (batch_haze) */
} Draw;

typedef struct {
    float pos[3], nrm[3], uv[2];
    uint8_t col[4], boneIndex[4];
    float boneWeight[4];
    float uv2[2];
} MeshVertex;

static MeshVertex *sMeshVertices[MAX_ASSETS]; /* per geometry, built at its first draw */
static uint32_t *sMeshBucketEnd[MAX_ASSETS];   /* per geometry, built at its first draw (mesh_index_block) */
static uint8_t sMeshInOrder[MAX_ASSETS];       /* per geometry: its triangles lie in bucket order (gxm_buckets_in_order) */
static uint16_t *sMeshIndices[MAX_ASSETS];     /* per geometry: its index block in sIndexPool, each bucket's first order written at its
                                                * first draw (bucket_indices); NULL when the pool had no room */
static float (*sMeshBucketBox[MAX_ASSETS])[6];  /* per geometry, per bucket: the geometry-space box of its vertices (lo, hi) */
static GxmBucketBones *sMeshBucketBones[MAX_ASSETS]; /* per skinned geometry, per bucket: where its vertices can go */
/* Per geometry of one quad (cut_quad): its corner at the least UV and its two sides from there, and its cut mesh for each texture it drew
 * with, by asset index; one of QUAD_CUTS others draws it whole. */
#define QUAD_CUTS 4
typedef struct {
    int flat; /* gxm_ray_quad takes it, of one colour and one normal */
    int turned; /* its triangles turn from +v to +u */
    GxmSupportBand uv;
    float at[3], across[3], along[3];
    uint16_t corner;
    struct {
        uint32_t texture;
        MeshVertex *vertices; /* NULL: not worth it, or no room */
        uint16_t *indices;
        int points, indexCount;
        float share;
    } cut[QUAD_CUTS];
    int cuts;
} Quad;
static Quad *sQuads[MAX_ASSETS];
/* Per skinned geometry: the bones its vertices name in any of their four slots (as mesh_vertices keeps them: an index past the bones is
 * bone 0), ascending. No other palette row is read, by the mesh program or the culling: a character's skin names 3 to 58 of its 94 to 123
 * bones. */
static uint8_t *sNamedBones[MAX_ASSETS];
static uint16_t sNamedBoneCount[MAX_ASSETS];
/* A bucket's triangles under its alpha test (testpair.h) as its two-pass draw draws them (split_solid's others alone), each one's class by
 * the texture's alphas and the vertices'. */
typedef struct {
    uint32_t test1, texture, wraps, moved, triangles;
    uint32_t remakes; /* since its first draw: its texture is animated past PAIR_REMAKES, and its halves stay whole */
    uint32_t ranged;  /* the triangles whose `range` is known */
    GxmPairHides hides; /* a rigid geometry's */
    uint16_t *index;
    uint8_t (*range)[4]; /* the least and the most texel alpha of each, then vertex alpha */
    uint8_t *kind;       /* its class at the material's alpha `material` */
    float material;
} TestPair;

static void test_pair_free(TestPair *p)
{
    if (p == NULL) return;
    free(p->hides.plane);
    free(p->index);
    free(p->range);
    free(p->kind);
    free(p);
}

/* Per bucket: its vertex alphas (gxm_bucket_colours); and, with an index block, its triangles as bucket_indices keeps them, first and
 * reordered; and, for a bucket with solid triangles and others, its triangles in RW's order in a span of sIndexPool of their own, made for
 * the first draw whose order shows. */
typedef struct {
    GxmBucketOrder order;
    GxmBucketAlpha alpha;
    GxmFogBend fogBend; /* a rigid geometry's, as far as fog_bend has read it */
    const uint16_t *fogIndices; /* the order it reads them in */
    uint8_t colourRange[4]; /* the most a channel of its prelit colours spans over a triangle; 0 past GXM_GOURAUD_TRIANGLES, where none asks */
    uint16_t *asRecorded;
    TestPair *pair;     /* a two-pass test's (test_pairs), made at its first draw */
} Bucket;
static Bucket *sMeshBuckets[MAX_ASSETS];
/* The triangles a live frame may reorder: about 0.78 M instructions, 4.7 ms at 6 ms per million, over bossfine-2819's steady 4.2 M of the
 * 5.5 M a frame has. 0 keeps every bucket in its first order. */
#ifndef P3GXM_REORDER_TRIANGLES
#define P3GXM_REORDER_TRIANGLES 4000u
#endif
static GxmReorderQueue sReorder;
static int sReorderAtOnce; /* the replay and the bench read a frame once and draw it many times: they reorder at a bucket's first draw */
/* Bisect switches, read once by p3gxm_live_open (P4PC_GXM_DUAL_PASS, P4PC_GXM_DUAL_SAMPLER, P4PC_GXM_UV2_FALLBACK; "0" turns one off):
 * the RpMatFX dual pass at all, its own RwTexture sampler (off: linear, repeat), and a one-set geometry's uv as its uv2. */
static int sDualPass = 1, sDualSampler = 1, sUv2Fallback = 1;

static Draw sDraws[MAX_DRAWS + 1u]; /* the last is never drawn (next_draw) */
static unsigned sDrawCount;

#define MAX_PASSES 64
static int sPassSlot[MAX_PASSES]; /* the target raster's asset slot of each pass; [0] unused (the main target) */
static unsigned sPassCount = 1, sPass;

/* The movie picture. The game's movie raster has no pixels (rwRASTERDONTALLOCATE): the decoder's three planes are its picture. The game
 * thread copies each drawn picture into a free one of the YUV420P3 textures, padded to the GS's power-of-two size the guest UVs address
 * (641/1024 by 449/512 for 640x448); GXM's sampler converts it to RGB (CSC0: BT.601, video range, as the IPU). A picture is free once no
 * submitted flip waits to be walked with it and the last frame that drew it has retired (its fence); the game thread waits when none is.
 * Four: two frames on the GPU, the frame being built and the flip waiting in a live slot may each hold
 * a different picture, and the game thread then still finds one free. */
#define PICTURES 4
#define PICTURE_W 1024u
#define PICTURE_H 512u
#define PICTURE_WAIT_US 200
typedef struct {
    uint8_t *mem;
    uint32_t guest, width, height; /* the raster's guest address and the texture's padded size */
    uint32_t flip;                 /* the flip the game thread copied it on, for the movie trace */
    unsigned bound;                /* flips submitted with it that the render thread has not walked yet */
    unsigned serial;               /* the last live frame that draws it; 0: none */
} Picture;
static Picture sPicture[PICTURES];
extern uint32_t p4pc_flip_count(void);
static int sPictureLatest = -1; /* written by the game thread, read by it at submit; -1 once its raster is released */
static int sPictureNext;        /* the game thread's next picture to fill */
static int sPictureUsed = -1;   /* the picture of the flip the render thread is walking */
static int frame_retired(unsigned serial);

static int movie_trace(void)
{
    static int trace = -1;
    if (trace < 0) {
        const char *e = getenv("P4PC_MOVIE_LOG");
        trace = e != NULL && *e != '\0';
    }
    return trace;
}

static int picture_free(const Picture *p)
{
    return __atomic_load_n(&p->bound, __ATOMIC_ACQUIRE) == 0 && frame_retired(__atomic_load_n(&p->serial, __ATOMIC_RELAXED));
}

static uint32_t pow2(uint32_t v)
{
    uint32_t p = 1;
    while (p < v) p <<= 1;
    return p;
}

int p3gxm_movie_picture(uint32_t rasterGuest, int32_t rasterW, int32_t rasterH, const uint8_t *const plane[3], const int32_t stride[3], int32_t w, int32_t h)
{
    const uint32_t texW = pow2((uint32_t)rasterW), texH = pow2((uint32_t)rasterH);
    if (w <= 0 || h <= 0 || w > rasterW || h > rasterH || texW > PICTURE_W || texH > PICTURE_H) return -1;
    int b = sPictureNext;
    const SceUInt64 asked = sceKernelGetProcessTimeWide();
    while (!picture_free(&sPicture[b])) {
        b = (b + 1) % PICTURES;
        if (b == sPictureNext) sceKernelDelayThread(PICTURE_WAIT_US);
    }
    const SceUInt64 waited = sceKernelGetProcessTimeWide() - asked;
    if (waited >= PICTURE_WAIT_US && movie_trace()) p3gxm_say("p3gxm: movie flip %u waited %u us for a free picture\n", (unsigned)p4pc_flip_count(), (unsigned)waited);
    Picture *p = &sPicture[b];
    const size_t lumaBytes = (size_t)texW * texH, chromaBytes = lumaBytes / 4;
    if (p->mem == NULL) {
        p->mem = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, PICTURE_W * PICTURE_H * 3u / 2u, SCE_GXM_MEMORY_ATTRIB_READ);
        if (p->mem == NULL) return -1;
    }
    if (p->width != texW || p->height != texH) { /* the padding outside the picture is black */
        memset(p->mem, 16, lumaBytes);
        memset(p->mem + lumaBytes, 128, chromaBytes * 2);
        p->width = texW;
        p->height = texH;
    }
    const uint32_t cw = ((uint32_t)w + 1u) / 2u, ch = ((uint32_t)h + 1u) / 2u;
    uint8_t *y = p->mem, *u = y + lumaBytes, *v = u + chromaBytes;
    for (int32_t row = 0; row < h; row++) memcpy(y + (size_t)row * texW, plane[0] + (size_t)row * (size_t)stride[0], (size_t)w);
    for (uint32_t row = 0; row < ch; row++) {
        memcpy(u + (size_t)row * texW / 2u, plane[1] + (size_t)row * (size_t)stride[1], cw);
        memcpy(v + (size_t)row * texW / 2u, plane[2] + (size_t)row * (size_t)stride[2], cw);
    }
    p->guest = rasterGuest;
    p->flip = p4pc_flip_count();
    sPictureNext = (b + 1) % PICTURES;
    __atomic_store_n(&sPictureLatest, b, __ATOMIC_RELEASE);
    return 0;
}

/* RW reuses a destroyed raster's struct for the next raster it creates: a flip submitted after the movie raster is gone must not bind
 * the picture to whatever raster now has its address, or that raster draws as an old movie picture. Flips
 * submitted before keep their picture; their streams still draw the movie raster. */
void p3gxm_movie_released(uint32_t rasterGuest)
{
    const int latest = sPictureLatest;
    if (latest >= 0 && sPicture[latest].guest == rasterGuest) __atomic_store_n(&sPictureLatest, -1, __ATOMIC_RELEASE);
}

int p3gxm_movie_latest(void)
{
    const int latest = __atomic_load_n(&sPictureLatest, __ATOMIC_ACQUIRE);
    if (latest >= 0) __atomic_add_fetch(&sPicture[latest].bound, 1u, __ATOMIC_RELAXED);
    return latest;
}

/* P4PC_MOVIE_LOG (mwply.c's per-call log) also turns on one line per presented flip naming the flip its movie picture was copied on. */
void p3gxm_movie_use(int picture, uint32_t flip)
{
    sPictureUsed = picture;
    if (picture >= 0) {
        __atomic_store_n(&sPicture[picture].serial, sLiveSerial + 1u, __ATOMIC_RELAXED);
        __atomic_sub_fetch(&sPicture[picture].bound, 1u, __ATOMIC_RELEASE);
    }
    if (movie_trace() && picture >= 0) p3gxm_say("p3gxm: movie flip %u samples the picture copied on flip %u\n", (unsigned)flip, (unsigned)sPicture[picture].flip);
}

/* rwTEXTUREADDRESSBORDER (4) holds the edge: the portraits and menu sprites that ask for it span their whole texture, and a repeat puts the far edge's
 * colour on the near one as a thin line. The PS2's driver refuses the mode. */
static uint32_t address_bits(uint32_t address)
{
    return address == 4u ? 3u : address & 3u;
}

/* rwFILTERNEAREST 1, else linear; rwTEXTUREADDRESSWRAP 1, MIRROR 2, CLAMP 3; never 0. */
static uint8_t sampler_key(uint32_t filterMode, uint32_t addressU, uint32_t addressV)
{
    return (uint8_t)(0x80u | (filterMode == 1u) << 4 | address_bits(addressU) << 2 | address_bits(addressV));
}

static void set_sampler(SceGxmTexture *t, uint8_t key)
{
    static const SceGxmTextureAddrMode modes[4] = {SCE_GXM_TEXTURE_ADDR_REPEAT, SCE_GXM_TEXTURE_ADDR_REPEAT, SCE_GXM_TEXTURE_ADDR_MIRROR, SCE_GXM_TEXTURE_ADDR_CLAMP};
    const SceGxmTextureFilter filter = key & 0x10u ? SCE_GXM_TEXTURE_FILTER_POINT : SCE_GXM_TEXTURE_FILTER_LINEAR;
    sceGxmTextureSetMinFilter(t, filter);
    sceGxmTextureSetMagFilter(t, filter);
    sceGxmTextureSetUAddrMode(t, modes[key >> 2 & 3u]);
    sceGxmTextureSetVAddrMode(t, modes[key & 3u]);
}

/* A raster asset with a draw's filter and address modes; the 1x1 white texture when there is none. alphaMin: the smallest alpha the texture can give a fragment (doubled, over 255), -1 unknown. Bilinear filtering cannot go below the
 * smallest texel: its weights are a lerp's f and 1 - f, so each result lies between the texels it mixes; there are no other levels. */
static SceGxmTexture sampled(uint32_t asset, uint32_t filterMode, uint32_t addressU, uint32_t addressV, float *alphaMin)
{
    const int slot = asset_slot(asset);
    const uint8_t sampler = sampler_key(filterMode, addressU, addressV);
    SceGxmTexture t;
    int uploaded = 0;
    *alphaMin = -1.0f;
    const Picture *picture = sPictureUsed >= 0 ? &sPicture[sPictureUsed] : NULL;
    if (slot >= 0 && picture != NULL && sAssetGuest[slot] == picture->guest) {
        if (sceGxmTextureInitLinear(&t, picture->mem, SCE_GXM_TEXTURE_FORMAT_YUV420P3_CSC0, picture->width, picture->height, 0) < 0) return sWhite;
    } else if (slot >= 0 && sFrameAsset[slot] && sLive && sLiveMem[sLiveBuffer] != NULL) {
        /* the display raster: the surface submitted last (sLiveBuffer; the frame being built draws into the next one) */
        static uint8_t told[MAX_ASSETS];
        if (!told[asset % MAX_ASSETS]) {
            told[asset % MAX_ASSETS] = 1;
            say("p3replay: raster asset %u samples the frame presented last\n", (unsigned)asset);
        }
        if (sceGxmTextureInitLinearStrided(&t, sLiveMem[sLiveBuffer], FRAME_FORMAT, WIDTH, HEIGHT, WIDTH * 4) < 0) return sWhite;
        *alphaMin = 1.0f;
    } else if (slot >= 0 && sFrameAsset[slot] && !sLive && sFrameCopy != NULL) {
        if (sFrameDraw == ~0u) sFrameDraw = sDrawCount - 1;
        if (sceGxmTextureInitLinearStrided(&t, sFrameCopy, FRAME_FORMAT, WIDTH, HEIGHT, WIDTH * 4) < 0) return sWhite;
        *alphaMin = 1.0f;
    } else if (slot < 0 || !sHasTexture[slot]) {
        static uint8_t told[MAX_ASSETS];
        if (asset != P4PKT_NONE && !told[asset % MAX_ASSETS]) {
            told[asset % MAX_ASSETS] = 1;
            say("p3replay: raster asset %u drawn white (%s)\n", (unsigned)asset, slot < 0 ? "not resident" : "not uploaded");
        }
        *alphaMin = 1.0f;
        return sWhite;
    } else {
        /* most draws of a raster sample it as the draw before did, so it keeps the modes it was given last */
        if (sTextureSampler[slot] != sampler) set_sampler(&sTexture[slot], sampler), sTextureSampler[slot] = sampler;
        t = sTexture[slot];
        uploaded = 1;
        asset_used(slot);
        if (sAlphaMin[slot] >= 0) *alphaMin = (float)sAlphaMin[slot] / 255.0f;
    }
    if (!uploaded) set_sampler(&t, sampler);
    return t;
}

#define IM_ALPHA_MAX_INDICES 64u /* a picture, not a cloud of particles: what looking at each vertex may cost */

/* The draw's alpha test and blending, by its depth write and the range its fragments' alpha lies in: alphaMin (Draw), and alphaMax.
 * A DATE draw writes no depth, and one that fails in part with RGB_ONLY draws its passing half alone. A failing fragment leaves the frame's
 * alpha, so the pixel stays open to the fragments after it, as on the GS, but the colour it would blend is lost: with the shadows' GEQUAL 8,
 * at most 7/128 of the way to the shadow's. Its half would cost a boss fight's 43 such draws 0.7 ms of vertex work (gpu-model.py). */
static void alpha_test(Draw *d, const P4PktState *s, float alphaMax)
{
    d->test1 = s->test1;
    const GxmAlphaTest test = gxm_alpha_test(s->test1, d->date ? 0 : d->depthWrite, d->alphaMin, alphaMax);
    d->testMode = d->date && test.mode == ALPHA_TEST_TWO_PASS ? ALPHA_TEST_DISCARD : test.mode;
    d->failRgbOnly = test.failRgbOnly;
    d->onePass = test.onePass;
    d->alphaThreshold = test.threshold;
    if (test.notDrawn) {
        static uint8_t told[32]; /* by ATST and AFAIL */
        if (!told[(s->test1 >> 1 & 7u) | (s->test1 >> 12 & 3u) << 3]++) say("p3replay: GS TEST 0x%x drawn with no alpha test\n", (unsigned)s->test1);
    }
    if (test.noDepthWrite) d->depthWrite = 0;
    if (test.onePass == ONE_PASS_CANNOT_PASS && test.failRgbOnly) d->mask &= (uint8_t)~SCE_GXM_COLOR_MASK_A;
    if (test.onePass == ONE_PASS_DEPTH_ONLY) d->mask = SCE_GXM_COLOR_MASK_NONE;
    /* Blending off where it cannot change a pixel, since blending costs every fragment (the bench's no-blend variant, gpu-model.py PARAMS
     * blend): a draw writing alpha alone writes As under every blend (ONE, ZERO on alpha, blended_with), and (Cs - Cd) * As + Cd is Cs when
     * every texel and vertex gives As 1 and no test drops a fragment. That draw is then opaque, so the GPU's hidden-surface removal can skip
     * what a later opaque draw hides. */
    if (d->mask == SCE_GXM_COLOR_MASK_A || d->mask == SCE_GXM_COLOR_MASK_NONE || (d->blend == 1 && d->alphaMin >= 1.0f && d->testMode == ALPHA_TEST_OFF)) d->blend = 0;
}

/* The frame's next draw. One past MAX_DRAWS is made in the entry no pass reads, so it is left out and the game goes on. */
static Draw *next_draw(void)
{
    if (sDrawCount < MAX_DRAWS) return &sDraws[sDrawCount++];
    static int told;
    if (!told++) say("p3gxm: frame %u has more than %u draws: the rest are left out\n", sBuildSerial, MAX_DRAWS);
    return &sDraws[MAX_DRAWS];
}

/* vertexAlphaMin: the smallest alpha the draw's vertex colours give a fragment (doubled, over 255; interpolation stays between the vertices),
 * -1 unknown. vertexAlphaMax: the largest, 1 when nothing smaller is known. */
static Draw *new_draw(const P4PktState *s, uint8_t kind, float vertexAlphaMin, float vertexAlphaMax)
{
    Draw *d = next_draw();
    memset(d, 0, sizeof *d);
    d->pass = (uint8_t)sPass;
    d->kind = kind;
    d->group = kind == MESH ? G_MESH : G_IM;
    d->fix = 1.0f;
    if (s == NULL) return d;
    d->depthTest = s->zTest;
    d->depthWrite = s->zWrite;
    d->date = s->date != 0;
    d->mask = s->frameMask == 0x00ffffffu ? SCE_GXM_COLOR_MASK_A : SCE_GXM_COLOR_MASK_ALL;
    /* rwCULLMODE 2 back, 3 front, with GL's CCW front faces (p4gl_state.c); GXM's winding is the viewport-flipped one, as vitaGL maps it. */
    d->cull = s->cull == 2u ? SCE_GXM_CULL_CW : s->cull == 3u ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_NONE;
    /* GS ALPHA_1 (A - B) * C + D, with D = Cd but in 0x24 (the camera cuts' crossfade: Cs at F 0), 0x06 and 0x16 (Cs - Cd * C).
     * ALPHA 0 (Cs, a PTank with blending off) is opaque. Ad is the destination alpha the surface
     * keeps (doubled, as every alpha here). GXM has no blend constant, so C = FIX moves into the fragment colour: Cs * F + Cd and Cd - Cs * F
     * are ONE, ONE blends of Cs scaled by F (the surface's clamp gives the GS's), and the alpha channel still receives the source alpha.
     * (Cs - Cd) * F + Cd needs F on Cd as well: exact at F 0 (Cd) and F 0x80 (Cs), otherwise drawn with As and reported. */
    const float fix = (float)(s->alphaFix & 0xffu) / 128.0f;
    switch (s->alpha1 & 0xffu) { /* the RpSky ALPHA_1 word: selectors in the low byte, FIX in bits 24-31 (p4gl_state.c reads the same) */
    case 0x00u: d->blend = 0; break;
    case 0x44u: d->blend = 1; break;
    case 0x64u: d->blend = s->alphaFix == 0u ? 8 : s->alphaFix == 0x80u ? 0 : 1; break; /* (Cs - Cd) * F + Cd: Cd at F 0, Cs at F 1 */
    case 0x24u: d->blend = s->alphaFix == 0u ? 0 : 1; break;
    case 0x48u: d->blend = 2; break;
    case 0x68u: d->blend = 3; d->fix = fix; break;
    case 0x42u: d->blend = 4; break;
    case 0x62u: d->blend = 9; d->fix = fix; break;
    case 0x52u: d->blend = 5; break;
    case 0x54u: d->blend = 6; break;
    case 0x58u: d->blend = 7; break;
    case 0x6au: d->blend = 8; break;
    case 0x06u: d->blend = 11; break; /* Dark Embrace's orb: over, it came out red */
    case 0x16u: d->blend = 12; break;
    default: d->blend = 1; say("p3replay: GS ALPHA 0x%x drawn as 0x44\n", (unsigned)s->alpha1); break;
    }
    const uint32_t selectors = s->alpha1 & 0xffu;
    if ((selectors == 0x64u && s->alphaFix != 0u && s->alphaFix != 0x80u) || (selectors == 0x24u && s->alphaFix != 0u)) {
        static uint8_t told[256];
        if (!told[s->alphaFix & 0xffu]++) say("p3replay: GS ALPHA 0x%x FIX 0x%x drawn with As\n", (unsigned)s->alpha1, (unsigned)s->alphaFix);
    }
    /* Cd leaves the colour as it was and writes As: a draw writing alpha alone, exactly. So it gets what such a draw gets: no blend, the
     * pixels whose alpha is read alone (alpha_reads) and a stamp's support (clip_to_support). The title's Start frame (flip 391) draws a
     * screen-wide alpha mask before each of six Ad-weighted text strips, 3.1 M blended fragments. */
    if (d->blend == 8) d->mask = SCE_GXM_COLOR_MASK_A;
    d->fog = s->fog != 0;
    if (s->fog) {
        /* rwRENDERSTATEFOGCOLOR is a << 24 | r << 16 | g << 8 | b, as p4gl_atomic.c reads it. */
        d->fogColour[0] = (float)((s->fogColor >> 16) & 0xffu) / 255.0f;
        d->fogColour[1] = (float)((s->fogColor >> 8) & 0xffu) / 255.0f;
        d->fogColour[2] = (float)(s->fogColor & 0xffu) / 255.0f;
    }
    float textureAlphaMin;
    d->texture = sampled(s->texture, s->filter, s->addressU, s->addressV, &textureAlphaMin);
    d->textureOpaque = textureAlphaMin == 1.0f;
    /* GS TEST_1: ATE, ATST GEQUAL/GREATER (or NOTEQUAL 0) with ref, AFAIL KEEP (0) discards; FB_ONLY (1) and RGB_ONLY (3) still write colour (see
     * p4gl_gs_test_func). ATST NEVER with FB_ONLY is "colour only, no Z" for every fragment. The fragment's alpha is the texel's times the
     * vertex colour's (fragment_source; fog and fix touch RGB only), so its smallest is the product of the two smallest. */
    d->alphaMin = textureAlphaMin < 0.0f || vertexAlphaMin < 0.0f ? -1.0f : textureAlphaMin * vertexAlphaMin;
    alpha_test(d, s, vertexAlphaMax);
    return d;
}

/* Triangle t's vertices into v and its bucket by matIndex, as the front half buckets (p4gl_atomic.c gather_triangles_geometry): a matIndex
 * past the materials goes to the last bucket, materialCount. -1 for a triangle naming a vertex past the geometry's, which no bucket holds. */
static int64_t triangle_bucket(const Geometry *g, uint32_t t, uint16_t v[3])
{
    const P4PktGeometry *h = g->head;
    int16_t mat;
    memcpy(v, g->triangles + t * 8, 6);
    memcpy(&mat, g->triangles + t * 8 + 6, 2);
    if (v[0] >= h->vertexCount || v[1] >= h->vertexCount || v[2] >= h->vertexCount) return -1;
    return (mat >= 0 && (uint32_t)mat < h->materialCount) ? (int64_t)mat : (int64_t)h->materialCount;
}

/* Buckets the geometry's triangles (triangle_bucket), in triangle order within a bucket: bucket b of all is [b == 0 ? 0 : end[b - 1],
 * end[b]). end has materialCount + 1 entries, all zero on entry. */
static void mesh_buckets(const Geometry *g, uint32_t *end, uint16_t *all)
{
    const P4PktGeometry *h = g->head;
    const uint32_t buckets = h->materialCount + 1;

    for (uint32_t pass = 0; pass < 2; pass++) {
        uint32_t start = 0;
        if (pass == 1) {
            for (uint32_t b = 0; b < buckets; b++) {
                const uint32_t n = end[b];
                end[b] = start;
                start += n;
            }
        }
        for (uint32_t t = 0; t < h->triangleCount; t++) {
            uint16_t v[3];
            const int64_t b = triangle_bucket(g, t, v);
            if (b < 0) continue;
            if (pass == 1) memcpy(all + end[b], v, sizeof v);
            end[b] += 3;
        }
    }
}

/* RW lights a geometry with rpGEOMETRYLIGHT (0x20) and normals (rpGEOMETRYNORMALS 0x10 and the array), as p4gl_atomic.c geometry_lit. */
static int geometry_lit(const P4PktGeometry *h)
{
    return (h->flags & 0x20u) != 0 && (h->flags & 0x10u) != 0 && h->normalBytes != 0;
}

/* A geometry's buckets, built at its first draw: its draws then hand GXM a range of its index block. With no room in the index pool, the
 * geometry keeps only its bucket ends and its draws bucket again every frame into a heap copy, which the frame ring takes. Audit builds
 * force that with P3GXM_INDEX_FALLBACK=1. */
static void mesh_index_block(int slot, const Geometry *g)
{
    const P4PktGeometry *h = g->head;
    const uint32_t buckets = h->materialCount + 1;
    uint32_t *end = calloc(buckets, sizeof *end);
    uint16_t *all = malloc((size_t)h->triangleCount * 3 * sizeof *all);
    const uint16_t *triangles = (const uint16_t *)g->triangles;
    sMeshInOrder[slot] = (uint8_t)gxm_buckets_in_order(triangles, h->triangleCount, h->materialCount, h->vertexCount, end);
    if (sMeshInOrder[slot]) {
        gxm_triangle_indices(triangles, h->triangleCount, all);
    } else {
        memset(end, 0, buckets * sizeof *end);
        mesh_buckets(g, end, all);
    }
    const uint32_t total = end[buckets - 1];
#if P3GXM_AUDIT
    static int forced = -1;
    if (forced < 0) forced = getenv("P3GXM_INDEX_FALLBACK") != NULL && strcmp(getenv("P3GXM_INDEX_FALLBACK"), "1") == 0;
    uint16_t *block = forced ? NULL : pool_alloc(&sIndexPool, total * sizeof *block);
#else
    uint16_t *block = pool_alloc(&sIndexPool, total * sizeof *block);
#endif
    if (block == NULL) {
        static int told;
        if (!told++) say("p3gxm: no room for geometry %u's index block (%u bytes): such geometries bucket their indices every frame\n",
                         (unsigned)(sAssetKey[slot] - 1u), (unsigned)(total * sizeof *block));
    }
    if (h->boneCount > 0) {
        sMeshBucketBones[slot] = malloc(buckets * sizeof *sMeshBucketBones[slot]);
        uint8_t named[256] = {0};
        uint32_t last = 0;
        named[0] = h->vertexCount == 0 ? 0 : g->boneIndices[0] == 0;
        for (uint32_t i = 0; i < h->vertexCount; i++) {
            uint32_t four;
            memcpy(&four, g->boneIndices + i * 4u, sizeof four);
            if (four == last) continue;
            last = four;
            named[four & 255u] = named[(four >> 8) & 255u] = named[(four >> 16) & 255u] = named[four >> 24] = 1;
        }
        for (uint32_t i = h->boneCount; i < 256u; i++) named[0] |= named[i];
        sNamedBones[slot] = malloc(h->boneCount);
        for (uint32_t i = 0; i < h->boneCount; i++)
            if (named[i]) sNamedBones[slot][sNamedBoneCount[slot]++] = (uint8_t)i;
    }
    sMeshBuckets[slot] = calloc(buckets, sizeof *sMeshBuckets[slot]);
    float (*box)[6] = malloc(buckets * sizeof *box);
    for (uint32_t b = 0, first = 0; b < buckets; first = end[b++]) {
        const uint32_t triangleCount = (end[b] - first) / 3u;
        const uint8_t *prelit = h->prelitBytes ? g->prelit : NULL;
        uint32_t least = 0, most = 0;
        if (triangleCount > 0) gxm_index_range(all + first, end[b] - first, &least, &most);
        /* bent_corners asks small buckets alone for the range */
        sMeshBuckets[slot][b].alpha = gxm_bucket_colours(all + first, triangleCount, least, most, prelit, triangleCount > GXM_GOURAUD_TRIANGLES ? NULL : sMeshBuckets[slot][b].colourRange);
        /* Each bucket's bounds, over every vertex from its least to its largest index: RW gives a material's vertices a run of their own,
         * which its triangles name whole (every bucket of the captures). A vertex no triangle names would only widen the bounds, so cull
         * less. */
        const uint32_t vertices = triangleCount > 0 ? most - least + 1u : 0u;
        gxm_position_box(g->positions + least * 3u, vertices, box[b]);
        if (h->boneCount > 0) sMeshBucketBones[slot][b] = gxm_bucket_bones(g->positions, g->boneIndices, g->boneWeights, h->boneCount, least, vertices);
    }
    free(all);
    sMeshBucketEnd[slot] = end;
    sMeshBucketBox[slot] = box;
    sMeshIndices[slot] = block;
}

/* The geometry's bucket as mesh_buckets lays it out: its triangles in RW's order. */
static void as_recorded(int slot, const Geometry *g, uint32_t bucket, uint16_t *out)
{
    if (sMeshInOrder[slot]) {
        const uint32_t *end = sMeshBucketEnd[slot], first = bucket == 0 ? 0 : end[bucket - 1];
        gxm_triangle_indices((const uint16_t *)g->triangles + first / 3u * 4u, (end[bucket] - first) / 3u, out);
        return;
    }
    for (uint32_t t = 0, n = 0; t < g->head->triangleCount; t++) {
        uint16_t v[3];
        if (triangle_bucket(g, t, v) != bucket) continue;
        memcpy(out + n, v, sizeof v);
        n += 3;
    }
}

/* The draw's indices: format 4 names the geometry's material bucket (materialIndex), so the GL cache's ranges never enter the stream. */
static uint16_t *mesh_indices(int slot, const Geometry *g, const P4PktDrawMesh *d, uint32_t *count)
{
    const uint32_t buckets = g->head->materialCount + 1;
    if (sMeshBucketEnd[slot] == NULL) {
        const SceUInt64 start = sceKernelGetProcessTimeWide();
        mesh_index_block(slot, g);
        first_use(FIRST_MESH_INDEX, start);
    }
    const uint32_t *end = sMeshBucketEnd[slot];
    uint32_t first = 0;
    *count = 0;
    if (d->materialIndex < buckets) {
        first = d->materialIndex == 0 ? 0 : end[d->materialIndex - 1];
        *count = end[d->materialIndex] - first;
    }
    if (*count != d->indexCount)
        say("p3replay: geometry %u material %u: bucket %u+%u, the stream says %u indices\n", (unsigned)d->geometry, (unsigned)d->materialIndex,
            (unsigned)first, (unsigned)*count, (unsigned)d->indexCount);
    if (*count == 0) return NULL;
    if (sMeshIndices[slot] != NULL) return sMeshIndices[slot] + first;
    uint16_t *out = malloc(*count * 2);
    as_recorded(slot, g, d->materialIndex, out);
    return out;
}

/* Triangle order shows in a draw's pixels through blending, through a pass that writes no depth, and through fragments at equal depth.
 * A draw that tests and writes depth in one pass outside DATE, writing each fragment's colour as it is (opaque, or "over" with every
 * fragment's alpha 1), leaves each pixel its nearest fragment, whatever came first. At equal depth LESS_EQUAL keeps the later one: no two
 * triangles of such a draw tie at a pixel in the 10 captures, and 35 of their 4.8 M pixels tie within one D24 step, so the order is let go
 * there too: a few such pixels change when gxm_reorder reaches their bucket. */
static int order_free(const Draw *d)
{
    const int opaque = d->blend == 0 || (d->blend == 1 && d->alphaMin >= 1.0f);
    return opaque && d->depthTest && d->depthWrite && d->testMode != ALPHA_TEST_TWO_PASS && !d->date;
}

/* A DATE draw writes no depth and each pixel takes its first fragment alone (the run's stencil). When every fragment has the same colour,
 * which one came first cannot show: a flat shadow, whose material is black, over opaque texels and one vertex alpha. */
static int flat_shadow(const Draw *d, const P4PktState *s, const GxmBucketAlpha *alpha)
{
    return d->date && !d->depthWrite && !d->fog && d->textureOpaque && alpha->least == 255 && (s->materialColour & 0xffffffu) == 0;
}

/* The bucket as its first draw lays it out: RW's order, a bucket with solid triangles and others its solid ones first, for split_solid. */
static void first_order(int slot, const Geometry *g, uint32_t material, uint32_t triangles, uint16_t *out)
{
    const GxmBucketAlpha *alpha = &sMeshBuckets[slot][material].alpha;
    if (!alpha->mixed) {
        as_recorded(slot, g, material, out);
        return;
    }
    uint16_t *recorded = malloc(triangles * 3u * sizeof *recorded);
    as_recorded(slot, g, material, recorded);
    gxm_solid_first(recorded, triangles, g->prelit, alpha->solid, out);
    free(recorded);
}

static uint16_t *index_span(uint32_t indices) { return pool_alloc(&sIndexPool, indices * sizeof(uint16_t)); }

/* The bucket's first order with its triangles reordered (gxm_tipsify), as far as gxm_reorderable goes. */
static void write_reordered(int slot, uint32_t material, uint32_t triangles, uint16_t *out)
{
    const uint32_t tipsified = gxm_reorderable(&sMeshBuckets[slot][material].alpha, triangles);
    uint16_t *first = malloc(triangles * 3u * sizeof *first);
    first_order(slot, &sGeometry[slot], material, triangles, first);
    gxm_tipsify(first, tipsified, out);
    memcpy(out + tipsified * 3u, first + tipsified * 3u, (triangles - tipsified) * 3u * sizeof *first);
    free(first);
}

/* Points a draw with indices in its geometry's index block at its bucket reordered when its triangle order cannot show and gxm_reorder has
 * been at the bucket, else at the bucket's first order, which its first draw writes. A draw whose order shows, of a bucket with solid
 * triangles and others, takes the bucket's RW order from a span made once; with no room for one, from a heap copy the ring takes every
 * frame, as a geometry with no index block does. */
static void bucket_indices(Draw *d, int slot, const Geometry *g, uint32_t material, int orderFree)
{
    Bucket *b = &sMeshBuckets[slot][material];
    const uint32_t triangles = d->indexCount / 3u;
    if (b->order.first == NULL) {
        uint16_t *block = sMeshIndices[slot] + (material == 0 ? 0 : sMeshBucketEnd[slot][material - 1]);
        first_order(slot, g, material, triangles, block);
        gxm_bucket_laid(&sReorder, &b->order, block, triangles);
    }
    if (orderFree) {
        if (sReorderAtOnce && b->order.reordered == NULL)
            gxm_reorder_bucket(&(GxmReorderWait){&b->order, slot, material, triangles}, index_span, write_reordered);
        d->indices = gxm_order_free_indices(&sReorder, &b->order, slot, material, triangles);
        return;
    }
    d->indices = b->order.first;
    if (!b->alpha.mixed) return;
    if (b->asRecorded == NULL) {
        b->asRecorded = index_span(d->indexCount);
        if (b->asRecorded != NULL) as_recorded(slot, g, material, b->asRecorded);
    }
    if (b->asRecorded != NULL) {
        d->indices = b->asRecorded;
        return;
    }
    d->indices = malloc(d->indexCount * sizeof *d->indices);
    as_recorded(slot, g, material, d->indices);
    d->heapIndices = 1;
}

/* A two-pass mesh draw whose bucket holds solid triangles (every fragment's alpha 1) and others becomes two draws: the solid ones opaque,
 * with no test, so the GPU's hidden-surface removal can skip what they hide and what hides them; then the others, tested by their own
 * alphas alone. The others keep RW's order. A solid triangle now comes before each of them: one behind it is hidden either way, and one in
 * front blends over it, where RW's order, with the solid triangle later, blended over what was there before both. */
static void split_solid(Draw *solid, const P4PktState *s, const GxmBucketAlpha *alpha)
{
    Draw *others = next_draw();
    *others = *solid;
    solid->indexCount = alpha->solid * 3u;
    solid->alphaMin = 1.0f;
    alpha_test(solid, s, 1.0f);
    others->indices += solid->indexCount;
    others->indexCount -= solid->indexCount;
    alpha_test(others, s, (float)alpha->othersMost / 255.0f);
}

/* The geometry's vertices as recorded (geometry space), with its skin's bone indices and weights; an unskinned geometry has bone 0 with
 * weight 1, and the draw puts its world matrix in bone 0. */
static MeshVertex *mesh_vertices(const Geometry *g)
{
    const P4PktGeometry *h = g->head;
    const uint32_t count = h->vertexCount;
    MeshVertex *v = pool_alloc(&sVertexPool, count * sizeof *v);
    if (v == NULL) {
        static int told;
        if (!told++) say("p3gxm: no room for a geometry's %u vertices (%u pool blocks): its draws are left out until there is\n", (unsigned)count, (unsigned)sVertexPool.count);
        return NULL;
    }
    /* An array the geometry lacks is one value read again for every vertex (step 0). */
    static const float zero[2] = {0.0f, 0.0f}, wholeWeight[4] = {1.0f, 0.0f, 0.0f, 0.0f};
    static const uint8_t boneZero[4] = {0}, black[4] = {0, 0, 0, 255}, white[4] = {255, 255, 255, 255};
    const float *position = g->positions, *uv = h->uvBytes ? g->uv : zero;
    /* A geometry with one UV set gives the dual pass its first set, as p4gl_atomic.c builds its vertices. */
    const float *uv2 = h->uv2Bytes ? g->uv2 : sUv2Fallback ? uv : zero;
    const uint32_t uvStep = h->uvBytes ? 2u : 0u, uv2Step = h->uv2Bytes ? 2u : sUv2Fallback ? uvStep : 0u;
    const uint8_t *colour = h->prelitBytes ? g->prelit : geometry_lit(h) ? black : white, *bone = boneZero;
    const uint32_t colourStep = h->prelitBytes ? 4u : 0u;
    const float *weight = wholeWeight;
    uint32_t boneStep = 0;
    uint8_t *ownBones = NULL; /* the skin again, with bone 0 and weight 0 for each index past the bones */
    if (h->boneCount > 0) {
        bone = g->boneIndices;
        weight = g->boneWeights;
        boneStep = 4u;
        uint32_t past = 0, seen = 0;
        uint8x16_t highest = vdupq_n_u8(0);
        for (; seen + 16u <= count * 4u; seen += 16u) highest = vmaxq_u8(highest, vld1q_u8(bone + seen));
        uint8x8_t eight = vmax_u8(vget_low_u8(highest), vget_high_u8(highest));
#pragma GCC unroll 3
        for (int k = 0; k < 3; k++) eight = vpmax_u8(eight, eight);
        past = vget_lane_u8(eight, 0) >= h->boneCount;
        for (; seen < count * 4u && !past; seen++) past = bone[seen] >= h->boneCount;
        if (past) {
            ownBones = malloc(count * 4u * (1u + sizeof(float)));
            float *ownWeights = (float *)ownBones;
            uint8_t *ownIndices = (uint8_t *)(ownWeights + count * 4u);
            for (uint32_t i = 0; i < count * 4u; i++) {
                ownIndices[i] = bone[i] < h->boneCount ? bone[i] : 0;
                ownWeights[i] = bone[i] < h->boneCount ? weight[i] : 0.0f;
            }
            bone = ownIndices;
            weight = ownWeights;
        }
    }
    static const float noNormal[3] = {0.0f, 0.0f, 0.0f};
    const float *normal = h->normalBytes ? g->normals : noNormal;
    const uint32_t normalStep = h->normalBytes ? 3u : 0u;
    /* Whole 16-byte stores in address order: the pool is uncached, where each store of its own is a memory access. A 32-byte half of every
     * vertex, then the other: the arrays of one half fit the CPU's registers. */
    _Static_assert(sizeof(MeshVertex) == 64 && offsetof(MeshVertex, uv) == 24 && offsetof(MeshVertex, col) == 32 &&
                       offsetof(MeshVertex, boneIndex) == 36 && offsetof(MeshVertex, boneWeight) == 40 && offsetof(MeshVertex, uv2) == 56,
                   "mesh_vertices writes this layout");
    const float *const end = (const float *)(v + count);
    for (float *out = (float *)v; out < end; out += 16) {
        const float32x2_t zx = vld1_lane_f32(normal, vld1_dup_f32(position + 2), 1);
        vst1q_f32(out, vcombine_f32(vld1_f32(position), zx));
        vst1q_f32(out + 4, vcombine_f32(vld1_f32(normal + 1), vld1_f32(uv)));
        position += 3;
        normal += normalStep;
        uv += uvStep;
    }
    float *out = (float *)v + 8;
    if (boneStep == 0 && uv2Step == 0) { /* a rigid geometry with one UV set: the colour alone changes */
        const uint32x2_t noBones = vdup_n_u32(0);
        const float32x4_t rest = vcombine_f32(vld1_f32(weight + 2), vld1_f32(uv2));
        uint32x4_t first = vcombine_u32(noBones, vreinterpret_u32_f32(vld1_f32(weight)));
        for (; out < end; out += 16) {
            first = vld1q_lane_u32((const uint32_t *)colour, first, 0);
            vst1q_f32(out, vreinterpretq_f32_u32(first));
            vst1q_f32(out + 4, rest);
            colour += colourStep;
        }
    }
    for (; out < end; out += 16) {
        const uint32x2_t bytes = vld1_lane_u32((const uint32_t *)bone, vld1_dup_u32((const uint32_t *)colour), 1);
        vst1q_f32(out, vcombine_f32(vreinterpret_f32_u32(bytes), vld1_f32(weight)));
        vst1q_f32(out + 4, vcombine_f32(vld1_f32(weight + 2), vld1_f32(uv2)));
        colour += colourStep;
        bone += boneStep;
        weight += boneStep;
        uv2 += uv2Step;
    }
    free(ownBones);
    return v;
}

/* The UV transform as the mesh program reads it: u[13] the first two columns, u[14].xy the third. */
static void uv_transform(Draw *d, const float uv[3][2])
{
    d->u[52] = uv[0][0];
    d->u[53] = uv[0][1];
    d->u[54] = uv[1][0];
    d->u[55] = uv[1][1];
    d->u[56] = uv[2][0];
    d->u[57] = uv[2][1];
}

/* 1 when the texture is not the white one a draw without a texture has. */
/* Not sceGxmTextureGetData, a call into the firmware: the draws ask 1,200 times in a late fight's frame. */
static int same_texels(const SceGxmTexture *a, const SceGxmTexture *b) { return a->data_addr == b->data_addr; }
static int textured(const SceGxmTexture *t) { return !same_texels(t, &sWhite); }

/* A second pass of a mesh draw over the same vertices, indices and bones, in its own state. */
static Draw *extra_pass(const Draw *base)
{
    Draw *p = next_draw();
    *p = *base;
    p->fix = 1.0f;
    if (base->onePass == ONE_PASS_CANNOT_PASS && base->failRgbOnly) p->mask |= SCE_GXM_COLOR_MASK_A; /* it was the test's */
    if (base->onePass == ONE_PASS_DEPTH_ONLY) p->mask = SCE_GXM_COLOR_MASK_ALL;
    p->testMode = 0;
    p->onePass = 0;
    p->date = 0;
    p->seen = NULL;
    p->seenCount = 0;
    p->fogAdded = 0; /* no MV_FOG_ADDED program reads the second UV set or maps the environment */
    p->alphaMin = -1.0f; /* its texture is its own */
    return p;
}

/* The stream carries an atomic's nodes with each of its material draws: consecutive draws with the same geometry, world matrix and nodes
 * share one palette. The last mesh draw that built a palette, in the stream being read; a palette no
 * draw holds yet (its draws left out so far: add_mesh) is spare, freed when the next palette is built or the next stream starts, and the
 * draws free the rest (frame_reset). */
static const P4PktDrawMesh *sPaletteMesh;
static float *sPalette;
static int sPaletteSpare;

/* Node i of the two draws, for each of the `count` bones `named`, 16 words each. Not memcmp: comparing the nodes with newlib's memcmp cost
 * more render-thread instructions than the bone_rows calls it saved (Vita3K block counts, battle-3453: +0.12 M per flip). NEON, with no
 * early exit: a mismatch rebuilds the palette, which costs far more than the words left. */
static int named_nodes_equal(const uint32_t *a, const uint32_t *b, const uint8_t *named, uint32_t count)
{
    uint32x4_t differ = vdupq_n_u32(0);
    for (uint32_t k = 0; k < count; k++) {
        const uint32_t *x = a + named[k] * 16u, *y = b + named[k] * 16u;
#pragma GCC unroll 4
        for (int q = 0; q < 16; q += 4) differ = vorrq_u32(differ, veorq_u32(vld1q_u32(x + q), vld1q_u32(y + q)));
    }
    const uint32x2_t half = vorr_u32(vget_low_u32(differ), vget_high_u32(differ));
    return (vget_lane_u32(half, 0) | vget_lane_u32(half, 1)) == 0;
}

static const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
static const uint8_t kBoneZero[1] = {0};

/* The draw's palette of boneCount bones, built over the `count` bones `named` (ascending; every other row stays zero, and nothing reads
 * it): bone i is skinToBone[i] then node[i]; a bone the draw does not carry stays zero (RW skips it). An unskinned geometry, and a skinned
 * one drawn without bones, is placed by the world matrix. It reuses the last palette when the geometry, the world matrix and the named
 * nodes are the same, which are all the palette reads. Kept out of line: GCC inlined it into read_capture once mesh_buckets lost a caller,
 * and read_capture then ran 0.15 M more instructions a flip than the call had cost (Vita3K block counts, date94-1370: 0.07 M). */
__attribute__((noinline)) static float *mesh_palette(const P4PktDrawMesh *m, const Geometry *g, uint32_t boneCount, const uint8_t *named,
                                                     uint32_t count)
{
    const float *nodes = (const float *)(m + 1);
    uint32_t carried = 0;
    if (count != 0 && named[count - 1u] < m->boneCount) carried = count;
    while (carried < count && named[carried] < m->boneCount) carried++;
    const P4PktDrawMesh *last = sPaletteMesh;
    if (last != NULL && last->geometry == m->geometry && last->boneCount == m->boneCount && gxm_same_words(last->world, m->world, sizeof m->world / 4u) &&
        named_nodes_equal((const uint32_t *)(last + 1), (const uint32_t *)nodes, named, carried))
        return sPalette;
    if (sPaletteSpare) free(sPalette);
    float *bones = calloc(boneCount * 12, sizeof(float));
    if (g->head->boneCount == 0 || m->boneCount == 0) {
        for (uint32_t k = 0; k < count; k++) bone_rows(kIdentity, m->world, bones + named[k] * 12);
    } else {
        for (uint32_t k = 0; k < carried; k++)
            bone_rows((const float *)(g->skinToBone + named[k] * 64), nodes + named[k] * 16, bones + named[k] * 12);
    }
    sPaletteMesh = m;
    sPalette = bones;
    sPaletteSpare = 1;
    return bones;
}

/* ---- DATE boxes: where a DATE draw's fragments can land, so its stencil seed covers only that (draw_pass) ---- */

/* Per geometry: the bounds of all its buckets for the box of a draw without skinning its vertices, made of the buckets' own at its first
 * DATE draw; sphere NULL before. */
static GxmBucketBones sBoneBounds[MAX_ASSETS];

static GxmBucketBones geometry_bounds(int slot, const P4PktGeometry *h)
{
    const uint32_t buckets = h->materialCount + 1u;
    if (h->boneCount > 0) return gxm_bones_union(sMeshBucketBones[slot], buckets, h->boneCount);
    /* No skin: every vertex is on bone 0 with weight 1 (mesh_vertices). */
    GxmPoint box[1][2] = {{gxm_point_all(INFINITY), gxm_point_all(-INFINITY)}};
    for (uint32_t b = 0; b < buckets; b++) {
        const float *lo = sMeshBucketBox[slot][b], *hi = lo + 3;
        box[0][0] = gxm_point_min(box[0][0], gxm_point(lo));
        box[0][1] = gxm_point_max(box[0][1], gxm_point((const float[4]){hi[0], hi[1], hi[2], 0.0f}));
    }
    GxmBucketBones all = {NULL, NULL, 0, 1.0f, 1.0f, 1};
    gxm_bone_spheres(&all, box, 1);
    return all;
}

static void target_size(unsigned pass, unsigned *width, unsigned *height)
{
    const int onTarget = pass > 0 && pass < MAX_PASSES;
    *width = onTarget ? sTargetW[sPassSlot[pass]] : WIDTH;
    *height = onTarget ? sTargetH[sPassSlot[pass]] : HEIGHT;
}

/* The box from bounds on the clip coordinates of every point the draw can rasterise: x in [x0, x1], y in [y0, y1], w in [w0, w1]. The
 * viewport maps x / w and y / w to pixels (begin_scene); with w > 0 throughout, the extremes of x / w lie at the corners. A point with w
 * near 0 or below may need clipping that no box from these bounds holds: the whole target. One pixel of margin covers the GPU's rounding. */
static void full_box(Draw *d)
{
    unsigned width, height;
    target_size(d->pass, &width, &height);
    d->box[0] = d->box[1] = 0;
    d->box[2] = (uint16_t)width;
    d->box[3] = (uint16_t)height;
}

/* A pixel edge from a normalised device coordinate, rounded outward by `out` (-1 or 1) with a pixel to spare, within the target. */
static uint16_t box_edge(float ndc, float size, float out)
{
    const float pixel = size * 0.5f * (1.0f + gxm_minf(gxm_maxf(ndc, -2.0f), 2.0f));
    const float edge = out < 0.0f ? gxm_floorf(pixel) - 1.0f : gxm_ceilf(pixel) + 1.0f;
    return (uint16_t)gxm_minf(gxm_maxf(edge, 0.0f), size);
}

static void clip_box(Draw *d, const float x[2], const float y[2], const float w[2])
{
    if (!(w[0] > 1e-6f) || !isfinite(x[0] + x[1] + y[0] + y[1] + w[1])) {
        full_box(d);
        return;
    }
    unsigned width, height;
    target_size(d->pass, &width, &height);
    const float32x2_t inverse = {1.0f / w[0], 1.0f / w[1]};
    const float32x4_t ends = {x[0], -y[1], -x[1], y[0]}; /* the least x and y down, and the most of both, negated: each edge rounds down (the viewport flips y) */
    const float32x4_t ndc = vminq_f32(vmulq_lane_f32(ends, inverse, 0), vmulq_lane_f32(ends, inverse, 1));
    const float32x4_t half = {(float)width * 0.5f, (float)height * 0.5f, (float)width * 0.5f, (float)height * 0.5f}, centre = {half[0], half[1], -half[0], -half[1]};
    const float32x4_t pixel = vaddq_f32(centre, vmulq_f32(half, vmaxq_f32(vminq_f32(ndc, vdupq_n_f32(2.0f)), vdupq_n_f32(-2.0f))));
    const float32x4_t whole = vcvtq_f32_s32(vcvtq_s32_f32(pixel)), one = vdupq_n_f32(1.0f);
    const float32x4_t down = vsubq_f32(vsubq_f32(whole, gxm_four_less(pixel, whole)), one);
    const float32x4_t least = {0.0f, 0.0f, -(float)width, -(float)height}, most = {(float)width, (float)height, 0.0f, 0.0f};
    const int32x4_t edge = vcvtq_s32_f32(vminq_f32(vmaxq_f32(down, least), most));
    d->box[0] = (uint16_t)vgetq_lane_s32(edge, 0);
    d->box[1] = (uint16_t)vgetq_lane_s32(edge, 1);
    d->box[2] = (uint16_t)-vgetq_lane_s32(edge, 2);
    d->box[3] = (uint16_t)-vgetq_lane_s32(edge, 3);
}

/* A mesh draw's box. The vertex program puts a vertex at clip row . (sum of w_k B_k g, 1) for its bones' palette rows B_k and geometry-space
 * position g: with s the weight sum and x_k = row . (B_k g, 1), that is a mix, with weights w_k / s, of s * x_k + (1 - s) * t, t the row's
 * constant. Bone k's g lie in its box (gxm_skin_seen). */
static void mesh_box(Draw *d, const GxmBucketBones *b)
{
    if (b->weightMin < 0.0f) {
        full_box(d);
        return;
    }
    if (b->count == 0) {
        memset(d->box, 0, sizeof d->box);
        return;
    }
    float seen[4];
    if (!gxm_skin_seen(b, d->bones, d->u, seen)) {
        full_box(d);
        return;
    }
    clip_box(d, (const float[2]){seen[0], seen[2]}, (const float[2]){seen[1], seen[3]}, (const float[2]){1.0f, 1.0f});
}

/* Cuts a rigid mesh draw's box to its bucket's own: its geometry's one sphere reaches far past a long flat mesh (the October arena's
 * shadows: 944 x 309 pixels for a mesh on 305 x 223), and a DATE seed shades every pixel of the box. */
static void cut_to_bucket_box(Draw *d, const float bucket[6])
{
    float seen[4];
    if (!gxm_box_seen(bucket, bucket + 3, d->bones, d->u, seen)) return;
    if (seen[0] > seen[2]) {
        memset(d->box, 0, sizeof d->box);
        return;
    }
    unsigned width, height;
    target_size(d->pass, &width, &height);
    const uint16_t box[4] = {box_edge(seen[0], (float)width, -1.0f), box_edge(-seen[3], (float)height, -1.0f), /* the viewport flips y */
                             box_edge(seen[2], (float)width, 1.0f), box_edge(-seen[1], (float)height, 1.0f)};
    for (int k = 0; k < 2; k++) {
        if (box[k] > d->box[k]) d->box[k] = box[k];
        if (box[k + 2] < d->box[k + 2]) d->box[k + 2] = box[k + 2];
    }
    if (d->box[2] <= d->box[0] || d->box[3] <= d->box[1]) memset(d->box, 0, sizeof d->box);
}

/* The last boxed mesh draw's palette, clip rows and box: an atomic's material draws share a palette (add_mesh), and under one camera a box.
 * Reset with the palette, per stream. */
static const float *sBoxBones;
static float sBoxClip[16];
static uint16_t sBoxLast[4];

/* An Im draw's box, from its clip-space vertices. */
static void im_box(Draw *d)
{
    const ImVertex *v = d->vertices;
    float x[2] = {INFINITY, -INFINITY}, y[2] = {INFINITY, -INFINITY}, w[2] = {INFINITY, -INFINITY};
    for (uint32_t i = 0; i < d->vertexBytes / sizeof *v; i++) {
        x[0] = gxm_minf(x[0], v[i].pos[0]), x[1] = gxm_maxf(x[1], v[i].pos[0]);
        y[0] = gxm_minf(y[0], v[i].pos[1]), y[1] = gxm_maxf(y[1], v[i].pos[1]);
        w[0] = gxm_minf(w[0], v[i].pos[3]), w[1] = gxm_maxf(w[1], v[i].pos[3]);
    }
    clip_box(d, x, y, w);
}

/* What a frame of the game may read of fogged meshes' triangles: an area entry's would cost it 9 M instructions at once. */
#define FOG_TRIANGLES 1024u
static uint32_t sFogTriangles; /* left to this frame */

/* What the bucket's triangles let the vertex program's fog move (fog.h), read a share a frame from its first fogged draw on; NULL until
 * then, and the draw works its fog out per pixel. */
static const GxmFogBend *fog_bend(const Draw *d, const Geometry *g, Bucket *b)
{
    const uint32_t triangles = d->indexCount / 3u;
    if (b->fogBend.read == triangles) return &b->fogBend;
    if (sFogTriangles == 0) return NULL;
    if (b->fogIndices != d->indices) { /* reordered since */
        memset(&b->fogBend, 0, sizeof b->fogBend);
        b->fogIndices = d->indices;
    }
    const uint32_t left = triangles - b->fogBend.read, now = left < sFogTriangles ? left : sFogTriangles;
    sFogTriangles -= now;
    gxm_fog_bend_more(&b->fogBend, d->indices, b->fogBend.read + now, g->positions, geometry_lit(g->head) ? g->normals : NULL, g->head->prelitBytes ? g->prelit : NULL);
    return b->fogBend.read == triangles ? &b->fogBend : NULL;
}

/* A box that holds every fragment of a draw: a mesh's from its bucket's bounds. */
static void reach_box(Draw *d)
{
    if (d->kind == CLEAR) {
        full_box(d);
    } else if (d->kind != MESH) {
        im_box(d);
    } else if (d->weights != 0) {
        mesh_box(d, &sMeshBucketBones[d->geometry][d->bucket]);
    } else {
        const float *b = sMeshBucketBox[d->geometry][d->bucket];
        float least[4], most[4];
        gxm_box_ends(b, b + 3, d->bones, d->u, least, most);
        clip_box(d, (const float[2]){least[0], most[0]}, (const float[2]){least[1], most[1]}, (const float[2]){least[2], most[2]});
    }
}

/* A draw blended by Ad, other than a stamp's layer (which reads the alpha its stamp wrote just before). */
static int reads_dest_alpha(const Draw *d)
{
    return (d->blend == 5 || d->blend == 6 || d->blend == 7 || d->blend == 12) && !d->afterStamp;
}

/* A shadow whose every fragment passes its alpha test leaves its whole mesh at an alpha under GS bit 7, by its own write or where DATE stopped it.
 * A pass over the same triangles that adds black and writes such an alpha too changes nothing DATE reads. */
static int shadow_holds_alpha(const Draw *shadow, const P4PktState *s)
{
    return shadow->date && !s->zWrite && s->materialColour >> 24 < 255u && gxm_alpha_test(s->test1, 0, shadow->alphaMin, 1.0f).mode == ALPHA_TEST_OFF;
}

/* Leaves the whole draw out: wholly_unseen. */
static void leave_out(Draw *d)
{
    d->seen = d->indices;
    d->seenCount = 0;
}

/* A shadow whose every fragment fails its alpha test and leaves the frame as it was: with KEEP, or with RGB_ONLY blended by an alpha of 0. */
static int shadow_changes_nothing(const Draw *d, float alphaMax)
{
    if (!d->date) return 0;
    if (d->onePass == ONE_PASS_CANNOT_PASS) return d->failRgbOnly && d->blend == 1 && alphaMax == 0.0f;
    return d->testMode == ALPHA_TEST_DISCARD && !d->failRgbOnly && alphaMax <= d->alphaThreshold - ALPHA_TEST_MARGIN / 2.0f;
}

/* 1 when the draw (and its RpMatFX passes) is added, -1 when it has no pixel to draw, 0 when it cannot be drawn. */
static int add_mesh(const P4PktDrawMesh *m, const P4PktLights *lights, const float clip[16], const P4PktCamera *cam, const P4PktMaterial *mat)
{
    const int slot = asset_slot(m->geometry);
    if (slot < 0 || sGeometry[slot].head == NULL) return 0;
    const Geometry *g = &sGeometry[slot];
    const P4PktGeometry *h = g->head;
    if (h->triangleBytes == 0) return 0;
    const int lit = geometry_lit(h);
    if (h->boneCount > MAX_BONES) {
        say("p3replay: geometry %u has %u bones, over %u\n", (unsigned)m->geometry, (unsigned)h->boneCount, MAX_BONES);
        return 0;
    }
    uint32_t indexCount;
    uint16_t *indices = mesh_indices(slot, g, m, &indexCount);
    if (indices == NULL) return 0;
    /* A bucket wholly beyond one side of the view has no pixel to draw, nor have its RpMatFX passes: left out. */
    if (h->boneCount == 0) {
        float world[12];
        bone_rows(kIdentity, m->world, world);
        const float *box = sMeshBucketBox[slot][m->materialIndex];
        if (gxm_box_outside(box, box + 3, world, clip)) {
            if (sMeshIndices[slot] == NULL) free(indices);
            return -1;
        }
    }
    const uint32_t boneCount = h->boneCount > 0 ? h->boneCount : 1;
    const uint8_t *named = h->boneCount > 0 ? sNamedBones[slot] : kBoneZero;
    float *bones = mesh_palette(m, g, boneCount, named, h->boneCount > 0 ? sNamedBoneCount[slot] : 1u);
    if (h->boneCount > 0 && gxm_spheres_outside(&sMeshBucketBones[slot][m->materialIndex], bones, clip)) {
        if (sMeshIndices[slot] == NULL) free(indices);
        return -1;
    }
    if (sMeshVertices[slot] == NULL && (sMeshVertices[slot] = mesh_vertices(g)) == NULL) {
        if (sMeshIndices[slot] == NULL) free(indices);
        return -1;
    }
    asset_used(slot);

    const float materialAlpha = (float)(m->state.materialColour >> 24) / 255.0f;
    const GxmBucketAlpha *alpha = &sMeshBuckets[slot][m->materialIndex].alpha;
    const float alphaMax = (float)alpha->most / 255.0f * materialAlpha;
    Draw *d = new_draw(&m->state, MESH, (float)alpha->least / 255.0f * materialAlpha, alphaMax);
    const int parallel = cam->projection == 2u;
    if (d->fog && !parallel) { /* a parallel camera's clip w is no depth */
        /* A bucket wholly nearer than the fog's start has a fog factor of 1 throughout: drawn as with fog off. */
        const float *box = sMeshBucketBox[slot][m->materialIndex];
        const float farthest = h->boneCount == 0 ? gxm_box_farthest(box, box + 3, bones, clip)
                                                 : gxm_spheres_farthest(&sMeshBucketBones[slot][m->materialIndex], bones, clip);
        if (gxm_before_fog(farthest, cam->fogPlane, cam->farPlane)) {
            d->fog = 0;
            memset(d->fogColour, 0, sizeof d->fogColour);
        }
    }
    d->noAlpha = alpha->most == 0 || m->state.materialColour >> 24 == 0;
    d->geometry = slot;
    d->bucket = m->materialIndex;
    memcpy(d->sphere, m->state.sphere, sizeof d->sphere);
    d->cutTexture = m->state.texture;
    MeshVertex *v = sMeshVertices[slot];
    d->boneCount = boneCount;
    d->weights = h->boneCount == 0 ? 0u : (uint8_t)sMeshBucketBones[slot][m->materialIndex].weights;
    d->bones = bones;
    sPaletteSpare = 0;
    d->vertices = v;
    d->indices = indices;
    d->heapIndices = sMeshIndices[slot] == NULL;
    d->indexCount = indexCount;
    d->primitive = SCE_GXM_PRIMITIVE_TRIANGLES;
    const int split = !d->heapIndices && alpha->mixed && materialAlpha == 1.0f && d->testMode == ALPHA_TEST_TWO_PASS && d->textureOpaque &&
                      d->blend == 1 && d->depthTest && d->depthWrite;
    if (!d->heapIndices) bucket_indices(d, slot, g, m->materialIndex, split || order_free(d) || flat_shadow(d, &m->state, alpha));
    if (shadow_changes_nothing(d, alphaMax)) leave_out(d);

    memcpy(d->u, clip, 16 * sizeof(float));
    const float ka = mat ? mat->surface[0] : 1.0f, kd = mat ? mat->surface[2] : 1.0f;
    if (lit && lights != NULL) {
        for (int c = 0; c < 3; c++) d->u[16 + c] = lights->ambient[c] * ka;
        d->u[19] = 1.0f;
        float toward[2][3];
        if (h->boneCount == 0) p4gl_rigid_lights(m->world, lights->at, toward);
        else memcpy(toward, lights->at, sizeof toward);
        for (uint32_t l = 0; l < 2 && l < lights->directionalCount; l++) {
            for (int c = 0; c < 3; c++) {
                d->u[20 + l * 8 + c] = toward[l][c];
                d->u[24 + l * 8 + c] = lights->colour[l][c] * kd;
            }
        }
    }
    const uint32_t colour = m->state.materialColour;
    for (int c = 0; c < 4; c++) d->u[36 + c] = (float)((colour >> (8 * c)) & 0xffu) / 255.0f;
    float fog[3];
    p4gl_fog_planes(parallel, cam->nearPlane, cam->farPlane, cam->fogPlane, cam->farPlane, fog);
    d->u[40] = fog[0];
    d->u[41] = fog[1];
    d->u[42] = d->fog ? 1.0f : 0.0f;
    d->u[43] = fog[2];
    d->fogAdded = 0;
    if (d->fog && !parallel && h->boneCount == 0 && !d->date && d->fix == 1.0f && (colour & 0xffffffu) != 0) {
        const GxmFogBend *known = fog_bend(d, g, &sMeshBuckets[slot][m->materialIndex]);
        const float bend = known == NULL ? INFINITY : gxm_fog_bend_levels(known, bones, clip, cam->fogPlane, cam->farPlane, d->u[19] > 0.5f ? &d->u[16] : NULL, &d->u[36]);
        for (int c = 0; c < 3; c++) d->u[23 + c * 4] = d->fogColour[c];
        d->fogAdded = bend <= GXM_FOG_BEND_MOST;
    }
    static const float noTransform[3][2] = {{1, 0}, {0, 1}, {0, 0}};
    uv_transform(d, mat ? mat->uv : noTransform);
    const int onTarget = d->pass > 0 && d->pass < MAX_PASSES;
    if (d->date || (onTarget && sTargetEdgeClear[sPassSlot[d->pass]] && !d->noAlpha)) {
        if (sBoneBounds[slot].sphere == NULL) sBoneBounds[slot] = geometry_bounds(slot, h);
        if (d->bones == sBoxBones && gxm_same_words(d->u, sBoxClip, sizeof sBoxClip / 4u)) {
            memcpy(d->box, sBoxLast, sizeof d->box);
        } else {
            mesh_box(d, &sBoneBounds[slot]);
            sBoxBones = d->bones;
            memcpy(sBoxClip, d->u, sizeof sBoxClip);
            memcpy(sBoxLast, d->box, sizeof sBoxLast);
        }
        if (h->boneCount == 0) cut_to_bucket_box(d, sMeshBucketBox[slot][m->materialIndex]);
    }
    if (onTarget && !d->noAlpha) {
        unsigned width, height;
        target_size(d->pass, &width, &height);
        if (d->box[0] == 0 || d->box[1] == 0 || d->box[2] >= width || d->box[3] >= height) sTargetEdgeClear[sPassSlot[d->pass]] = 0;
    }
    if (reads_dest_alpha(d) && !d->date) reach_box(d);
    if (mat == NULL) {
        if (split) split_solid(d, &m->state, alpha);
        return 1;
    }

    /* RpMatFX, in p4gl_atomic.c's order: the dual pass (effects 4 and 6), then the environment pass (2). Both draw the same triangles
     * again with no alpha test and no DATE. */
    const Draw base = *d;
    if (split) split_solid(d, &m->state, alpha);
    float untested; /* the extra passes draw with no alpha test */
    /* Each pass draws right after the base, testing depth. When the base is order-free and discards nothing, every pixel holds the depth of
     * the base's nearest triangle there, so only that triangle passes again: the pass's order cannot show either. */
    const int passesOrderFree = order_free(&base) && base.testMode == ALPHA_TEST_OFF;
    if (sDualPass && (mat->effects == 4u || mat->effects == 6u) && asset_slot(mat->dualTexture) >= 0) {
        /* RwBlendFunction pairs: SRCALPHA (5) over INVSRCALPHA (6) or ONE (2); the game's walls use these two. */
        const int over = mat->dualSrcBlend == 5u && mat->dualDstBlend == 6u, add = mat->dualSrcBlend == 5u && mat->dualDstBlend == 2u;
        if (!over && !add) say("p3replay: dual blend %u %u drawn as SRCALPHA, ONE\n", (unsigned)mat->dualSrcBlend, (unsigned)mat->dualDstBlend);
        const uint32_t sampler = sDualSampler ? mat->dualSampler : 2u | 1u << 8 | 1u << 12;
        const SceGxmTexture texture = sampled(mat->dualTexture, sampler & 255u, (sampler >> 8) & 15u, (sampler >> 12) & 15u, &untested);
        /* One draw: both passes shade the base's nearest fragment alone, with the same vertex colour. */
        const int joins = split ? order_free(d) && d->testMode == ALPHA_TEST_OFF : passesOrderFree;
        const Draw *second = &base; /* what the dual pass draws again: of a split bucket whose solid triangles hold it, the others */
        if (joins && d->weights == 0 && d->mask == SCE_GXM_COLOR_MASK_ALL && textured(&d->texture) && textured(&texture)) {
            d->dual = over ? DUAL_OVER : DUAL_ADD;
            d->dualTexture = texture;
            memcpy(&d->u[44], mat->dualUv, 6 * sizeof(float));
            if (!split) return 1;
            second = d + 1;
        }
        Draw *p = extra_pass(second);
        p->texture = texture;
        p->blend = over ? 1 : 2;
        p->depthWrite = 0;
        uv_transform(p, mat->dualUv);
        p->u[58] = 1.0f;
        if (second == &base && !p->heapIndices) bucket_indices(p, slot, g, m->materialIndex, passesOrderFree);
    }
    /* ALPHA 0x68 with FIX 0x80 adds the map as it is; 0x58, of a material that keeps its gloss in the frame's alpha, adds it times that alpha. */
    const int envAdds = (mat->envAlpha & 0xffu) == 0x68u && mat->envFix == 0x80u, envAddsByFrame = (mat->envAlpha & 0xffu) == 0x58u;
    const int black = (colour & 0xffffffu) == 0;
    if (mat->effects == 2u && asset_slot(mat->envTexture) >= 0 && (envAdds || (envAddsByFrame && !(black && shadow_holds_alpha(&base, &m->state))))) {
        Draw *p = extra_pass(&base);
        p->texture = sampled(mat->envTexture, 2u, 1u, 1u, &untested);
        p->blend = envAdds ? 3 : 7;
        uint8_t rgba[4];
        memcpy(rgba, &colour, sizeof rgba);
        p4gl_env_vertex_color(rgba, m->state.texture != P4PKT_NONE, mat->envCoefficient, &p->u[36]);
        for (int c = 0; c < 3; c++) {
            p->u[44 + c] = mat->envRows[0][c];
            p->u[48 + c] = mat->envRows[1][c];
        }
        p->u[59] = 1.0f; /* a black pass draws too: it writes depth where the base's test failed */
        p->fogColour[0] = p->fogColour[1] = p->fogColour[2] = 0.0f; /* the pass fogs to black (FOGCOL 0) */
        p->depthWrite = m->state.zWrite; /* the base's test may have left the base none */
        if (envAddsByFrame && black) { /* it adds nothing: its alpha alone, which reads no other */
            p->blend = 0;
            p->mask = SCE_GXM_COLOR_MASK_A;
        }
        if (reads_dest_alpha(p)) reach_box(p);
        if (!p->heapIndices) bucket_indices(p, slot, g, m->materialIndex, passesOrderFree || (envAdds && gxm_adds_in_any_order(p->depthWrite, untested)));
    }
    return 1;
}

/* GL primitive enums, as the front half records them (p4gl_im2d.c, p4gl_im3d.c). */
static int gxm_primitive(uint32_t gl, SceGxmPrimitiveType *out)
{
    switch (gl) {
    case 1: *out = SCE_GXM_PRIMITIVE_LINES; return 1;
    case 4: *out = SCE_GXM_PRIMITIVE_TRIANGLES; return 1;
    case 5: *out = SCE_GXM_PRIMITIVE_TRIANGLE_STRIP; return 1;
    case 6: *out = SCE_GXM_PRIMITIVE_TRIANGLE_FAN; return 1;
    default: return 0;
    }
}

/* Alpha-support clipping. date94's DistortParticle effect (mdlEffect.c) draws each particle as a pair of Im2D quads over the same pixels:
 * a stamp that writes destination alpha alone (FBMSK 0x00FFFFFF), Ad = As, from a soft blob whose texels are zero over a third of the quad,
 * then a layer blended by that alpha: GS ALPHA 0x54 (Cs - Cd) * Ad + Cd, 0x58 Cs * Ad + Cd or 0x52 Cd - Cs * Ad. Where all four bilinear
 * taps of the stamp's texture have alpha 0, the stamp writes Ad = 0 and the layer then leaves RGB at Cd exactly (a factor of 0 on Cs, of 1
 * on Cd) and writes its own As. So outside the stamp's support (support.h) the pair's only effect is the layer's alpha write.
 * The pair is drawn as recorded, same vertices and so the same interpolation, with coverage cut by the stencil: the support polygon on the
 * target, grown by half a pixel, takes the scene's next stencil value (fragment program disabled: the ISP alone), the stamp and the layer
 * pass only where the stencil holds it, and the layer is drawn again where it does not with its alpha write alone, blending off (Draw.fill:
 * the vertex colour, or the texture too when the texture's alpha is not 1 everywhere: the As it wrote). A pixel's stencil holds the value
 * when its centre is in the polygon, and every fragment whose texture position can read alpha has its centre there; the rest are the
 * fragments drawn again for alpha, unless a later draw rewrites every alpha before any draw reads it (alpha_reads). Both draws keep
 * their depth test and write no depth, so they cover the same pixels.
 * A stamp is a candidate when it writes alpha alone, with no alpha test and no depth write, on a texture with a support, and the polygon
 * spares about CLIP_MIN_PIXELS or more: the stencil draw and the alpha draw cost two draws' vertex work (about 4 us, gpu-model.py
 * draw_us), and each pixel spared saves its two textured blended fragments less the alpha draw's colour-only one (about 4.2 ns). The
 * polygon's vertices are the support outline's, moved and mapped (support.h): a multiply-add or two each, no square root or division. */
#define CLIP_TRIANGLES 16
#define CLIP_MIN_PIXELS 1024.0f

static uint32_t triangle_count(SceGxmPrimitiveType primitive, uint32_t count)
{
    return primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? count / 3 : primitive == SCE_GXM_PRIMITIVE_LINES || count < 3 ? 0 : count - 2;
}

/* A triangle list, strip or fan's triangles as vertex index triples; returns how many. */
static uint32_t triangle_corners(SceGxmPrimitiveType primitive, const uint16_t *order, uint32_t count, uint16_t (*corner)[3])
{
    const uint32_t triangles = triangle_count(primitive, count);
    for (uint32_t t = 0; t < triangles; t++) {
        corner[t][0] = primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? order[t * 3] : primitive == SCE_GXM_PRIMITIVE_TRIANGLE_FAN ? order[0] : order[t];
        corner[t][1] = primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? order[t * 3 + 1] : order[t + 1];
        corner[t][2] = primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? order[t * 3 + 2] : order[t + 2];
    }
    return triangles;
}

/* 1 when two Im draws cover the same triangles: the same three positions (depth included) for each, in any order. */
static int same_triangles(const Draw *a, const Draw *b)
{
    uint16_t ca[CLIP_TRIANGLES][3], cb[CLIP_TRIANGLES][3];
    if (triangle_count(a->primitive, a->indexCount) > CLIP_TRIANGLES || triangle_count(b->primitive, b->indexCount) > CLIP_TRIANGLES) return 0;
    const uint32_t na = triangle_corners(a->primitive, a->indices, a->indexCount, ca), nb = triangle_corners(b->primitive, b->indices, b->indexCount, cb);
    if (na != nb) return 0;
    const ImVertex *va = a->vertices, *vb = b->vertices;
    uint8_t used[CLIP_TRIANGLES] = {0};
    for (uint32_t t = 0; t < nb; t++) {
        uint32_t match = 0;
        for (; match < na; match++) {
            if (used[match]) continue;
            int all = 1;
            for (int k = 0; k < 3 && all; k++) {
                int any = 0;
                for (int j = 0; j < 3; j++) any |= memcmp(vb[cb[t][k]].pos, va[ca[match][j]].pos, sizeof va->pos) == 0;
                all = any;
            }
            if (all) break;
        }
        if (match == na) return 0;
        used[match] = 1;
    }
    return 1;
}

/* The pair's layer when d follows a stamp with a support polygon; then d's own polygon when d is a stamp candidate. */
/* An Im2D draw that writes alpha alone, at every pixel it covers. */
static int writes_alpha_alone(const Draw *d)
{
    return d->kind == IM2D && d->mask == SCE_GXM_COLOR_MASK_A && d->testMode == ALPHA_TEST_OFF && !d->depthWrite && !d->date;
}

static void clip_to_support(Draw *d, uint32_t texture, int pixelsW, int pixelsH)
{
    Draw *stamp = sDrawCount >= 2 ? &sDraws[sDrawCount - 2] : NULL;
    if (stamp != NULL && writes_alpha_alone(stamp) && stamp->pass == d->pass && (d->blend == 5 || d->blend == 6 || d->blend == 7) &&
        d->kind == IM2D && d->testMode == ALPHA_TEST_OFF && !d->depthWrite && !d->date && d->depthTest == stamp->depthTest &&
        same_triangles(stamp, d)) {
        d->afterStamp = 1;
        if (stamp->supportPolygon != NULL && stamp->clip == CLIP_NONE) {
            stamp->clip = CLIP_STAMP;
            d->clip = CLIP_LAYER;
        }
    }
    const int slot = asset_slot(texture);
    if (!writes_alpha_alone(d) || slot < 0 || !same_texels(&d->texture, &sTexture[slot])) return;
    alpha_facts(slot);
    if (sSupportCount[slot] == 0) return;
    const uint32_t triangles = triangle_count(d->primitive, d->indexCount);
    if (triangles == 0 || triangles > CLIP_TRIANGLES) return;
    uint16_t corner[CLIP_TRIANGLES][3], local[CLIP_TRIANGLES][3];
    triangle_corners(d->primitive, d->indices, d->indexCount, corner);
    const ImVertex *v = d->vertices;
    float screen[CLIP_TRIANGLES * 3][2], uv[CLIP_TRIANGLES * 3][2];
    float covered = 0.0f;
    for (uint32_t t = 0; t < triangles; t++) {
        for (int k = 0; k < 3; k++) {
            const ImVertex *p = &v[corner[t][k]];
            const uint32_t at = t * 3 + (uint32_t)k;
            screen[at][0] = (p->pos[0] + 1.0f) * 0.5f * (float)pixelsW;
            screen[at][1] = (1.0f - p->pos[1]) * 0.5f * (float)pixelsH;
            uv[at][0] = p->uv[0];
            uv[at][1] = p->uv[1];
            local[t][k] = (uint16_t)at;
        }
        covered += fabsf(gxm_support_cross(screen[t * 3], screen[t * 3 + 1], screen[t * 3 + 2])) * 0.5f;
    }
    /* The pixels it spares, for the cost check alone: its share of a draw that maps the whole texture once, as a particle quad does. */
    if (covered * (1.0f - sSupportArea[slot]) < CLIP_MIN_PIXELS) return;
    float polygon[GXM_SUPPORT_MAX][2];
    const int count = gxm_support_polygon(sSupport[slot], sSupportCount[slot], (int)sceGxmTextureGetWidth(&d->texture),
                                          (int)sceGxmTextureGetHeight(&d->texture), (const float (*)[2])screen, (const float (*)[2])uv,
                                          (const uint16_t (*)[3])local, (int)triangles, 0.5f, polygon);
    if (count == 0) return;
    ImVertex *fan = frame_calloc((size_t)count, sizeof *fan);
    for (int k = 0; k < count; k++) {
        fan[k].pos[0] = polygon[k][0] / (float)pixelsW * 2.0f - 1.0f;
        fan[k].pos[1] = 1.0f - polygon[k][1] / (float)pixelsH * 2.0f;
        fan[k].pos[3] = 1.0f;
        fan[k].fog = 1.0f;
    }
    d->supportPolygon = fan;
    d->supportCount = (uint8_t)count;
}

/* The most triangles cut_to_cells cuts: Draw.cellRunEnd holds a triangle's index in a byte. The live front half records a PTank as one
 * draw (the guardian's haze: 62 sprites, 124 triangles); the GL recorder of the captures records the layers its exact blend splits it into. */
#define CUT_TRIANGLES 255

/* The largest vertex alpha of a triangle, as its bits: those of floats from 0 up are in the floats' order. */
static int32_t largest_alpha(const ImVertex *v, const uint16_t corner[3])
{
    int32_t largest = 0;
    for (int k = 0; k < 3; k++) {
        int32_t bits;
        memcpy(&bits, &v[corner[k]].col[3], sizeof bits);
        if (bits > largest) largest = bits;
    }
    return largest;
}

/* The dead level (support.h gxm_dead_alpha) of the triangles whose largest vertex alpha has these bits. */
static int bits_dead(int32_t bits)
{
    float alpha;
    memcpy(&alpha, &bits, sizeof alpha);
    return gxm_dead_alpha(alpha);
}

/* The bands of a raster's texels with alpha above a dead level (sBands, sDeadBands), and their share of the texture; NULL when there is
 * none. */
static const GxmBandCuts *dead_bands(int slot, int dead, int texW, int texH, float *area)
{
    *area = dead == 0 ? sBandArea[slot] : 0.0f;
    if (dead == 0) return &sBands[slot];
    if (dead == 255) return NULL;
    if (sDeadBands[slot] == NULL) sDeadBands[slot] = calloc(1, sizeof *sDeadBands[slot]);
    DeadBands *levels = sDeadBands[slot];
    if (levels->cuts[dead] == NULL) {
        /* The plane is a P8 texture whose palette entry i has alpha i. */
        static uint8_t identity[256 * 4];
        for (int i = 0; i < 256; i++) identity[i * 4 + 3] = (uint8_t)i;
        GxmBandCuts *cuts = calloc(1, sizeof *cuts + (size_t)(texH + 1) * 2u * sizeof *cuts->band);
        GxmSupportBand *band = (GxmSupportBand *)(cuts + 1);
        const int count = gxm_alpha_bands(identity, alpha_plane(slot), 8, texW, texH, dead, band, &levels->area[dead]);
        if (count > 0) gxm_band_cuts(band, count, cuts);
        levels->cuts[dead] = cuts;
    }
    *area = levels->area[dead];
    return levels->cuts[dead]->cuts == 0 ? NULL : levels->cuts[dead];
}

/* A run's cells, its map and area known; box: its triangles' on a target of width by height pixels. */
static void fit_strip(CellMap *m, const GxmBandCuts *cuts, float width, float height)
{
    m->bands = m->strips = 0;
    if (cuts == NULL) return;
    m->cells = cuts->band;
    m->bands = cuts->count[0];
    m->hull = &cuts->hull;
    const int cut = gxm_band_cut(cuts, m->area);
    m->strip = cuts->band + cuts->first[cut];
    m->strips = cuts->count[cut];
    if (m->box[0] >= 0.0f && m->box[1] >= 0.0f && m->box[2] <= width && m->box[3] <= height) return;
    uint32_t first;
    m->strips = gxm_bands_shown(m->map, m->growV, m->strip, m->strips, width, height, &first);
    m->strip += first;
}

/* The sprites of d on its target, worked out once a frame. */
static const GxmSprite *place_sprites(Draw *d)
{
    if (d->placed != NULL) return d->placed;
    unsigned width, height;
    target_size(d->pass, &width, &height);
    const uint32_t sprites = d->vertexBytes / (GXM_SPRITE_CORNERS * sizeof(ImVertex));
    const ImVertex *v = d->vertices;
    GxmSprite *placed = frame_alloc(sprites * sizeof *placed);
    for (uint32_t s = 0; s < sprites; s++) placed[s] = gxm_sprite_place(&v[s * GXM_SPRITE_CORNERS], (float)width, (float)height);
    return d->placed = placed;
}

/* cut_to_cells for a list of sprites: each is a run. */
static void cut_sprites(Draw *d, int slot, int anyAlpha)
{
    const uint32_t sprites = d->indexCount / GXM_SPRITE_INDICES;
    const ImVertex *v = d->vertices;
    const GxmSprite *placed = place_sprites(d);
    int32_t alpha[CUT_TRIANGLES / 2], largest = 0;
    float covered = 0.0f;
    for (uint32_t s = 0; s < sprites; s++) {
        covered += placed[s].twice[0] * 0.5f;
        covered += placed[s].twice[1] * 0.5f;
        int32_t bits = 0;
        if (!anyAlpha) memcpy(&bits, &v[s * GXM_SPRITE_CORNERS].col[3], sizeof bits);
        alpha[s] = bits > 0 ? bits : 0;
        if (bits > largest) largest = bits;
    }
    const int dead = anyAlpha ? 0 : bits_dead(largest);
    const int texW = (int)sceGxmTextureGetWidth(&d->texture), texH = (int)sceGxmTextureGetHeight(&d->texture);
    float area;
    dead_bands(slot, dead, texW, texH, &area);
    if (covered * (1.0f - area) < CLIP_MIN_PIXELS) return;
    d->cutPixels = covered * area;
    unsigned width, height;
    target_size(d->pass, &width, &height);
    CellMap *maps = frame_alloc(sprites * sizeof *maps);
    uint8_t *runEnd = frame_alloc(sprites);
    int32_t lastAlpha = largest;
    int lastDead = dead;
    for (uint32_t s = 0; s < sprites; s++) {
        CellMap *m = &maps[s];
        if (!gxm_sprite_map(&placed[s], 0.5f, m->map, &m->growU, &m->growV)) return;
        m->area = placed[s].twice[0] * 0.5f + placed[s].twice[1] * 0.5f;
        gxm_sprite_box(&placed[s], m->box);
        if (alpha[s] != lastAlpha) lastAlpha = alpha[s], lastDead = bits_dead(lastAlpha);
        float share;
        fit_strip(m, dead_bands(slot, lastDead, texW, texH, &share), (float)width, (float)height);
        if (m->bands * 4u > QUAD_CORNERS) return;
        runEnd[s] = (uint8_t)(s * 2u + 2u);
    }
    d->cellMaps = maps;
    d->cellRuns = (uint8_t)sprites;
    d->cellRunEnd = runEnd;
}

/* An Im draw blended by its source alpha ((Cs - Cd) * As + Cd, Cs * As + Cd, Cd - Cs * As) leaves the colour as it was wherever its
 * fragment's alpha is 0, whatever the vertex colour and fog. On the GS that alpha is a whole value (texel alpha * vertex alpha >> 7,
 * alphatest.h gxm_gs_alpha, as p4gl_im3d.c floors it): 0 wherever the texture's sample alpha times the vertex alpha is under one step, so
 * wherever the sample's taps are all at or under the run's dead level (support.h gxm_dead_alpha of its largest vertex alpha). The PS2 and
 * GL leave those pixels as they were; the float alpha here blended them by up to 1/128. A run needs only the pixels of its texture's
 * cells above that level (gxm_alpha_bands, cached per raster for the level asked for last), which draw_pass marks in the stencil first;
 * none, when no texel is above it. It still writes its alpha outside them: where a later draw reads it, draw_pass writes it again after the
 * run of cut draws (alpha_reads, restore_alpha). A run of triangles that each share a vertex with the one before (a particle's quad; an
 * Im2D list repeats a quad's shared vertices, so there a position and texture coordinates) has one map from UV to the target, affine when
 * all its vertices have one w (a sprite facing the camera, as the PTank's are), and is drawn on its own, in the draw's order, inside its
 * own cells: a pixel of one particle inside another's cells would be shaded for nothing. The Thebel guardian's fight draws its haze as
 * dozens of PTank sprites larger than the screen, each a smoke texture at a vertex alpha of 1 to 64 of 255 under a material alpha of 0x27:
 * at 2 of 255 a texel needs alpha 221 of 255 for a step. The level is each run's own, as one sprite of a list may be faint and
 * the next strong; the whole list's decides only whether to cut. With anyAlpha the cells are those above 0, where a fragment's float alpha is 0
 * exactly: an Im2D draw is cut so (its float alpha was always blended), and only where no later draw reads its alpha (alpha_reads cuts it).
 * date94-1370's particles of the stamps' soft blob drawn Cd - Cs * As shaded 0.46 M fragments in one draw. */
static void cut_to_cells(Draw *d, uint32_t texture, int pixelsW, int pixelsH, int anyAlpha)
{
    const int slot = asset_slot(texture);
    if (d->kind == MESH || d->primitive != SCE_GXM_PRIMITIVE_TRIANGLES || (d->blend != 1 && d->blend != 2 && d->blend != 4) ||
        d->testMode != ALPHA_TEST_OFF || d->depthWrite || d->date || d->mask != SCE_GXM_COLOR_MASK_ALL || slot < 0 ||
        !same_texels(&d->texture, &sTexture[slot]))
        return;
    const uint32_t triangles = d->indexCount / 3u;
    if (triangles == 0 || triangles > CUT_TRIANGLES) return;
    alpha_facts(slot);
    if (sBandCount[slot] == 0) return;
    if (d->sprites) {
        cut_sprites(d, slot, anyAlpha);
        return;
    }
    const uint16_t (*corner)[3] = (const uint16_t (*)[3])d->indices;
    const ImVertex *v = d->vertices;
    int32_t alpha[CUT_TRIANGLES], largest = 0;
    if (!anyAlpha)
        for (uint32_t t = 0; t < triangles; t++) {
            alpha[t] = largest_alpha(v, corner[t]);
            if (alpha[t] > largest) largest = alpha[t];
        }
    const int dead = anyAlpha ? 0 : bits_dead(largest);
    const int texW = (int)sceGxmTextureGetWidth(&d->texture), texH = (int)sceGxmTextureGetHeight(&d->texture);
    float area;
    dead_bands(slot, dead, texW, texH, &area);
    float screen[CUT_TRIANGLES * 3][2], uv[CUT_TRIANGLES * 3][2];
    uint16_t local[CUT_TRIANGLES][3];
    float covered = 0.0f, covers[CUT_TRIANGLES];
    for (uint32_t t = 0; t < triangles; t++) {
        for (int k = 0; k < 3; k++) {
            const ImVertex *p = &v[corner[t][k]];
            const uint32_t at = t * 3 + (uint32_t)k;
            if (!(p->pos[3] > 0.0f) || p->pos[3] != v[corner[t][0]].pos[3]) return;
            screen[at][0] = (p->pos[0] / p->pos[3] + 1.0f) * 0.5f * (float)pixelsW;
            screen[at][1] = (1.0f - p->pos[1] / p->pos[3]) * 0.5f * (float)pixelsH;
            uv[at][0] = p->uv[0];
            uv[at][1] = p->uv[1];
            local[t][k] = (uint16_t)at;
        }
        covers[t] = fabsf(gxm_support_cross(screen[t * 3], screen[t * 3 + 1], screen[t * 3 + 2])) * 0.5f;
        covered += covers[t];
    }
    if (covered * (1.0f - area) < CLIP_MIN_PIXELS) return;
    d->cutPixels = covered * area;
    CellMap *maps = frame_alloc(triangles * sizeof *maps);
    uint8_t *runEnd = frame_alloc(triangles);
    uint32_t runs = 0;
    for (uint32_t first = 0, end; first < triangles; first = end) {
        for (end = first + 1; end < triangles; end++) {
            const uint16_t *a = corner[end - 1], *b = corner[end];
            int shared = 0;
            for (int i = 0; i < 3 && !shared; i++)
                for (int j = 0; j < 3 && !shared; j++)
                    shared = a[i] == b[j] || (d->kind == IM2D && memcmp(v[a[i]].pos, v[b[j]].pos, sizeof v->pos) == 0 &&
                                               memcmp(v[a[i]].uv, v[b[j]].uv, sizeof v->uv) == 0);
            if (!shared || v[b[0]].pos[3] != v[a[0]].pos[3]) break;
        }
        CellMap *m = &maps[runs];
        if (!gxm_support_map(texW, texH, (const float (*)[2])screen, (const float (*)[2])uv, (const uint16_t (*)[3])&local[first], (int)(end - first),
                             0.5f, m->map, &m->growU, &m->growV))
            return;
        int32_t runLargest = 0;
        float32x2_t low = vld1_f32(screen[first * 3u]), high = low;
        m->area = 0.0f;
        for (uint32_t t = first; t < end; t++) {
            if (!anyAlpha && alpha[t] > runLargest) runLargest = alpha[t];
            m->area += covers[t];
#pragma GCC unroll 3
            for (uint32_t k = 0; k < 3u; k++) {
                const float32x2_t at = vld1_f32(screen[t * 3u + k]);
                low = vmin_f32(low, at), high = vmax_f32(high, at);
            }
        }
        vst1_f32(m->box, low);
        vst1_f32(m->box + 2, high);
        float share;
        fit_strip(m, dead_bands(slot, anyAlpha ? 0 : runLargest == largest ? dead : bits_dead(runLargest), texW, texH, &share), (float)pixelsW, (float)pixelsH);
        if (m->bands * 4u > QUAD_CORNERS) return;
        runEnd[runs++] = (uint8_t)end;
    }
    d->cellMaps = maps;
    d->cellRuns = (uint8_t)runs;
    d->cellRunEnd = runEnd;
}

/* A cut draw that drop_unseen leaves triangles out of stays cut, at the level it is cut at when none is left out: its triangles left out
 * have alpha 0 at every fragment and add nothing to its largest vertex alpha, so they change neither its dead level nor any colour inside
 * its cells. A run left out whole goes, its cells with it, and a run left out in part is drawn whole. bossfine-2819's haze has a draw of 25
 * sprites, one of them at alpha 0, which uncut shaded 3.8 M fragments for 0.7 M inside its cells. Whether drop_unseen leaves a triangle
 * out depends on the draws after it, so alpha_reads cuts each Im draw once, when it knows. Until the guardian's screen-wide darkening
 * (rect_pixels) let drop_unseen thin the boss's haze, a thinned Im3D draw was cut at level 0, as its uncut float alpha had drawn it; the dead
 * level is the GS's own (a fragment under its first step changes nothing) and the level every other Im3D draw is cut at. */

/* The indices of d's runs that keep a triangle of d->seen, in order (seen keeps the triangles it keeps in d's order), their maps moved
 * down to match; seen goes. */
static void keep_seen_runs(Draw *d)
{
    uint16_t *kept = frame_alloc(d->indexCount * sizeof *kept);
    uint32_t count = 0, seenAt = 0, runs = 0;
    for (uint32_t g = 0, first = 0; g < d->cellRuns; first = d->cellRunEnd[g++]) {
        const uint32_t end = d->cellRunEnd[g];
        int seen = 0;
        for (uint32_t t = first; t < end && seenAt < d->seenCount; t++) {
            if (memcmp(d->seen + seenAt, d->indices + t * 3u, 3 * sizeof *kept) != 0) continue;
            seenAt += 3;
            seen = 1;
        }
        if (!seen) continue;
        memcpy(kept + count, d->indices + first * 3u, (end - first) * 3u * sizeof *kept);
        count += (end - first) * 3u;
        d->cellMaps[runs] = d->cellMaps[g];
        d->cellRunEnd[runs++] = (uint8_t)(count / 3u);
    }
    d->indices = kept;
    d->indexCount = count;
    d->cellRuns = (uint8_t)runs;
    d->seen = NULL;
    d->seenCount = 0;
}

/* Draw d's corner triangles (cover.h) into out, when it writes alpha at every pixel they cover, whatever was there: an Im2D draw of one or
 * two triangles with no depth test, no alpha test and no stencil cut. Returns how many; 0 for any other draw. */
static int corner_triangles(const Draw *d, GxmCornerTriangle out[2])
{
    if (d->kind != IM2D || d->date || d->clip != CLIP_NONE || d->testMode != ALPHA_TEST_OFF || d->depthTest) return 0;
    const uint32_t triangles = triangle_count(d->primitive, d->indexCount);
    if (triangles == 0 || triangles > 2) return 0;
    uint16_t corner[2][3];
    triangle_corners(d->primitive, d->indices, d->indexCount, corner);
    const ImVertex *v = d->vertices;
    for (uint32_t t = 0; t < triangles; t++) {
        const float *const p[3] = {v[corner[t][0]].pos, v[corner[t][1]].pos, v[corner[t][2]].pos};
        if (!gxm_corner_triangle(p, &out[t])) return 0;
    }
    return (int)triangles;
}

/* The pixel box of an Im draw of two triangles making a rectangle (cover.h gxm_rect_pixels); 0 for any other. */
static int quad_pixels(const Draw *d, uint16_t box[4])
{
    if (triangle_count(d->primitive, d->indexCount) != 2) return 0;
    uint16_t corner[2][3];
    triangle_corners(d->primitive, d->indices, d->indexCount, corner);
    const ImVertex *v = d->vertices;
    const float *const p[6] = {v[corner[0][0]].pos, v[corner[0][1]].pos, v[corner[0][2]].pos,
                               v[corner[1][0]].pos, v[corner[1][1]].pos, v[corner[1][2]].pos};
    unsigned width, height;
    target_size(d->pass, &width, &height);
    return gxm_rect_pixels(p, (float)width, (float)height, box);
}

/* Draw d's pixel box (quad_pixels), when it writes alpha at every pixel of it, whatever was there: a draw corner_triangles
 * would take, of two triangles making a rectangle. boss-2916 darkens the whole screen after the guardian's haze with 56 such tiles. */
static int rect_pixels(const Draw *d, uint16_t box[4])
{
    if (d->kind != IM2D || d->date || d->clip != CLIP_NONE || d->testMode != ALPHA_TEST_OFF || d->depthTest) return 0;
    return quad_pixels(d, box);
}

/* 1 when draw d writes alpha at every pixel of the box, as a quad turned any way (gxm_quad_holds). A layer cut to its stamp's support does too: it is
 * drawn again outside it for its alpha, unless a later draw rewrites that. Nyx' spell ends its frame with such a layer, larger than the
 * screen: the alpha of all the smoke before it, some 160 draws written again (restore_alpha), was never read. */
static int quad_rewrites(const Draw *d, const uint16_t box[4])
{
    if (box[2] <= box[0] || box[3] <= box[1] || d->kind != IM2D || d->date || d->clip == CLIP_STAMP || d->testMode != ALPHA_TEST_OFF || d->depthTest ||
        (d->mask != SCE_GXM_COLOR_MASK_ALL && d->mask != SCE_GXM_COLOR_MASK_A) || triangle_count(d->primitive, d->indexCount) != 2)
        return 0;
    uint16_t corner[2][3];
    triangle_corners(d->primitive, d->indices, d->indexCount, corner);
    const ImVertex *v = d->vertices;
    const float *const p[6] = {v[corner[0][0]].pos, v[corner[0][1]].pos, v[corner[0][2]].pos,
                               v[corner[1][0]].pos, v[corner[1][1]].pos, v[corner[1][2]].pos};
    unsigned width, height;
    target_size(d->pass, &width, &height);
    return gxm_quad_holds(p, (float)width, (float)height, box);
}

/* What the draws after a point of a pass's walk read of the alpha there: the pixels some draw reads before a draw rewrites them all (a box,
 * empty when x1 <= x0, and the same as boxes of tiles, which leave out what lies between two shadows); the corner triangles drawn since the last read, by missing corner (one that two corner triangles cover together
 * rewrites them all at the earlier one); and the rectangles drawn since the last read (rect_pixels: a set of them that holds the box
 * rewrites it all, gxm_boxes_add). */
typedef struct {
    uint16_t read[4];
    GxmReads reads;
    GxmCornerTriangle corner[4];
    uint8_t corners;
    GxmBoxes rects;
    uint8_t inRun; /* the walk is inside a DATE run */
} AlphaAhead;

static void box_union(uint16_t box[4], const uint16_t add[4])
{
    if (add[2] <= add[0] || add[3] <= add[1]) return;
    if (box[2] <= box[0] || box[3] <= box[1]) {
        memcpy(box, add, 4 * sizeof *box);
        return;
    }
    for (int k = 0; k < 2; k++) {
        if (add[k] < box[k]) box[k] = add[k];
        if (add[k + 2] > box[k + 2]) box[k + 2] = add[k + 2];
    }
}

/* Every triangle of the draw is left out (drop_unseen, join_flashes). */
static int wholly_unseen(const Draw *d) { return d->seen != NULL && d->seenCount == 0; }

static void read_alpha(AlphaAhead *a, const uint16_t box[4])
{
    if (box[2] <= box[0] || box[3] <= box[1]) return;
    box_union(a->read, box);
    gxm_reads_add(&a->reads, box);
    a->corners = 0;
    a->rects.count = 0;
}

/* Draw d's alpha writes, then its reads, into what the draws from d on read of the alpha before d. */
static void alpha_ahead(AlphaAhead *a, AlphaAhead *beforeRun, const Draw *d)
{
    unsigned width, height;
    target_size(d->pass, &width, &height);
    GxmCornerTriangle corner[2];
    const int triangles = corner_triangles(d, corner);
    int rewrites = d->kind == CLEAR && d->mask == SCE_GXM_COLOR_MASK_ALL;
    for (int t = 0; t < triangles && !rewrites; t++) {
        const GxmCornerTriangle *opposite = &a->corner[corner[t].missing ^ 3u];
        rewrites = (a->corners & 1u << (corner[t].missing ^ 3u)) && gxm_corner_triangles_cover(&corner[t], opposite);
        a->corner[corner[t].missing] = corner[t];
        a->corners |= (uint8_t)(1u << corner[t].missing);
    }
    uint16_t rect[4];
    rewrites = rewrites || quad_rewrites(d, a->read);
    if (!rewrites && a->rects.count < GXM_BOXES && rect_pixels(d, rect)) rewrites = gxm_boxes_add(&a->rects, rect, a->read);
    if (rewrites) {
        memset(a->read, 0, sizeof a->read);
        a->reads.count = 0;
        a->corners = 0;
        a->rects.count = 0;
    }
    /* A DATE draw reads the alpha over its box where it is not known (its run's stencil seed), and so does a draw blended by Ad
     * over its own, other than a stamp's layer (im_box, reach_box). */
    if (d->date && wholly_unseen(d)) return;
    if (!d->date && !reads_dest_alpha(d)) return;
    if (d->date) {
        if (!a->inRun) *beforeRun = *a;
        a->inRun = 1;
        uint16_t unknown[4];
        memcpy(unknown, d->box, sizeof unknown);
        for (int k = 0; k < 2 && d->alphaKnown; k++) {
            unknown[k] = d->alphaStain[k] > d->box[k] ? d->alphaStain[k] : d->box[k];
            unknown[k + 2] = d->alphaStain[k + 2] < d->box[k + 2] ? d->alphaStain[k + 2] : d->box[k + 2];
        }
        read_alpha(beforeRun, unknown);
    }
    read_alpha(a, d->box);
}

/* drop_unseen for a list of sprites, each of one colour. */
static void drop_unseen_sprites(Draw *d, int byAlpha, int byColour)
{
    const ImVertex *v = d->vertices;
    uint16_t *seen = NULL;
    uint32_t count = 0;
    for (uint32_t at = 0; at < d->indexCount; at += GXM_SPRITE_INDICES) {
        const float *c = v[d->indices[at]].col;
        if ((byAlpha && c[3] == 0.0f) || (byColour && c[0] == 0.0f && c[1] == 0.0f && c[2] == 0.0f)) {
            if (seen != NULL) continue;
            seen = frame_alloc(d->indexCount * sizeof *seen);
            memcpy(seen, d->indices, at * sizeof *seen);
            count = at;
        } else if (seen != NULL) {
            memcpy(seen + count, d->indices + at, GXM_SPRITE_INDICES * sizeof *seen);
            count += GXM_SPRITE_INDICES;
        }
    }
    d->seen = seen;
    d->seenCount = count;
}

/* Leaves out (Draw.seen) the triangles of an Im triangle list that write only an alpha, when no later draw reads its alpha and it writes no
 * depth: under a blend weighing the source by As ((Cs - Cd) * As + Cd, Cs * As + Cd, Cd - Cs * As), a triangle whose three vertices have
 * alpha 0 has As 0 at every fragment, whatever the texel; under Cs * As + Cd, Cd - Cs * As, Cs + Cd and Cd - Cs, one whose three vertices
 * have colour 0 has Cs 0 (with fog off: fog moves Cs toward the fog colour). The title's and the menu's fades draw such triangles over the
 * whole screen. A strip or a fan is left out only whole: the High Priestess' fight adds a light over the screen as 56 strips of two
 * triangles, 30 of them black. So is a mesh, by its alpha: a late fight's spell keeps a faded-out mesh of 56 triangles over the screen, and a
 * party member behind the camera a faded-out shadow, whose stencil seed shaded every pixel of it. */
static void drop_unseen(Draw *d)
{
    if (d->kind == CLEAR || d->depthWrite || (d->date && d->kind != MESH) || d->clip != CLIP_NONE) return;
    const int byAlpha = d->blend == 1 || d->blend == 2 || d->blend == 4;
    if (d->kind == MESH) {
        if (byAlpha && d->noAlpha) leave_out(d);
        return;
    }
    const int byColour = (d->blend == 2 || d->blend == 3 || d->blend == 4 || d->blend == 9) && !d->fog;
    if (!byAlpha && !byColour) return;
    const ImVertex *v = d->vertices;
    if (d->primitive == SCE_GXM_PRIMITIVE_TRIANGLE_STRIP || d->primitive == SCE_GXM_PRIMITIVE_TRIANGLE_FAN) {
        int noAlpha = 1, noColour = 1;
        for (uint32_t k = 0; k < d->indexCount && (noAlpha || noColour); k++) {
            const float *c = v[d->indices[k]].col;
            noAlpha &= c[3] == 0.0f;
            noColour &= c[0] == 0.0f && c[1] == 0.0f && c[2] == 0.0f;
        }
        if ((byAlpha && noAlpha) || (byColour && noColour)) leave_out(d);
        return;
    }
    if (d->primitive != SCE_GXM_PRIMITIVE_TRIANGLES) return;
    if (d->sprites) {
        drop_unseen_sprites(d, byAlpha, byColour);
        return;
    }
    uint16_t *seen = frame_alloc(d->indexCount * sizeof *seen);
    uint32_t count = 0;
    for (uint32_t t = 0; t + 3u <= d->indexCount; t += 3u) {
        const float *c[3] = {v[d->indices[t]].col, v[d->indices[t + 1]].col, v[d->indices[t + 2]].col};
        const int noAlpha = c[0][3] == 0.0f && c[1][3] == 0.0f && c[2][3] == 0.0f;
        int noColour = 1;
        for (int k = 0; k < 3; k++) noColour &= c[k][0] == 0.0f && c[k][1] == 0.0f && c[k][2] == 0.0f;
        if ((byAlpha && noAlpha) || (byColour && noColour)) continue;
        memcpy(seen + count, d->indices + t, 3 * sizeof *seen);
        count += 3;
    }
    if (count == d->indexCount - d->indexCount % 3u) return;
    d->seen = seen;
    d->seenCount = count;
}

/* Drops each depth write no test can see, so a two-pass test with FB_ONLY needs one pass (alphatest.h, "cannot matter"), and the cuts
 * that need no depth write (alpha_reads) reach the draw. No depth outlives its scene, so each pass is walked back from the frame's end.
 * A draw that tests depth, writes it, and is flat at depth z has passed only where the depth before it was z or farther. A later test
 * of a fragment at z or nearer passes against either depth, and so does the draw's own failing half and its later triangles. So the
 * write is dead when no draw after it, up to the next depth clear, tests a fragment farther than z on its pixels. A clear's is when none
 * tests depth at all: the full-screen flash and glare lie between two of them. An Im2D draw's pixels are
 * its vertices' box, two pixels of slack against another's. Meshes and Im3D draws count as testing everywhere at any depth, and so does,
 * at its own depth, an Im2D draw past the DEPTH_READS a frame keeps: sheet-914 draws the menu's 93 sprites in front of 12 names beside them. An Im2D draw that is not flat counts DEPTH_SLACK farther, above the interpolation's rounding and below the
 * GS's Z step of 2 * 0.999 / 65535. */
#define DEPTH_SLACK 1e-5f
#define DEPTH_READS 32
#define BOX_SLACK (4.0f / 448.0f)

typedef struct {
    float lo[2], hi[2]; /* clip space, w 1 */
    float farthest;     /* the farthest depth it tests there */
    uint8_t pass;
} DepthRead;

static void depth_reads(void)
{
    static DepthRead reads[DEPTH_READS];
    unsigned readCount = 0;
    float farthestRead[MAX_PASSES]; /* by the draws testing everywhere */
    for (unsigned p = 0; p < MAX_PASSES; p++) farthestRead[p] = -INFINITY;
    for (unsigned i = sDrawCount; i-- > 0;) {
        Draw *d = &sDraws[i];
        if (d->pass >= MAX_PASSES) continue;
        float *read = &farthestRead[d->pass];
        if (d->kind == CLEAR) {
            if (!d->depthWrite) continue;
            unsigned kept = 0;
            for (unsigned k = 0; k < readCount; k++)
                if (reads[k].pass != d->pass) reads[kept++] = reads[k];
            if (*read == -INFINITY && kept == readCount) d->depthWrite = 0;
            *read = -INFINITY;
            readCount = kept;
            continue;
        }
        if (!d->depthTest && !d->date) continue;
        if (d->kind != IM2D) {
            *read = INFINITY;
            continue;
        }
        const ImVertex *v = d->vertices;
        DepthRead own = {{v[0].pos[0], v[0].pos[1]}, {v[0].pos[0], v[0].pos[1]}, v[0].pos[2], d->pass};
        float nearZ = own.farthest;
        for (uint32_t k = 1; k < d->vertexBytes / sizeof *v; k++) {
            for (int a = 0; a < 2; a++) {
                own.lo[a] = gxm_minf(own.lo[a], v[k].pos[a]);
                own.hi[a] = gxm_maxf(own.hi[a], v[k].pos[a]);
            }
            nearZ = gxm_minf(nearZ, v[k].pos[2]);
            own.farthest = gxm_maxf(own.farthest, v[k].pos[2]);
        }
        const int flat = nearZ == own.farthest;
        int dead = d->depthTest && d->depthWrite && !d->date && flat && *read <= nearZ;
        for (unsigned k = 0; k < readCount && dead; k++) {
            const DepthRead *r = &reads[k];
            dead = r->farthest <= nearZ || r->pass != d->pass || own.hi[0] + BOX_SLACK <= r->lo[0] || r->hi[0] + BOX_SLACK <= own.lo[0] ||
                   own.hi[1] + BOX_SLACK <= r->lo[1] || r->hi[1] + BOX_SLACK <= own.lo[1];
        }
        if (dead) {
            d->depthWrite = 0;
            if (d->testMode == ALPHA_TEST_TWO_PASS && !d->failRgbOnly) {
                d->testMode = ALPHA_TEST_OFF;
                d->onePass = ONE_PASS_CANNOT_MATTER;
            }
        }
        if (!flat) own.farthest += DEPTH_SLACK;
        if (own.farthest <= *read) continue;
        if (readCount < DEPTH_READS) reads[readCount++] = own;
        else *read = own.farthest;
    }
}

static uint8_t sDepthGeometry[MAX_ASSETS]; /* a draw of the geometry writes depth (find_depth_geometries) */

static void find_depth_geometries(void)
{
    memset(sDepthGeometry, 0, sizeof sDepthGeometry);
    for (unsigned i = 0; i < sDrawCount; i++)
        if (sDraws[i].kind == MESH && sDraws[i].depthWrite) sDepthGeometry[sDraws[i].geometry] = 1;
}

/* Another draw of the mesh's geometry writes depth: this one then passes its test by equal depths, which a cut one's could miss. */
static int geometry_writes_depth(const Draw *d) { return sDepthGeometry[d->geometry]; }

/* The shape of the raster's rays over uv, made when first asked for; NULL when the raster has RAY_SHAPES others. */
static const GxmRayShape *ray_shape(int slot, const GxmSupportBand *uv, int fades)
{
    if (sRayShapes[slot] == NULL) sRayShapes[slot] = calloc(1, sizeof *sRayShapes[slot]);
    RayShapes *s = sRayShapes[slot];
    for (int k = 0; k < s->count; k++)
        if (s->shape[k].fades == fades && memcmp(&s->shape[k].uv, uv, sizeof *uv) == 0) return &s->shape[k];
    if (s->count == RAY_SHAPES) return NULL;
    const SceGxmTexture *t = &sTexture[slot];
    gxm_ray_shape(alpha_plane(slot), (int)sceGxmTextureGetWidth(t), (int)sceGxmTextureGetHeight(t), uv, fades, &s->shape[s->count]);
    return &s->shape[s->count++];
}

static void geometry_to_clip(const Draw *d, float clip[4][4])
{
    for (int row = 0; row < 4; row++) {
        const float *c = d->u + row * 4, *m = d->bones;
        for (int k = 0; k < 4; k++) clip[row][k] = c[0] * m[k] + c[1] * m[4 + k] + c[2] * m[8 + k] + (k == 3 ? c[3] : 0.0f);
    }
}

/* A mesh to be drawn straight across the screen: its vertices in clip space, in front of the near plane. */
typedef struct {
    ImVertex *vertex;
    uint16_t *index;
    uint32_t vertices, indices; /* 0: drawn as it is */
} BentMesh;

/* The bucket's triangles over vertices of their own, each made once, into made; those the original cuts (p4viewcut.h) are taken as what
 * is left of them. `first`: no triangle before it bends. Leaves made empty when none does. */
static void bend_mesh(const Draw *d, const uint16_t *index, uint32_t corners, uint32_t first, const float clip[4][4], BentMesh *made)
{
    static uint16_t place[65536]; /* of a geometry's vertex among the mesh's own */
    const uint16_t unmade = 0xffffu;
    const Geometry *g = &sGeometry[d->geometry];
    const P4PktGeometry *h = g->head;
    uint16_t which[GXM_GOURAUD_TRIANGLES * 3], *order = frame_alloc(corners * sizeof *order);
    uint32_t count = 0;
    for (uint32_t k = 0; k < corners; k++) place[index[k]] = unmade;
    for (uint32_t k = 0; k < corners; k++) {
        uint16_t *at = &place[index[k]];
        if (*at == unmade) {
            which[count] = index[k];
            *at = (uint16_t)count++;
        }
        order[k] = *at;
    }
    const float plain = h->prelitBytes == 0 && !geometry_lit(h) ? 1.0f : 0.0f;
    GxmGouraudMesh mesh = {g->positions, h->normalBytes != 0 ? g->normals : NULL, h->uvBytes != 0 ? g->uv : NULL, h->prelitBytes != 0 ? g->prelit : NULL,
                           d->bones, d->u, {{0}}, {plain, plain, plain, 1.0f}};
    memcpy(mesh.clip, clip, sizeof mesh.clip);
    ImVertex *v = frame_alloc(count * sizeof *v);
    float bend = 0.0f;
    const int front = gxm_gouraud_corners(&mesh, which, count, v);
    const unsigned planes = p4_view_cut(d->sphere, d->u);
    uint8_t outside[GXM_GOURAUD_TRIANGLES * 3]; /* the planes each vertex is outside of */
    unsigned crossed = 0;
    if (!front || planes != P4_VIEW_NEAR_BIT)
        for (uint32_t k = 0; k < count; k++) crossed |= outside[k] = (uint8_t)gxm_gouraud_outside(&v[k], planes);
    if (crossed == 0) {
        for (uint32_t k = first * 3u; k < corners && bend <= GXM_GOURAUD_BEND_MOST; k += 3u) /* one triangle is enough */
            bend = gxm_gouraud_bend(&v[order[k]], &v[order[k + 1u]], &v[order[k + 2u]]);
        if (bend > GXM_GOURAUD_BEND_MOST) *made = (BentMesh){v, order, count, corners};
        return;
    }
    uint32_t most = 0;
    for (uint32_t k = 0; k < corners; k += 3u) most += (uint32_t)gxm_gouraud_most(outside[order[k]] | outside[order[k + 1u]] | outside[order[k + 2u]]);
    ImVertex *out = frame_alloc(most * sizeof *out);
    uint16_t *fan = frame_alloc((most - corners / 3u * 2u) * 3u * sizeof *fan);
    uint32_t kept = 0, indices = 0;
    for (uint32_t k = 0; k < corners; k += 3u) {
        const uint8_t a = outside[order[k]], b = outside[order[k + 1u]], c = outside[order[k + 2u]];
        if ((a & b & c) != 0) continue;
        const int left = gxm_gouraud_cut(&v[order[k]], &v[order[k + 1u]], &v[order[k + 2u]], a | b | c, out + kept);
        for (int n = 2; n < left; n++) {
            const uint32_t i[3] = {kept, kept + (uint32_t)n - 1u, kept + (uint32_t)n};
            if (k >= first * 3u && bend <= GXM_GOURAUD_BEND_MOST) bend = gxm_gouraud_bend(&out[i[0]], &out[i[1]], &out[i[2]]);
            for (int m = 0; m < 3; m++) fan[indices++] = (uint16_t)i[m];
        }
        kept += (uint32_t)left;
    }
    if (bend > GXM_GOURAUD_BEND_MOST) *made = (BentMesh){out, fan, kept, indices};
}

/* The triangles of a mesh whose colour in perspective parts from the GS's by more than GXM_GOURAUD_BEND_MOST levels, in clip space and cut
 * where the original cuts it; none for a mesh to be drawn as it is. Only a rigid, unfogged one that writes no depth, blended by its
 * colour: another pass must not meet its depth again, as the CPU's may differ from the mesh program's in the last bit. The bucket's range of
 * colour, its box and then its triangles' depths (gxm_gouraud_may_bend) settle nearly every mesh that does not bend before a vertex is
 * lit. */
static BentMesh bent_corners(const Draw *d)
{
    BentMesh made = {NULL, NULL, 0, 0};
    const uint32_t triangles = d->indexCount / 3u;
    const float *u = d->u;
    if (d->blend == 0 || d->depthWrite || d->date || d->fog || d->dual || d->weights != 0 || u[58] > 0.0f || u[59] > 0.0f || d->fix != 1.0f ||
        d->mask == SCE_GXM_COLOR_MASK_A || d->heapIndices || triangles > GXM_GOURAUD_TRIANGLES)
        return made;
    /* A channel's own factor: a faint mesh's alpha parts by little, however far its bytes do. */
    const int lit = u[19] > 0.5f;
    const uint8_t *recorded = sMeshBuckets[d->geometry][d->bucket].colourRange;
    float bright[2] = {0.0f, 0.0f}; /* the most of each light a vertex takes: its direction's length in the mesh's own space, where normals are units */
    for (int l = 0; l < 2 && lit; l++) {
        float square = 0.0f;
        for (int i = 0; i < 3; i++) {
            const float own = u[20 + l * 8] * d->bones[i] + u[21 + l * 8] * d->bones[4 + i] + u[22 + l * 8] * d->bones[8 + i];
            square += own * own;
        }
        bright[l] = sqrtf(square);
    }
    GxmGouraudReach reach;
    float range = 0.0f;
    for (int c = 0; c < 4; c++) {
        const float factor = u[36 + c];
        reach.scale[c] = factor;
        reach.step[c] = c < 3 && lit ? factor * (fabsf(u[24 + c]) * bright[0] + fabsf(u[32 + c]) * bright[1]) : 0.0f;
        const float widest = (float)recorded[c] * reach.scale[c] / 255.0f + reach.step[c];
        range = gxm_maxf(range, lit ? widest : gxm_minf(widest, factor));
    }
    if (range * 255.0f <= GXM_GOURAUD_BEND_MOST) return made;
    const float *box = sMeshBucketBox[d->geometry][d->bucket];
    float toward[16];
    for (int k = 0; k < 16; k++) toward[k] = -u[k];
    const float nearest = -gxm_box_farthest(box, box + 3, d->bones, toward), farthest = gxm_box_farthest(box, box + 3, d->bones, u);
    if (nearest > 0.0f && range * 255.0f * gxm_gouraud_share(nearest, farthest) <= GXM_GOURAUD_BEND_MOST) return made;
    if (geometry_writes_depth(d)) return made;

    const Geometry *g = &sGeometry[d->geometry];
    uint16_t index[GXM_GOURAUD_TRIANGLES * 3];
    memcpy(index, d->indices, triangles * 3u * sizeof *index);
    float clip[4][4];
    geometry_to_clip(d, clip);
    const float front[4] = {clip[2][0] + clip[3][0], clip[2][1] + clip[3][1], clip[2][2] + clip[3][2], clip[2][3] + clip[3][3]};
    const int may = gxm_gouraud_may_bend(index, triangles, g->positions, clip[3], front, range, g->head->prelitBytes != 0 ? g->prelit : NULL, &reach);
    if (may != 0) bend_mesh(d, index, triangles * 3u, (uint32_t)may - 1u, clip, &made);
    return made;
}

/* The mesh's triangles, split until each can be drawn in perspective (gxm_gouraud_split); no indices when that takes too many. */
static BentMesh split_bent(const BentMesh *mesh)
{
    BentMesh split = {0};
    float bend = 0.0f;
    for (uint32_t k = 0; k + 2u < mesh->indices; k += 3u) {
        const ImVertex *a = &mesh->vertex[mesh->index[k]], *b = &mesh->vertex[mesh->index[k + 1u]], *c = &mesh->vertex[mesh->index[k + 2u]];
        const float near = gxm_minf(a->pos[3], gxm_minf(b->pos[3], c->pos[3])), far = gxm_maxf(a->pos[3], gxm_maxf(b->pos[3], c->pos[3]));
        if (far > near * GXM_GOURAUD_SPLIT_RATIO) return split;
        bend = gxm_maxf(bend, gxm_gouraud_bend(a, b, c));
    }
    if (bend <= GXM_GOURAUD_BEND_MOST) return *mesh;
    ImVertex *out = frame_alloc(GXM_GOURAUD_SPLIT_CORNERS * sizeof *out);
    uint32_t count = 0;
    for (uint32_t k = 0; k + 2u < mesh->indices; k += 3u) {
        const uint16_t *i = mesh->index + k;
        if (!gxm_gouraud_split(&mesh->vertex[i[0]], &mesh->vertex[i[1]], &mesh->vertex[i[2]], GXM_GOURAUD_SPLIT_DEPTH, out, &count, GXM_GOURAUD_SPLIT_CORNERS)) return split;
    }
    split = (BentMesh){out, frame_alloc(count * sizeof *split.index), count, count};
    for (uint32_t k = 0; k < count; k++) split.index[k] = (uint16_t)k;
    return split;
}

/* Draws the mesh from corners already in clip space and in front of the eye, its colour straight across the screen (gouraud.h). */
static void draw_projected(Draw *d, const BentMesh *mesh)
{
    const BentMesh split = textured(&d->texture) ? split_bent(mesh) : (BentMesh){0};
    d->projected = split.indices == 0;
    if (!d->projected) mesh = &split;
    else if (textured(&d->texture)) gxm_gouraud_share_w(mesh->vertex, mesh->vertices);
    else for (uint32_t k = 0; k < mesh->vertices; k++) gxm_gouraud_project(&mesh->vertex[k]);
    d->vertices = mesh->vertex;
    d->indices = mesh->index;
    d->vertexBytes = mesh->vertices * (uint32_t)sizeof *mesh->vertex;
    d->indexCount = mesh->indices;
    d->rays = 1;
}

/* A ray's vertex at (s, t) of its quad, its colour `far` of the way from the near end's to the far end's. */
static ImVertex ray_corner(const GxmRayShape *shape, const float place[3][4], const float shade[2][4], float s, float t, float far)
{
    ImVertex v = {.uv = {shape->uv.u0 + s * (shape->uv.u1 - shape->uv.u0), shape->uv.v0 + t * (shape->uv.v1 - shape->uv.v0)}, .fog = 1.0f};
    for (int c = 0; c < 4; c++) {
        v.pos[c] = place[0][c] + s * place[1][c] + t * place[2][c];
        v.col[c] = shade[0][c] + far * shade[1][c];
    }
    return v;
}

/* Cuts a mesh of light rays to what shows of them (raycut.h): where the GS's fragment alpha is 0 a draw blended by As changes nothing (see
 * cut_to_cells). The late fights' spells are fans of rays, quads up to four deep whose texture is half empty: 5.8 of blocks-5080's 30.7 ms
 * by gpu-model.py. Only an unlit, unfogged, unculled, rigid mesh with no test and no depth write, its UV as recorded and its alpha read by no
 * later draw, all of it quads gxm_ray_quad takes, those that show with no side in common, each with a shape worth its corners; any other stays whole. The rays
 * move every frame, so their vertices are made anew, seen through the camera here, for the Im program. The rays of a `bent` mesh (bent_corners)
 * are cut along their diagonal too, for the GS's colour at each corner; one with a ray the original cuts stays whole. */
static void cut_rays(Draw *d, int bent)
{
    static const float asRecorded[6] = {1, 0, 0, 1, 0, 0};
    const uint32_t triangles = d->indexCount / 3u;
    const int slot = asset_slot(d->cutTexture);
    if ((d->blend != 1 && d->blend != 2 && d->blend != 4) || d->testMode != ALPHA_TEST_OFF || d->depthWrite || d->date || d->fog ||
        d->cull != SCE_GXM_CULL_NONE || d->weights != 0 || d->u[19] > 0.5f || d->u[58] > 0.0f || d->u[59] > 0.0f || d->heapIndices ||
        d->textureOpaque || triangles < 2 || triangles % 2 != 0 || triangles > GXM_RAY_TRIANGLES ||
        memcmp(d->u + 52, asRecorded, sizeof asRecorded) != 0 || slot < 0 || sAlphaFacts[slot] == ALPHA_FACTS_NONE ||
        !same_texels(&d->texture, &sTexture[slot]))
        return;
    const Geometry *g = &sGeometry[d->geometry];
    if (g->head->uvBytes == 0 || g->head->prelitBytes == 0 || geometry_writes_depth(d)) return;

    const float (*position)[3] = (const float (*)[3])g->positions, (*uv)[2] = (const float (*)[2])g->uv;
    const uint8_t (*colour)[4] = (const uint8_t (*)[4])g->prelit;
    const int textureHeight = (int)sceGxmTextureGetHeight(&d->texture);
    uint16_t index[GXM_RAY_TRIANGLES * 3];
    memcpy(index, d->indices, triangles * 3u * sizeof *index);
    struct { const GxmRayShape *shape; uint16_t corner[3]; uint8_t rising; } ray[GXM_RAY_TRIANGLES / 2];
    static GxmRaySides sides;
    memset(&sides, 0, sizeof sides);
    unsigned rays = 0;
    uint32_t vertexCount = 0, indexCount = 0;
    for (uint32_t t = 0; t < triangles; t += 2) {
        const uint16_t *a = index + t * 3u;
        uint16_t corner[4];
        GxmSupportBand rect;
        if (!gxm_ray_quad(a, a + 3, position, uv, colour, textureHeight, corner, &rect)) return;
        const int next = gxm_ray_next(&sides, position, colour, corner);
        if (next == GXM_RAY_JOINED) return;
        if (next == GXM_RAY_UNLIT) continue;
        const int fades = colour[corner[0]][3] == 0;
        const GxmRayShape *shape = ray_shape(slot, &rect, fades);
        if (shape == NULL || shape->share > GXM_RAY_MAX_SHARE) return;
        ray[rays].shape = shape;
        ray[rays].rising = (a[3] == corner[0] || a[4] == corner[0] || a[5] == corner[0]) && (a[0] == corner[0] || a[1] == corner[0] || a[2] == corner[0]);
        memcpy(ray[rays++].corner, corner, sizeof ray->corner);
        vertexCount += (uint32_t)shape->points;
        indexCount += (uint32_t)shape->indices;
    }
    if (indexCount == 0) {
        d->seen = d->indices;
        d->seenCount = 0;
        return;
    }

    float clip[4][4];
    geometry_to_clip(d, clip);
    const unsigned planes = bent ? p4_view_cut(d->sphere, d->u) : 0u;
    for (int plane = 0; planes >> plane != 0; plane++) {
        if ((planes >> plane & 1u) == 0) continue;
        float by[4];
        p4_view_plane(clip[0], &kP4ViewPlane[plane], kP4ViewPlane[plane].reach, by);
        for (unsigned n = 0; n < rays; n++) {
            float within[3]; /* the fourth corner's is the second's and third's less the first's */
            for (int k = 0; k < 3; k++) {
                const float *p = position[ray[n].corner[k]];
                within[k] = by[0] * p[0] + by[1] * p[1] + by[2] * p[2] + by[3];
            }
            if (!(within[0] > 0.0f && within[1] > 0.0f && within[2] > 0.0f && within[1] + within[2] > within[0])) return;
        }
    }
    if (bent) vertexCount = indexCount / 3u * GXM_GOURAUD_RAY_CORNERS;
    ImVertex *vertex = frame_alloc(vertexCount * sizeof *vertex), *const first = vertex;
    uint16_t *order = bent ? NULL : frame_alloc(indexCount * sizeof *order);
    d->vertices = vertex;
    d->indices = order;
    d->vertexBytes = vertexCount * (uint32_t)sizeof *vertex;
    d->indexCount = indexCount;
    d->rays = 1;
    uint32_t base = 0;
    for (unsigned n = 0; n < rays; n++) {
        const GxmRayShape *shape = ray[n].shape;
        const float *p = position[ray[n].corner[0]], *across = position[ray[n].corner[1]], *along = position[ray[n].corner[2]];
        const uint8_t *near = colour[ray[n].corner[0]], *far = colour[ray[n].corner[2]];
        float place[3][4], shade[2][4]; /* at (u0, v0), then the way to u1 and to v1; the colour goes along v alone */
        for (int row = 0; row < 4; row++) {
            const float *c = clip[row];
            place[0][row] = c[0] * p[0] + c[1] * p[1] + c[2] * p[2] + c[3];
            place[1][row] = c[0] * (across[0] - p[0]) + c[1] * (across[1] - p[1]) + c[2] * (across[2] - p[2]);
            place[2][row] = c[0] * (along[0] - p[0]) + c[1] * (along[1] - p[1]) + c[2] * (along[2] - p[2]);
        }
        for (int c = 0; c < 4; c++) {
            shade[0][c] = (float)near[c] * (1.0f / 255.0f) * d->u[36 + c];
            shade[1][c] = (float)(far[c] - near[c]) * (1.0f / 255.0f) * d->u[36 + c];
        }
        if (bent) {
            const float w[4] = {place[0][3], place[0][3] + place[1][3], place[0][3] + place[2][3], place[0][3] + place[1][3] + place[2][3]};
            for (int k = 0; k < shape->indices; k += 3) {
                float at[GXM_GOURAUD_RAY_CORNERS][2];
                const int corners = gxm_gouraud_ray_cut(shape->at[shape->index[k]], shape->at[shape->index[k + 1]], shape->at[shape->index[k + 2]],
                                                        ray[n].rising, at);
                for (int c = 0; c < corners; c++)
                    *vertex++ = ray_corner(shape, place, shade, at[c][0], at[c][1], gxm_gouraud_ray_far(w, ray[n].rising, at[c][0], at[c][1]));
            }
            continue;
        }
        for (int k = 0; k < shape->points; k++) *vertex++ = ray_corner(shape, place, shade, shape->at[k][0], shape->at[k][1], shape->at[k][1]);
        for (int k = 0; k < shape->indices; k++) *order++ = (uint16_t)(base + shape->index[k]);
        base += (uint32_t)shape->points;
    }
    if (bent) {
        const uint32_t made = (uint32_t)(vertex - first);
        const BentMesh mesh = {first, frame_alloc(made * sizeof *mesh.index), made, made};
        for (uint32_t k = 0; k < made; k++) mesh.index[k] = (uint16_t)k;
        draw_projected(d, &mesh);
    }
}

/* Outside mapBox every fragment has the edge texel's alpha, 0: it leaves the colour as it is. */
static void map_box(Draw *d)
{
    unsigned width, height;
    target_size(d->pass, &width, &height);
    d->mapBox[0] = (uint16_t)width;
    d->mapBox[1] = (uint16_t)height;
    d->mapBox[2] = d->mapBox[3] = 0;
    const ImVertex *v = d->vertices;
    for (uint32_t i = 0; i + 2 < d->indexCount; i += 3) {
        GxmMapPoint corner[3];
        for (int k = 0; k < 3; k++) {
            memcpy(corner[k].pos, v[d->indices[i + k]].pos, sizeof corner[k].pos);
            memcpy(corner[k].uv, v[d->indices[i + k]].uv, sizeof corner[k].uv);
        }
        gxm_map_box(corner, width, height, d->mapBox);
    }
}

/* What a frame of the game may do for quads new to it, in textures scanned or shapes found: each some 100,000 instructions for a 128 by 128
 * texture by estimate. A quad draws whole until its turn. */
#define QUAD_STEPS 1u
static uint32_t sQuadSteps; /* left to this frame */

static Quad *quad_of(const Draw *d)
{
    if (sQuads[d->geometry] != NULL) return sQuads[d->geometry];
    Quad *q = sQuads[d->geometry] = calloc(1, sizeof *q);
    const Geometry *g = &sGeometry[d->geometry];
    const P4PktGeometry *h = g->head;
    if (h->triangleCount != 2 || h->uvBytes == 0) return q;
    const float (*position)[3] = (const float (*)[3])g->positions, (*uv)[2] = (const float (*)[2])g->uv;
    uint16_t index[6], corner[4];
    memcpy(index, d->indices, sizeof index);
    /* any height: the bands below hold the texture's wrap from row to row */
    if (!gxm_ray_quad(index, index + 3, position, uv, NULL, 0, corner, &q->uv)) return q;
    for (int k = 1; k < 4; k++) {
        if (h->prelitBytes != 0 && memcmp(g->prelit + 4 * corner[k], g->prelit + 4 * corner[0], 4) != 0) return q;
        if (h->normalBytes != 0 && memcmp(g->normals + 3 * corner[k], g->normals + 3 * corner[0], 3 * sizeof(float)) != 0) return q;
    }
    for (int c = 0; c < 3; c++) {
        q->at[c] = position[corner[0]][c];
        q->across[c] = position[corner[1]][c] - q->at[c];
        q->along[c] = position[corner[2]][c] - q->at[c];
    }
    q->corner = corner[0];
    q->turned = gxm_support_cross(uv[index[0]], uv[index[1]], uv[index[2]]) < 0.0f;
    q->flat = 1;
    return q;
}

/* The shape of the raster's texels over uv; NULL until a frame has the time to find it, and when the raster has none or QUAD_SHAPES others. */
static const GxmQuadShape *quad_shape(int slot, const GxmSupportBand *uv, int *later)
{
    if (sQuadShapes[slot] == NULL) sQuadShapes[slot] = calloc(1, sizeof *sQuadShapes[slot]);
    QuadShapes *s = sQuadShapes[slot];
    for (int k = 0; k < s->count; k++)
        if (memcmp(&s->shape[k].uv, uv, sizeof *uv) == 0) return &s->shape[k];
    if (s->count == QUAD_SHAPES) return NULL;
    *later = 1;
    if (sAlphaFacts[slot] == ALPHA_FACTS_UNBUILT) {
        if (sQuadSteps == 0) return NULL;
        sQuadSteps--;
        alpha_facts(slot);
    }
    if (sBandCount[slot] != 0 && sQuadSteps == 0) return NULL;
    *later = 0;
    if (sBandCount[slot] == 0) return NULL;
    sQuadSteps--;
    gxm_quad_shape(sBands[slot].band, sBandCount[slot], uv, &s->shape[s->count]);
    return &s->shape[s->count++];
}

/* The quad's vertices and indices through the shape, for the mesh program. */
static void make_quad_cut(Quad *q, int geometry, uint32_t texture, const GxmQuadShape *shape)
{
    const int n = q->cuts++;
    q->cut[n].texture = texture;
    if (shape == NULL || shape->share > GXM_QUAD_MAX_SHARE) return;
    q->cut[n].share = shape->share;
    q->cut[n].points = shape->points;
    q->cut[n].indexCount = shape->indices;
    if (shape->indices == 0) return;
    MeshVertex *v = pool_alloc(&sVertexPool, (size_t)shape->points * sizeof *v);
    uint16_t *index = v != NULL ? index_span((uint32_t)shape->indices) : NULL;
    if (index == NULL) {
        if (v != NULL) pool_free(&sVertexPool, v);
        return;
    }
    MeshVertex own = sMeshVertices[geometry][q->corner];
    for (int k = 0; k < shape->points; k++) {
        const float s = shape->at[k][0], t = shape->at[k][1];
        for (int c = 0; c < 3; c++) own.pos[c] = q->at[c] + s * q->across[c] + t * q->along[c];
        own.uv[0] = q->uv.u0 + s * (q->uv.u1 - q->uv.u0);
        own.uv[1] = q->uv.v0 + t * (q->uv.v1 - q->uv.v0);
        v[k] = own;
    }
    for (int k = 0; k < shape->indices; k += 3) {
        index[k] = shape->index[k];
        index[k + 1] = shape->index[k + 1 + q->turned];
        index[k + 2] = shape->index[k + 2 - q->turned];
    }
    q->cut[n].vertices = v;
    q->cut[n].indices = index;
}

/* Cuts a mesh of one quad to its texture's texels with any alpha (quadcut.h): elsewhere a draw blended by As changes nothing (see
 * cut_to_cells). Frolic covers the screen some 26 deep in petals two thirds empty and glints nearly all empty: 22 of its 38 ms by
 * gpu-model.py. Only a rigid quad of one colour and one normal, so that the cut one's vertices carry what the whole one's would interpolate,
 * its UV as recorded, with no test and no depth write, and its alpha read by no later draw. */
static void cut_quad(Draw *d)
{
    static const float asRecorded[6] = {1, 0, 0, 1, 0, 0};
    if (d->indexCount != 6 || (d->blend != 1 && d->blend != 2 && d->blend != 4) || d->testMode != ALPHA_TEST_OFF || d->depthWrite || d->date || d->dual ||
        d->weights != 0 || d->u[58] > 0.0f || d->u[59] > 0.0f || d->heapIndices || d->textureOpaque || memcmp(d->u + 52, asRecorded, sizeof asRecorded) != 0)
        return;
    const int slot = asset_slot(d->cutTexture);
    if (slot < 0 || sAlphaFacts[slot] == ALPHA_FACTS_NONE || !same_texels(&d->texture, &sTexture[slot]) ||
        (d->depthTest && geometry_writes_depth(d)))
        return;
    Quad *q = quad_of(d);
    if (!q->flat) return;
    int n = 0;
    while (n < q->cuts && q->cut[n].texture != d->cutTexture) n++;
    if (n == QUAD_CUTS) return;
    if (n == q->cuts) {
        int later = 0;
        const GxmQuadShape *shape = quad_shape(slot, &q->uv, &later);
        if (later) return;
        make_quad_cut(q, d->geometry, d->cutTexture, shape);
    }
    if (q->cut[n].vertices == NULL) return;
    float clip[4][4];
    geometry_to_clip(d, clip);
    const float anywhere[2] = {0.0f, INFINITY}, *fogged = &d->u[40];
    unsigned width, height;
    target_size(d->pass, &width, &height);
    if (!gxm_quad_worth(clip, q->at, q->across, q->along, d->fog ? fogged : anywhere, (float)width, (float)height, q->cut[n].share, q->cut[n].points)) return;
    d->vertices = q->cut[n].vertices;
    d->indices = q->cut[n].indices;
    d->indexCount = (uint32_t)q->cut[n].indexCount;
    d->quadCut = 1;
}

/* The pixels the shader leaves the seed that pay for a second draw: 3.7 ns each against 0.06 ms (gpu-model.py). */
#define SEED_PART_PIXELS 16384u

static void run_box(unsigned first, unsigned pass, unsigned skip, uint16_t box[4]);

/* What each DATE run knows of the alpha before it: alphaKnown when every pixel of its box holds alpha 1 but those of alphaStain (gxm_full_after), and
 * they are enough to pay for their own seed draw. The run then reads the stain's pixels alone, which is all the alpha kept for it (alpha_ahead).
 * It walks every draw rather than those draw_pass issues one by one, so a draw joined to another or drawn with the haze counts. A two-texture
 * draw writes its second texture's alpha, which its alphaMin does not bound. */
static void known_alphas(void)
{
    static struct {
        uint16_t full[4], stain[4];
        const Draw *run; /* the first draw of the DATE run going on, or NULL */
    } before[MAX_PASSES];
    unsigned end = sDrawCount;
    while (end > 0 && !sDraws[end - 1].date) end--;
    memset(before, 0, sizeof before);
    for (unsigned i = 0; i < end; i++) {
        Draw *d = &sDraws[i];
        if (d->pass >= MAX_PASSES) continue;
        uint16_t *full = before[d->pass].full, *stain = before[d->pass].stain;
        const Draw *run = d->date ? before[d->pass].run : NULL;
        if (run != NULL) {
            d->alphaKnown = run->alphaKnown;
            memcpy(d->alphaStain, run->alphaStain, sizeof d->alphaStain);
        } else if (d->date) {
            uint16_t box[4], part[4][4], rest[4];
            run_box(i, d->pass, 0, box);
            run = d;
            d->alphaKnown = box[2] > box[0] && box[3] > box[1] && gxm_full_parts(full, stain, box, SEED_PART_PIXELS, part, rest) != 0;
            memcpy(d->alphaStain, stain, sizeof d->alphaStain);
        }
        before[d->pass].run = run;
        if (!(d->mask & SCE_GXM_COLOR_MASK_A)) continue;
        const float least = d->kind == CLEAR || d->dual != DUAL_NONE ? -1.0f : d->alphaMin;
        uint16_t rect[4];
        if (!(least >= 1.0f)) {
            if (full[2] <= full[0]) continue;
            if (!d->date) reach_box(d);
        }
        gxm_full_after(full, stain, least, least >= 1.0f && rect_pixels(d, rect) ? rect : NULL, d->box);
    }
}

/* Walking each pass backwards from its end, where a camera-texture target's alpha is still to be read whole and the frame's is not (the next
 * frame reads its colour alone: FRAME_FORMAT): each draw writing alpha alone that no stamp's layer reads (alphaAlone) learns the pixels where its alpha is read before a rewrite (alphaRead), and is drawn only there; each
 * stamp's layer whether no later draw reads its alpha before a rewrite (alphaRewritten), when a cut layer leaves out its alpha redraw and
 * the pair may be fused (fuse_pairs); an Im draw
 * whose alpha nothing reads leaves out its triangles that write nothing else (drop_unseen); such a mesh of light rays is cut to what shows of them (cut_rays), such a quad to its texture's texels with alpha (cut_quad); and each Im3D draw is cut to its texture's alpha
 * cells (cut_to_cells), and learns whether its alpha is written again after it (restoreAlpha). */
static void alpha_reads(void)
{
    /* A DATE run's draws read what the run's own draws before them wrote, a shadow that shows nothing included, but of the alpha before the run only
     * what is not known (known_alphas): beforeRun is what ahead becomes once the walk has passed the run's first draw. */
    static AlphaAhead ahead[MAX_PASSES], beforeRun[MAX_PASSES];
    find_depth_geometries();
    known_alphas();
    sQuadSteps = sLive ? QUAD_STEPS : UINT32_MAX; /* a capture's one reading takes them all */
    for (unsigned p = 0; p < MAX_PASSES; p++) {
        unsigned width, height;
        target_size(p, &width, &height);
        const uint16_t whole[4] = {0, 0, (uint16_t)width, (uint16_t)height};
        memset(ahead[p].read, 0, sizeof ahead[p].read);
        ahead[p].reads.count = 0;
        if (p > 0) {
            memcpy(ahead[p].read, whole, sizeof whole);
            gxm_reads_add(&ahead[p].reads, whole);
        }
        ahead[p].corners = 0;
        ahead[p].rects.count = 0;
        ahead[p].inRun = 0;
    }
    for (unsigned i = sDrawCount; i-- > 0;) {
        Draw *d = &sDraws[i];
        if (d->pass >= MAX_PASSES) continue;
        AlphaAhead *a = &ahead[d->pass];
        if (a->inRun && !d->date) *a = beforeRun[d->pass];
        if (d->afterStamp) d->alphaRewritten = a->read[2] <= a->read[0] || a->read[3] <= a->read[1];
        const int stamp = i + 1 < sDrawCount && sDraws[i + 1].afterStamp;
        if (writes_alpha_alone(d) && d->clip == CLIP_NONE && !stamp) {
            d->alphaAlone = 1;
            d->alphaReads = a->reads.count;
            d->alphaRead = frame_alloc(a->reads.count * sizeof *d->alphaRead);
            memcpy(d->alphaRead, a->reads.box, a->reads.count * sizeof *d->alphaRead);
        }
        const int unread = a->read[2] <= a->read[0] || a->read[3] <= a->read[1];
        d->alphaUnread = (uint8_t)unread;
        d->map = d->map && unread;
        if (d->map) map_box(d);
        if (unread) drop_unseen(d);
        if (d->kind == MESH && d->seen == NULL) {
            const BentMesh bent = bent_corners(d);
            if (unread) cut_rays(d, bent.indices != 0);
            if (bent.indices != 0 && !d->rays && d->seen == NULL) draw_projected(d, &bent);
            if (unread && !d->rays && d->seen == NULL) cut_quad(d);
        }
        /* Cut once, then kept to its runs that keep a triangle when drop_unseen leaves some out (keep_seen_runs); an Im2D draw only
         * where no later draw reads its alpha (writing it again would cost what the cut saves). */
        const int thinned = d->seen != NULL && d->seenCount != 0;
        if (d->kind == IM3D || (d->kind == IM2D && unread)) {
            unsigned width, height;
            target_size(d->pass, &width, &height);
            cut_to_cells(d, d->cutTexture, (int)width, (int)height, d->kind == IM2D);
        }
        if (thinned && d->cellRuns != 0) keep_seen_runs(d);
        d->restoreAlpha = d->cellRuns != 0 && !unread;
        alpha_ahead(a, &beforeRun[d->pass], d);
    }
}

/* Marks the stamp and layer pairs that can be drawn as one draw (P3GXM_FUSE): the layer writes every channel and no later draw reads its
 * alpha before a rewrite, so what the pair leaves in the alpha is never seen; the stamp's alpha is read by its layer alone; and both draws
 * have the same primitive, the same indices and, at each index, the same position, so each fragment of the fused draw is a fragment of
 * both, interpolated over the same triangle with its vertices in the same order. The stamp writes alpha alone, with no test and no depth
 * write, and the layer has no test, no depth write and the stamp's depth test (clip_to_support), so the fused draw covers the same pixels,
 * cut by the same stencil when the pair is cut. */
static void fuse_pairs(void)
{
    for (unsigned i = 1; i < sDrawCount; i++) {
        Draw *layer = &sDraws[i], *stamp = &sDraws[i - 1];
        if (!layer->afterStamp || !layer->alphaRewritten || layer->mask != SCE_GXM_COLOR_MASK_ALL || stamp->primitive != layer->primitive ||
            stamp->indexCount != layer->indexCount || memcmp(stamp->indices, layer->indices, layer->indexCount * sizeof *layer->indices) != 0)
            continue;
        const ImVertex *a = stamp->vertices, *b = layer->vertices;
        int samePositions = 1;
        for (uint32_t k = 0; k < layer->indexCount && samePositions; k++)
            samePositions = memcmp(a[layer->indices[k]].pos, b[layer->indices[k]].pos, sizeof a->pos) == 0;
        if (!samePositions) continue;
        stamp->fused = FUSED_STAMP;
        layer->fused = FUSED_LAYER;
    }
}

/* 1 when the draw adds one colour, times one alpha or as it is (join_flashes), to every pixel of its target and does nothing else. */
static int one_colour_flash(const Draw *d)
{
    if (d->kind != IM2D || (d->blend != 2 && d->blend != 3) || d->mask != SCE_GXM_COLOR_MASK_ALL || d->testMode != ALPHA_TEST_OFF || d->depthTest ||
        d->depthWrite || d->date || d->fog || d->fix != 1.0f || textured(&d->texture) || d->seen != NULL)
        return 0;
    const ImVertex *v = d->vertices;
    for (uint32_t k = 1; k < d->vertexBytes / sizeof *v; k++)
        if (memcmp(v[k].col, v[0].col, sizeof v->col) != 0) return 0;
    unsigned width, height;
    target_size(d->pass, &width, &height);
    uint16_t box[4];
    return quad_pixels(d, box) && box[0] == 0 && box[1] == 0 && box[2] == width && box[3] == height;
}

/* What a flash adds to each colour, and the alpha it writes. */
static void flash_colour(const Draw *flash, float colour[4])
{
    const float *c = ((const ImVertex *)flash->vertices)->col;
    for (int k = 0; k < 3; k++) colour[k] = flash->blend == 3 ? c[k] : c[k] * c[3];
    colour[3] = c[3];
}

/* The later of two flashes adds both colours: the target clamps the sum either way, and one rounding for two may differ by a level. 0 with
 * no memory left. */
static int join_flash(const Draw *first, Draw *flash)
{
    ImVertex *v = frame_alloc(flash->vertexBytes);
    if (v == NULL) return 0;
    memcpy(v, flash->vertices, flash->vertexBytes);
    float a[4], b[4];
    flash_colour(first, a);
    flash_colour(flash, b);
    for (uint32_t i = 0; i < flash->vertexBytes / sizeof *v; i++)
        for (int k = 0; k < 3; k++) v[i].col[k] = gxm_minf(a[k] + b[k], 1.0f);
    flash->vertices = v;
    flash->blend = 3;
    return 1;
}

/* Joins each flash to the next one of its target when nothing but fused pairs that add (and clears of depth) are drawn between: they add in
 * any order, and none reads the alpha the first flash writes, which the next writes over. */
static void join_flashes(void)
{
    Draw *held = NULL;
    for (unsigned i = 0; i < sDrawCount; i++) {
        Draw *d = &sDraws[i];
        if (d->kind == CLEAR && d->mask == SCE_GXM_COLOR_MASK_NONE) continue;
        if (one_colour_flash(d)) {
            if (held != NULL && held->pass == d->pass && join_flash(held, d)) leave_out(held);
            held = d;
        } else if (!(d->fused == FUSED_STAMP || (d->fused == FUSED_LAYER && d->blend == 7)) || (held != NULL && held->pass != d->pass)) {
            held = NULL;
        }
    }
}

/* Marks each flash that the fused pair just before it can add (kFlashSource): the pair adds a textured layer, untested, over every pixel of
 * its stamp's support when it is cut, so the flash itself is left to draw outside that support alone, or over the whole target, when none
 * of the flash is left. */
static void fold_flashes(void)
{
    join_flashes();
    for (unsigned i = 1; i < sDrawCount; i++) {
        Draw *flash = &sDraws[i];
        const Draw *layer = &sDraws[i - 1];
        if (layer->fused != FUSED_LAYER || layer->blend != 7 || layer->pass != flash->pass || layer->depthTest || layer->fog || layer->fix != 1.0f ||
            !textured(&layer->texture) || !one_colour_flash(flash))
            continue;
        const Draw *stamp = layer - 1;
        unsigned width, height;
        target_size(layer->pass, &width, &height);
        uint16_t box[4];
        if (!quad_pixels(layer, box)) continue;
        if (layer->clip == CLIP_LAYER ? gxm_box_holds(box, stamp->supportPolygon, sizeof *stamp->supportPolygon, stamp->supportCount, (float)width, (float)height)
                                      : box[0] == 0 && box[1] == 0 && box[2] == width && box[3] == height)
            flash->fused = FUSED_FLASH;
    }
}

/* An Im draw on a camera texture: its edge keeps alpha 0 under a DATE draw that wants alpha 0x80 or more, and under vertices of alpha 0. */
static void edge_after(const Draw *d, uint32_t test1)
{
    if (d->date && (test1 & 0x8000u) != 0) return;
    const ImVertex *v = d->vertices;
    for (uint32_t i = 0; i < d->vertexBytes / sizeof *v; i++) {
        if (v[i].col[3] == 0.0f) continue;
        sTargetEdgeClear[sPassSlot[d->pass]] = 0;
        return;
    }
}

/* An untested textured Im2D draw with this blend that nothing cuts, thins or joins to another. */
static int whole_layer(const Draw *d, uint8_t blend)
{
    return d->kind == IM2D && d->blend == blend && d->testMode == ALPHA_TEST_OFF && d->mask == SCE_GXM_COLOR_MASK_ALL && d->clip == CLIP_NONE &&
           !(d->date | d->fused | d->alphaAlone | d->cellRuns | d->restoreAlpha | d->segment | d->depthWrite | d->fog) &&
           d->fix == 1.0f && d->seen == NULL && textured(&d->texture);
}

/* Draw b draws a's triangles again, with a's colours and texture. */
static int draws_again(const Draw *a, const Draw *b)
{
    return a->pass == b->pass && a->primitive == b->primitive && a->depthTest == b->depthTest && a->cull == b->cull && a->indexCount == b->indexCount &&
           a->vertexBytes == b->vertexBytes && memcmp(a->indices, b->indices, a->indexCount * sizeof *a->indices) == 0 &&
           memcmp(a->vertices, b->vertices, a->vertexBytes) == 0 && memcmp(&a->texture, &b->texture, sizeof a->texture) == 0;
}

/* Marks each rectangle blended over the target and then added to it again, which one draw does (kTwiceSource): a draw of two triangles, or
 * two of one, then the same again. The first triangle's second pass moves before the second's first: they are the halves of one rectangle,
 * so no pixel lies in both. The banner's text is drawn so. */
static void fold_again(void)
{
    for (unsigned i = 0; i + 1 < sDrawCount; i++) {
        const unsigned count = triangle_count(sDraws[i].primitive, sDraws[i].indexCount) == 1u ? 2u : 1u;
        if (i + 2u * count > sDrawCount) continue;
        const float *p[6];
        unsigned corners = 0;
        int again = 1;
        for (unsigned k = i; k < i + count && again; k++) {
            const Draw *d = &sDraws[k];
            again = whole_layer(d, 1) && whole_layer(d + count, 2) && draws_again(d, d + count) && d->pass == sDraws[i].pass &&
                    triangle_count(d->primitive, d->indexCount) == 3u - count;
            if (!again) break;
            uint16_t corner[2][3];
            triangle_corners(d->primitive, d->indices, d->indexCount, corner);
            for (unsigned c = 0; c < (3u - count) * 3u; c++) p[corners++] = ((const ImVertex *)d->vertices)[corner[c / 3u][c % 3u]].pos;
        }
        if (!again) continue;
        unsigned width, height;
        target_size(sDraws[i].pass, &width, &height);
        uint16_t box[4];
        if (!gxm_rect_pixels(p, (float)width, (float)height, box)) continue;
        for (unsigned k = i; k < i + count; k++) sDraws[k].fused = FUSED_TWICE, sDraws[k + count].fused = FUSED_AGAIN;
        i += 2u * count - 1u;
    }
}

static int add_im(uint32_t tag, const P4PktDrawIm *im, const P4PktCamera *cam, float canvasW, float canvasH, int pixelsW, int pixelsH)
{
    const uint8_t *vertices = (const uint8_t *)(im + 1);
    const uint8_t *indices = vertices + im->vertexCount * im->vertexSize;
    SceGxmPrimitiveType primitive;
    if (!gxm_primitive(im->primitive, &primitive) || im->vertexCount == 0 || im->vertexCount > 65536u ||
        (im->indexCount > 0 && im->indexSize != 2 && im->indexSize != 4)) {
        say("p3replay: Im draw primitive %u, index size %u skipped\n", (unsigned)im->primitive, (unsigned)im->indexSize);
        return 0;
    }
    uint32_t count = im->indexCount > 0 ? im->indexCount : im->vertexCount;
    float material[4];
    for (int k = 0; k < 4; k++) material[k] = (float)((im->state.materialColour >> (8 * k)) & 0xffu) / 255.0f;
    float alphaMin = 1.0f;
    uint32_t vertexCount = im->vertexCount;
    uint16_t *order = frame_alloc(count * 2);
    ImVertex *out = NULL;
    int sprites = 0;
    if (tag == P4PKT_DRAW_IM3D && primitive == SCE_GXM_PRIMITIVE_TRIANGLES && im->indexSize == 4 && im->indexCount % GXM_SPRITE_INDICES == 0 &&
        im->vertexSize == GXM_SPRITE_FLOATS * sizeof(float)) {
        const uint32_t each = count / GXM_SPRITE_INDICES;
        uint32_t kept = 0;
        const GxmSpriteFog fog = {cam->farPlane, im->state.fog ? gxm_maxf(cam->farPlane - cam->fogPlane, 1e-3f) : 0.0f};
        ImVertex *own = each * GXM_SPRITE_CORNERS <= vertexCount ? frame_alloc(each * GXM_SPRITE_CORNERS * sizeof *own) : NULL;
        sprites = own != NULL && gxm_sprites_read(own, order, (const float *)(const void *)vertices, vertexCount, (const uint32_t *)(const void *)indices, each,
                                                  gxm_four_load(material), fog, &kept, &alphaMin);
        if (sprites && kept == 0) return 0;
        if (sprites) out = own, vertexCount = kept * GXM_SPRITE_CORNERS, count = kept * GXM_SPRITE_INDICES;
        else alphaMin = 1.0f;
    }
    if (sprites) {
    } else if (im->indexCount == 0) {
        for (uint32_t i = 0; i < count; i++) order[i] = (uint16_t)i;
    } else {
        for (uint32_t i = 0; i < count; i++) {
            uint32_t index;
            if (im->indexSize == 2) {
                uint16_t narrow;
                memcpy(&narrow, indices + i * 2, 2);
                index = narrow;
            } else {
                memcpy(&index, indices + i * 4, 4);
            }
            order[i] = (uint16_t)(index < im->vertexCount ? index : 0);
        }
    }
    const int cellEdges = tag == P4PKT_DRAW_IM2D && primitive != SCE_GXM_PRIMITIVE_LINES && ((int)canvasW != pixelsW || (int)canvasH != pixelsH);
    /* The colour of an Im2D vertex is RenderWare's byte, alpha too: 255 is the GS's 0x80 (1.0), as p4gl_im2d.c and Im3D below read it, and
     * as RenderWare scales its own alpha reference (rwcore.c FUN_004d6b90, rwRENDERSTATEALPHATESTFUNCTIONREF: AREF = ref * 128 / 255). Read
     * as a GS byte, every vertex alpha below 128 blended at twice its weight, and date94's "PLAYER ADVANTAGE!" banner (alpha 153, 60 %) hid
     * the battle it fades in over. */
    if (sprites) {
    } else if (cellEdges) {
        /* On a target larger than the canvas (the main target), each pixel shows the GS pixel its centre lies in, as p4gl_im2d.c's exact
         * rectangles draw it: a triangle's vertex moves to the pixel edge of its GS pixel edge (gxm_four_edge), which for an edge along an
         * axis is the GS's coverage exactly, and keeps the attributes each pixel had (gxm_im2d_field). The pixel centre scaled up put a
         * full-canvas quad 0.75 pixel in, and the frame showed through a one-pixel border on the left and top (date94's banner: 1,503
         * pixels). A line stays on its GS pixels' centres. */
        static GxmCanvas canvas;
        static float canvasSize[2];
        if (canvasSize[0] != canvasW || canvasSize[1] != canvasH) {
            canvas = gxm_canvas(canvasW, canvasH, pixelsW, pixelsH);
            canvasSize[0] = canvasW;
            canvasSize[1] = canvasH;
        }
        const GxmImShape shape = primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? GXM_IM_LIST : primitive == SCE_GXM_PRIMITIVE_TRIANGLE_FAN ? GXM_IM_FAN : GXM_IM_STRIP;
        out = frame_alloc(gxm_im2d_room(im->vertexCount) * sizeof *out);
        void *scratch = frame_alloc(gxm_im2d_scratch(im->vertexCount));
        alphaMin = gxm_im2d_vertices(out, vertices, im->vertexSize, im->vertexCount, order, count, shape, im->indexCount == 0, &canvas, material, scratch);
    } else {
        out = frame_alloc(im->vertexCount * sizeof *out);
        for (uint32_t i = 0; i < im->vertexCount; i++) {
            const float *f = (const float *)(vertices + i * im->vertexSize);
            if (tag == P4PKT_DRAW_IM2D) { /* P4Sky2Vertex: canvas pixels, GS Z (larger is nearer), colour 0..255 */
                /* As p4gl_im2d.c: the GS's 12.4 position, a vertex on a pixel centre, and the GS Z kept off the far plane. */
                const float x = gxm_floorf(f[0] * 16.0f) / 16.0f + 0.5f, y = gxm_floorf(f[1] * 16.0f) / 16.0f + 0.5f;
                const float depth = (1.0f - gxm_minf(gxm_maxf(f[2], 0.0f), 65535.0f) / 65535.0f) * 0.999f;
                const float p[4] = {x / canvasW * 2.0f - 1.0f, 1.0f - y / canvasH * 2.0f, depth * 2.0f - 1.0f, 1.0f};
                const float c[4] = {f[8] / 255.0f, f[9] / 255.0f, f[10] / 255.0f, f[11] / 255.0f};
                memcpy(out[i].pos, p, sizeof p);
                memcpy(out[i].col, c, sizeof c);
                out[i].uv[0] = f[4];
                out[i].uv[1] = f[5];
                out[i].fog = 1.0f;
            } else { /* P4ClipVertex: clip space, colour 0..1 */
                /* The RenderWare vertex byte over 255, alpha too: RW's 255 is the GS's 0x80 (1.0), as p4gl_im3d.c blends and tests it. Read
                 * as a GS byte (doubled), the additive layers of a summon's flash blended at twice their weight and saturated to white. */
                memcpy(out[i].pos, f, 16);
                memcpy(out[i].col, f + 4, 16);
                memcpy(out[i].uv, f + 8, 8);
                /* While FOGENABLE is on, p4gl_im3d.c fogs Im3D and PTank draws as the meshes are fogged (u[10]): linear in the camera depth
                 * w, from the fog plane to the far plane. */
                out[i].fog =
                    im->state.fog ? gxm_minf(gxm_maxf((cam->farPlane - f[3]) / gxm_maxf(cam->farPlane - cam->fogPlane, 1e-3f), 0.0f), 1.0f) : 1.0f;
            }
            out[i].col[0] *= material[0];
            out[i].col[1] *= material[1];
            out[i].col[2] *= material[2];
            out[i].col[3] *= material[3];
            alphaMin = gxm_alpha_min(alphaMin, out[i].col[3]);
        }
    }
    /* The HUD slides its panels in from beyond the screen: most frames of a fight draw 10 to 13 there. */
    if (primitive != SCE_GXM_PRIMITIVE_LINES && gxm_clip_outside(out, sizeof *out, vertexCount)) return 0;
    /* A picture that writes depth is drawn twice for its alpha test unless none of it can pass, and is left out only when it writes none: a speaker's
     * portrait fades out and then stays, its three layers unseen, over the last scenes of The Answer. */
    float alphaMax = 1.0f;
    if (im->state.zWrite && count <= IM_ALPHA_MAX_INDICES) {
        alphaMax = 0.0f;
        for (uint32_t k = 0; k < count; k++) alphaMax = gxm_maxf(alphaMax, out[order[k]].col[3]);
    }
    Draw *d = new_draw(&im->state, tag == P4PKT_DRAW_IM2D ? IM2D : IM3D, alphaMin, alphaMax);
    /* The capture records RW's CULLMODE for Im2D (2, back, on every date94 Im2D draw), but p4gl_im2d.c draws Im2D with culling off; the HUD's
     * and the vignette's triangles are back-facing under that mode, so they were all culled. */
    if (tag == P4PKT_DRAW_IM2D) d->cull = SCE_GXM_CULL_NONE;
    d->indices = order;
    d->vertices = out;
    d->sprites = (uint8_t)sprites;
    d->vertexBytes = vertexCount * sizeof *out;
    d->indexCount = count;
    d->primitive = primitive;
    if (tag == P4PKT_DRAW_IM2D && samples_last_frame(im->state.texture) && (d->blend == 1 || d->blend == 2) && !d->fog) {
        for (uint32_t i = 0; i < vertexCount; i++) {
            out[i].fog = gxm_last_frame_offset(&out[i].col[3]);
            if (out[i].fog < 0.0f) d->fogAdded = 1;
        }
    }
    if (d->date || reads_dest_alpha(d)) im_box(d);
    d->cutTexture = im->state.texture;
    if (tag == P4PKT_DRAW_IM2D) clip_to_support(d, im->state.texture, pixelsW, pixelsH);
    if (d->pass > 0 && d->pass < MAX_PASSES) edge_after(d, im->state.test1);
    const int slot = asset_slot(im->state.texture);
    d->map = tag == P4PKT_DRAW_IM3D && primitive == SCE_GXM_PRIMITIVE_TRIANGLES && slot >= 0 && sTargetEdgeClear[slot] && d->blend == 1 && !d->depthWrite &&
             !d->date && im->state.addressU == 3u && im->state.addressV == 3u;
    return 1;
}

/* The last draw of the pass being read, NULL when it has none yet. */
static Draw *last_in_pass(void)
{
    for (unsigned i = sDrawCount; i > 0; i--)
        if (sDraws[i - 1].pass == sPass) return &sDraws[i - 1];
    return NULL;
}

/* A clear: one full-canvas quad. Colour (flags 1) writes the RwRGBA, depth (flags 2) writes the far plane with the colour masked. A clear
 * that follows another clear of the same pass with no draw of that pass between joins it: both cover the whole target with depth always
 * and the same far depth, so the pair leaves the later colour (or the earlier one, when the later masks colour) and the far depth wherever
 * either wrote depth. */
static void add_clear(const P4PktClear *c)
{
    Draw *before = last_in_pass();
    if (before != NULL && before->kind == CLEAR) {
        ImVertex *q = before->vertices;
        for (int i = 0; i < 4 && (c->flags & 1u); i++)
            for (int k = 0; k < 4; k++) q[i].col[k] = (float)((c->colour >> (8 * k)) & 0xffu) / 255.0f;
        if (c->flags & 1u) before->mask = SCE_GXM_COLOR_MASK_ALL;
        if (c->flags & 2u) before->depthWrite = 1;
        return;
    }
    Draw *d = new_draw(NULL, CLEAR, -1.0f, 1.0f);
    ImVertex *q = frame_alloc(4 * sizeof *q);
    const float xy[4][2] = {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    for (int i = 0; i < 4; i++) {
        const float p[4] = {xy[i][0], xy[i][1], 1.0f, 1.0f};
        memcpy(q[i].pos, p, sizeof p);
        for (int k = 0; k < 4; k++) q[i].col[k] = (float)((c->colour >> (8 * k)) & 0xffu) / 255.0f;
        q[i].uv[0] = q[i].uv[1] = 0.0f;
        q[i].fog = 1.0f;
    }
    d->vertices = q;
    d->vertexBytes = sizeof(ImVertex) * 4;
    d->indices = frame_alloc(4 * 2);
    for (uint16_t i = 0; i < 4; i++) d->indices[i] = i;
    d->indexCount = 4;
    d->primitive = SCE_GXM_PRIMITIVE_TRIANGLE_STRIP;
    d->texture = sWhite;
    d->fogColour[3] = 0.0f;
    d->depthTest = 0;
    d->depthWrite = (c->flags & 2u) != 0;
    d->mask = (c->flags & 1u) ? SCE_GXM_COLOR_MASK_ALL : SCE_GXM_COLOR_MASK_NONE;
}

/* What the GPU may still read of a freed asset: its texels, its vertex span and its index span. A frame still in flight may draw an asset the stream
 * being read releases or replaces (a release comes only in the stream after the last one that could draw the asset), so asset_free
 * queues them on the context being built, and the context frees them when it is next acquired: after its fence, so after every frame
 * that could have drawn them. */
typedef struct {
    void *gpu;            /* a raster's palette and texels, or a target's texels */
    MeshVertex *vertices; /* the geometry's vertex span in sVertexPool */
    uint16_t *indices;    /* the geometry's index span in sIndexPool */
    unsigned lastUse;  /* P3GXM_AUDIT: the last frame that drew the asset; in quarantine, the frame the memory is really freed at */
} Freed;
typedef struct {
    Freed *entry;
    unsigned count, cap;
} FreedList;
static FreedList sFreed[CONTEXTS];
#if P3GXM_AUDIT
#define QUARANTINE_FRAMES (CONTEXTS + 8)
static FreedList sQuarantine;
static unsigned sAuditTrips, sPoisoned;
static int sFenceSkip;

/* 1 when at lies in an index span freed or waiting to be. */
static int freed_span(const FreedList *l, const uint8_t *at)
{
    for (unsigned i = 0; i < l->count; i++) {
        const uint8_t *span = (const uint8_t *)l->entry[i].indices;
        if (span != NULL && at >= span && at < span - SPAN_HEADER + ((const Span *)(span - SPAN_HEADER))->size) return 1;
    }
    return 0;
}
#endif

static void freed_add(FreedList *l, Freed f)
{
    if (l->count == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 256;
        l->entry = realloc(l->entry, l->cap * sizeof *l->entry);
        if (l->entry == NULL) fail("deferred free list", (int)l->cap);
    }
    l->entry[l->count++] = f;
}

/* Frees a slot's copies; its GPU-visible ones once no frame in flight can draw them. */
static void asset_free(int slot)
{
    const uint32_t buckets = sMeshBuckets[slot] != NULL ? sGeometry[slot].head->materialCount + 1 : 0;
    if (sMeshBucketBones[slot] != NULL) {
        for (uint32_t b = 0; b < sGeometry[slot].head->materialCount + 1; b++) free(sMeshBucketBones[slot][b].sphere);
        free(sMeshBucketBones[slot]);
        sMeshBucketBones[slot] = NULL;
    }
    pool_free(&sGeomPool, sAssetBody[slot]);
    sMemory.geometryCopies -= sAssetBodyBytes[slot];
    sAssetBodyBytes[slot] = 0;
    if (sAssetGpu[slot] != NULL || sMeshVertices[slot] != NULL || sMeshIndices[slot] != NULL) {
#if P3GXM_AUDIT
        const unsigned lastUse = sAssetUse[slot];
        sAssetUse[slot] = 0;
#else
        const unsigned lastUse = 0;
#endif
        freed_add(&sFreed[sFrameContext], (Freed){sAssetGpu[slot], sMeshVertices[slot], sMeshIndices[slot], lastUse});
        for (uint32_t b = 0; b < buckets; b++) {
            const Bucket *k = &sMeshBuckets[slot][b];
            test_pair_free(k->pair);
            if (k->asRecorded != NULL) freed_add(&sFreed[sFrameContext], (Freed){NULL, NULL, k->asRecorded, lastUse});
            if (k->order.reordered != NULL) freed_add(&sFreed[sFrameContext], (Freed){NULL, NULL, k->order.reordered, lastUse});
        }
        for (int n = 0; sQuads[slot] != NULL && n < sQuads[slot]->cuts; n++)
            if (sQuads[slot]->cut[n].vertices != NULL)
                freed_add(&sFreed[sFrameContext], (Freed){NULL, sQuads[slot]->cut[n].vertices, sQuads[slot]->cut[n].indices, lastUse});
    }
    free(sQuads[slot]);
    sQuads[slot] = NULL;
    gxm_reorder_drop(&sReorder, slot);
    sAssetBody[slot] = sAssetGpu[slot] = NULL;
    sMeshVertices[slot] = NULL;
    free(sMeshBucketEnd[slot]);
    free(sMeshBucketBox[slot]);
    sMeshBucketBox[slot] = NULL;
    free(sMeshBuckets[slot]);
    sMeshIndices[slot] = NULL;
    sMeshBucketEnd[slot] = NULL;
    sMeshBuckets[slot] = NULL;
    free(sBoneBounds[slot].sphere);
    sBoneBounds[slot].sphere = NULL;
    free(sNamedBones[slot]);
    sNamedBones[slot] = NULL;
    sNamedBoneCount[slot] = 0;
    sHasTexture[slot] = sFrameAsset[slot] = 0;
    sAlphaMin[slot] = -1;
    free(sSupport[slot]);
    sSupport[slot] = NULL;
    sSupportCount[slot] = 0;
    free(sBands[slot].band);
    sBands[slot] = (GxmBandCuts){0};
    sBandCount[slot] = 0;
    if (sDeadBands[slot] != NULL)
        for (int level = 0; level < 256; level++) free(sDeadBands[slot]->cuts[level]);
    free(sDeadBands[slot]);
    sDeadBands[slot] = NULL;
    free(sAlphaPlane[slot]);
    sAlphaPlane[slot] = NULL;
    free(sQuadShapes[slot]);
    sQuadShapes[slot] = NULL;
    free(sRayShapes[slot]);
    sRayShapes[slot] = NULL;
    sAlphaFacts[slot] = ALPHA_FACTS_NONE;
    sAssetGuest[slot] = 0;
    sTargetW[slot] = sTargetH[slot] = 0;
    sTargetEdgeClear[slot] = 0;
    memset(&sGeometry[slot], 0, sizeof sGeometry[slot]);
    if (sAssetKey[slot] == 0) return;
    index_remove(sAssetKey[slot] - 1u);
    sAssetKey[slot] = 0;
    sFreeSlot[sFreeSlots++] = (uint16_t)slot;
}

/* A free slot for a new asset. An index sent again (a live loop rewinding its assets) replaces its own asset; with every slot held, an
 * asset never released loses its slot. */
static int asset_claim(uint32_t index)
{
    if (!sSlotsReady) {
        for (unsigned i = 0; i < MAX_ASSETS; i++) sFreeSlot[i] = (uint16_t)(MAX_ASSETS - 1u - i);
        sFreeSlots = MAX_ASSETS;
        sSlotsReady = 1;
    }
    const int again = asset_slot(index);
    if (again >= 0) asset_free(again);
    if (sFreeSlots == 0) {
        sMemory.assetsReplaced++;
        asset_free((int)(index % MAX_ASSETS));
    }
    const int slot = sFreeSlot[--sFreeSlots];
    sAssetKey[slot] = index + 1u;
    index_put(index, slot);
    return slot;
}

/* What a frame of the game may spend on new buckets' pairs, in comparisons of two triangles (some 150 instructions each) or 16 texels read: an
 * area entry brings many buckets at once, and their triangles' facts would cost it 20 M instructions. The buckets take turns, and one not
 * done yet draws its two halves. */
#define PAIR_WORK 4096u
#define PAIR_REMAKES 8u
static uint32_t sPairWork; /* left to this frame */

/* The next triangles' texel and vertex alphas, while the frame has work left. */
static void test_pair_ranges(TestPair *p, const Draw *d, const Geometry *g)
{
    const int slot = textured(&d->texture) ? asset_slot(d->cutTexture) : -1;
    const uint8_t *alpha = d->textureOpaque || p->moved || slot < 0 || sAlphaFacts[slot] == ALPHA_FACTS_NONE || g->head->uvBytes == 0 ? NULL : alpha_plane(slot);
    const int w = (int)sceGxmTextureGetWidth(&d->texture), h = (int)sceGxmTextureGetHeight(&d->texture);
    for (; p->ranged < p->triangles && sPairWork != 0; p->ranged++) {
        uint8_t *range = p->range[p->ranged];
        range[0] = d->textureOpaque ? 255 : 0; /* a texel it knows nothing of */
        range[1] = range[2] = 255;
        range[3] = 0;
        int inside = 1;
        const float *uv[3] = {NULL, NULL, NULL};
        for (uint32_t c = 0; c < 3; c++) {
            const uint32_t v = p->index[p->ranged * 3u + c];
            const uint8_t a = g->head->prelitBytes != 0 ? g->prelit[v * 4u + 3u] : 255;
            if (a < range[2]) range[2] = a;
            if (a > range[3]) range[3] = a;
            if (alpha == NULL) continue;
            uv[c] = g->uv + v * 2u;
            inside &= uv[c][0] >= 0.0f && uv[c][0] <= 1.0f && uv[c][1] >= 0.0f && uv[c][1] <= 1.0f;
        }
        uint32_t work = 1;
        if (alpha != NULL && (p->wraps || inside)) work += gxm_pair_texels(alpha, w, h, uv[0], uv[1], uv[2], range) / 16u;
        sPairWork -= work < sPairWork ? work : sPairWork;
    }
}

/* The draw's triangles, their classes and what hides what (testpair.h), made from its bucket's first two-pass draw on and again when its
 * texture or test changes. NULL: no memory, or not done yet. */
static TestPair *test_pair(const Draw *d)
{
    static const float asRecorded[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    const uint32_t moved = memcmp(d->u + 52, asRecorded, sizeof asRecorded) != 0 || d->u[58] > 0.5f; /* its texels change by the frame */
    const Geometry *g = &sGeometry[d->geometry];
    Bucket *b = &sMeshBuckets[d->geometry][d->bucket];
    const uint32_t triangles = d->indexCount / 3u;
    const uint32_t wraps = sceGxmTextureGetUAddrMode(&d->texture) == SCE_GXM_TEXTURE_ADDR_REPEAT && sceGxmTextureGetVAddrMode(&d->texture) == SCE_GXM_TEXTURE_ADDR_REPEAT;
    TestPair *p = b->pair;
    if (p == NULL || p->test1 != d->test1 || p->texture != d->cutTexture || p->wraps != wraps || p->moved != moved || p->triangles != triangles) {
        const uint32_t remakes = p == NULL ? 0u : p->remakes + 1u;
        if (remakes > PAIR_REMAKES || sPairWork == 0) return NULL;
        test_pair_free(p);
        b->pair = p = calloc(1, sizeof *p);
        if (p == NULL) return NULL;
        p->remakes = remakes;
        p->test1 = d->test1;
        p->texture = d->cutTexture;
        p->wraps = wraps;
        p->moved = moved;
        p->triangles = triangles;
        p->index = malloc(triangles * 3u * sizeof *p->index);
        p->range = malloc(triangles * sizeof *p->range);
        p->kind = malloc(triangles);
        p->material = -1.0f;
        if (p->index == NULL || p->range == NULL || p->kind == NULL) {
            test_pair_free(p);
            return b->pair = NULL;
        }
        memcpy(p->index, d->indices, triangles * 3u * sizeof *p->index);
        if (g->head->boneCount == 0) p->hides = gxm_pair_hides_begin(p->index, triangles, g->positions);
        sPairWork -= triangles < sPairWork ? triangles : sPairWork;
    }
    if (p->ranged < triangles) test_pair_ranges(p, d, g);
    if (p->hides.made < p->hides.triangles && sPairWork != 0) {
        const uint32_t compared = gxm_pair_hides_more(&p->hides, p->index, g->positions, sPairWork);
        sPairWork -= compared < sPairWork ? compared : sPairWork;
    }
    return p->ranged == triangles && p->hides.made == p->hides.triangles ? p : NULL;
}

/* Draws each mesh of a two-pass test whose failing half writes colour alone by its triangles' groups (testpair.h), where they are few. */
static unsigned test_pairs(void)
{
    unsigned taken = 0;
    sPairWork = sLive ? PAIR_WORK : UINT32_MAX; /* a capture's one reading makes them all */
    for (unsigned i = 0; i < sDrawCount; i++) {
        Draw *d = &sDraws[i];
        if (d->kind != MESH || d->testMode != ALPHA_TEST_TWO_PASS || d->failRgbOnly || d->date || d->rays || d->heapIndices || !d->depthTest || !d->depthWrite)
            continue;
        TestPair *p = test_pair(d);
        if (p == NULL) continue;
        if (p->material != d->u[39]) {
            p->material = d->u[39];
            for (uint32_t t = 0; t < p->triangles; t++) p->kind[t] = gxm_pair_class(d->test1, p->range[t], p->material);
        }
        float clip[4][4], eye[3];
        int turn = 0;
        geometry_to_clip(d, clip);
        const int proven = p->hides.triangles != 0 && gxm_pair_eye(clip, eye, &turn);
        const int drawn = d->cull == SCE_GXM_CULL_NONE ? 0 : d->cull == SCE_GXM_CULL_CW ? 1 : -1;
        GxmPairGroup group[GXM_PAIR_GROUPS];
        const uint32_t groups = gxm_pair_groups(proven ? &p->hides : NULL, p->kind, p->triangles, proven ? eye : NULL, turn, drawn, group);
        if (groups == 0 || (groups == 1 && group[0].kind == GXM_PAIR_BOTH)) continue;
        unsigned width, height;
        target_size(d->pass, &width, &height);
        if (sGeometry[d->geometry].head->boneCount == 0 ? !gxm_pair_worth(group, groups, p->kind, p->index, sGeometry[d->geometry].positions, clip, (float)width, (float)height)
                                                        : groups > 1) /* a skinned mesh's pixels are few and not known here */
            continue;
        uint8_t *kinds = frame_alloc(p->triangles); /* the bucket may draw again at another material alpha */
        d->pairGroup = kinds != NULL ? frame_alloc(groups * sizeof *group) : NULL;
        if (d->pairGroup == NULL) continue;
        memcpy(kinds, p->kind, p->triangles);
        memcpy(d->pairGroup, group, groups * sizeof *group);
        d->pairGroups = (uint8_t)groups;
        d->pairKind = kinds;
        d->pairIndex = p->index;
        taken++;
    }
    return taken;
}

/* How the frame's alpha-tested draws are drawn: the failing half drawn again, a plain discard, or once with no test (alphatest.h's reasons). */
static void say_alpha_tests(const char *who)
{
    unsigned twice = 0, discard = 0, cannotFail = 0, cannotMatter = 0, cannotPass = 0;
    for (unsigned i = 0; i < sDrawCount; i++) {
        twice += sDraws[i].testMode == ALPHA_TEST_TWO_PASS;
        discard += sDraws[i].testMode == ALPHA_TEST_DISCARD;
        cannotFail += sDraws[i].onePass == ONE_PASS_CANNOT_FAIL;
        cannotMatter += sDraws[i].onePass == ONE_PASS_CANNOT_MATTER;
        cannotPass += sDraws[i].onePass == ONE_PASS_CANNOT_PASS;
    }
    say("%s: alpha test: %u draws drawn twice, %u discard, %u once as it cannot fail, %u once as it cannot matter, %u once as it cannot pass\n", who,
        twice, discard, cannotFail, cannotMatter, cannotPass);
}

/* Clears the pass in progress. The main target's first clear also gives the colour the frame starts from: the stream's start clears depth
 * only. */
static void read_clear(const P4PktClear *c, unsigned frameClear, int *clearColoured)
{
    if (sPass == MAX_PASSES) return;
    if (sPass == 0 && frameClear < sDrawCount && !*clearColoured) {
        ImVertex *q = sDraws[frameClear].vertices;
        for (int i = 0; i < 4; i++)
            for (int k = 0; k < 3; k++) q[i].col[k] = (float)((c->colour >> (8 * k)) & 0xffu) / 255.0f;
        *clearColoured = 1;
        if (!sLive) say("p3replay: frame starts cleared to %08x (opaque; the capture's first clear, flags %u)\n", (unsigned)(c->colour | 0xff000000u), (unsigned)c->flags);
    }
    add_clear(c);
    if (sPass > 0 && (c->flags & 1u)) sTargetEdgeClear[sPassSlot[sPass]] = c->colour >> 24 == 0;
}

static int read_capture(const uint8_t *data, size_t size)
{
    const P4PktFile *file = (const P4PktFile *)(data + sizeof(P4PktChunk));
    const P4PktMaterial *material = NULL;
    const P4PktLights *lights = NULL;
    P4PktCamera camera = {0};
    float clip[16] = {0};
    const uint32_t firstAsset = sNextAsset;
    unsigned dateDraws = 0, meshes = 0, ims = 0, culled = 0;
    int afterAlphaWrite = 0, clearColoured = 0;
    unsigned frameClear = ~0u, passesBegun = 0;
    GxmClears clears = {0};

    if (size < sizeof(P4PktChunk) + sizeof *file || file->magic != P4PKT_MAGIC || file->version != P4PKT_VERSION) return 0;
    sPaletteMesh = NULL;
    if (sPaletteSpare) free(sPalette);
    sPalette = NULL;
    sPaletteSpare = 0;
    sBoxBones = NULL;
    sPassCount = 1;
    sFogTriangles = sLive ? FOG_TRIANGLES : UINT32_MAX; /* a capture's one reading takes them all */
    sPass = 0;
    for (size_t at = 0; at + sizeof(P4PktChunk) <= size;) {
        const P4PktChunk *chunk = (const P4PktChunk *)(data + at);
        const uint8_t *body = data + at + sizeof *chunk;
        at += sizeof *chunk + chunk->size;
        if (at > size) return 0;

        switch (chunk->tag) {
        case P4PKT_RASTER: {
            const SceUInt64 start = sceKernelGetProcessTimeWide();
            upload_raster(asset_claim(sNextAsset++), (const P4PktRaster *)body);
            first_use(FIRST_RASTER, start);
            sFirst.rasterBytes += chunk->size;
            break;
        }
        case P4PKT_GEOMETRY: {
            const SceUInt64 start = sceKernelGetProcessTimeWide();
            const int slot = asset_claim(sNextAsset++);
            sAssetBody[slot] = geom_alloc(chunk->size);
            sAssetBodyBytes[slot] = chunk->size;
            memory_add(&sMemory.geometryCopies, &sMemory.geometryCopiesPeak, chunk->size);
            memcpy(sAssetBody[slot], body, chunk->size);
            const P4PktGeometry *g = sAssetBody[slot];
            const uint8_t *array = (const uint8_t *)(g + 1);
            Geometry *out = &sGeometry[slot];
            out->head = g;
            out->positions = (const float *)array;
            array += g->positionBytes;
            out->normals = (const float *)array;
            array += g->normalBytes;
            out->uv = (const float *)array;
            array += g->uvBytes;
            out->uv2 = (const float *)array;
            array += g->uv2Bytes;
            out->prelit = array;
            array += g->prelitBytes;
            out->triangles = array;
            array += g->triangleBytes;
            out->skinToBone = array;
            array += g->skinToBoneBytes;
            out->boneIndices = array;
            array += g->boneIndexBytes;
            out->boneWeights = (const float *)array;
            first_use(FIRST_GEOMETRY, start);
            sFirst.geometryBytes += chunk->size;
            break;
        }
        case P4PKT_RELEASE: {
            const int slot = asset_slot(((const P4PktRelease *)body)->index);
            if (slot < 0) break;
            if (sAssetBody[slot] != NULL) sMemory.geometriesReleased++;
            else sMemory.rastersReleased++;
            asset_free(slot);
            break;
        }
        case P4PKT_CAMERA: {
            const int onTarget = sPass > 0 && sPass < MAX_PASSES;
            memcpy(&camera, body, sizeof camera);
            gxm_camera_matrix(&camera, onTarget ? (float)sTargetW[sPassSlot[sPass]] : (float)file->canvasWidth,
                              onTarget ? (float)sTargetH[sPassSlot[sPass]] : (float)file->canvasHeight, clip);
            break;
        }
        case P4PKT_TARGET_BEGIN: {
            /* A camera-texture target: its draws become their own scene on the raster's surface. One the back half has no surface for
             * (gxm_target_kind, not resident) keeps its draws off the main target: they are dropped, said once per asset. */
            const P4PktTarget *target = (const P4PktTarget *)body;
            const P4PktClear *clear = gxm_clears_begin(&clears);
            const int first = passesBegun++ == 0;
            if (target->raster == P4PKT_NONE) {
                sPass = 0;
                if (clear != NULL) read_clear(clear, frameClear, &clearColoured);
                break;
            }
            const int slot = asset_slot(target->raster);
            if (slot < 0 || sTargetW[slot] == 0 || sPassCount == MAX_PASSES) {
                static uint8_t told[MAX_ASSETS];
                if (!told[target->raster % MAX_ASSETS]++) say("p3replay: target raster %u has no surface (%s): its draws are dropped\n", (unsigned)target->raster,
                                                                    slot < 0 ? "not resident" : sTargetW[slot] == 0 ? "not a camera texture" : "passes full");
                sPass = MAX_PASSES;
                break;
            }
            sPassSlot[sPassCount] = slot;
            sPass = sPassCount++;
            asset_used(slot);
            /* Captures made before p4rw_camera.c kept it lack the clear that came before the frame's first pass, a shadow map's in each. */
            static const P4PktClear lost = {3u, 0u, 1.0f};
            if (clear == NULL && first && !sLive) clear = &lost;
            if (clear != NULL) read_clear(clear, frameClear, &clearColoured);
            break;
        }
        case P4PKT_TARGET_END:
            sPass = 0;
            gxm_clears_end(&clears);
            break;
        case P4PKT_LIGHTS: lights = (const P4PktLights *)body; break;
        case P4PKT_MATERIAL: material = (const P4PktMaterial *)body; break;
        case P4PKT_FRAME_BEGIN: {
            /* The capture clears depth only; the colour the frame starts from is the first clear's colour, opaque. */
            const P4PktClear start = {3u, 0xff000000u, 1.0f};
            frameClear = sDrawCount;
            add_clear(&start);
            break;
        }
        case P4PKT_CLEAR: {
            const P4PktClear *c = (const P4PktClear *)body;
            if (gxm_clear_is_current(&clears, c)) read_clear(c, frameClear, &clearColoured);
            break;
        }
        case P4PKT_DRAW_IM2D:
        case P4PKT_DRAW_IM3D: {
            const P4PktDrawIm *im = (const P4PktDrawIm *)body;
            const int onTarget = sPass > 0 && sPass < MAX_PASSES;
            const float canvasW = onTarget ? (float)sTargetW[sPassSlot[sPass]] : (float)file->canvasWidth;
            const float canvasH = onTarget ? (float)sTargetH[sPassSlot[sPass]] : (float)file->canvasHeight;
            if (!add_im(chunk->tag, im, &camera, canvasW, canvasH, onTarget ? (int)canvasW : WIDTH, onTarget ? (int)canvasH : HEIGHT)) break;
            ims++;
            afterAlphaWrite = im->state.frameMask == 0x00ffffffu;
            if (afterAlphaWrite) sDraws[sDrawCount - 1].group = G_DATE;
            break;
        }
        case P4PKT_DRAW_MESH: {
            const P4PktDrawMesh *m = (const P4PktDrawMesh *)body;
            const int added = add_mesh(m, lights, clip, &camera, material);
            if (added < 0) {
                material = NULL;
                culled++;
                if (!(m->state.date || m->state.test1 == 0x37fbu)) afterAlphaWrite = 0;
                break;
            }
            if (added == 0) {
                const int slot = asset_slot(m->geometry);
                const P4PktGeometry *h = slot >= 0 ? sGeometry[slot].head : NULL;
                say("p3replay: mesh draw %u on geometry %u skipped (sector %u, %u triangle bytes)\n", sDrawCount, (unsigned)m->geometry,
                    h ? (unsigned)h->sector : 0u, h ? (unsigned)h->triangleBytes : 0u);
                break;
            }
            material = NULL;
            meshes++;
            Draw *d = &sDraws[sDrawCount - 1];
            if (afterAlphaWrite && (d->date || m->state.test1 == 0x37fbu)) d->group = G_DATE;
            else afterAlphaWrite = 0;
            dateDraws += d->date;
            break;
        }
        default: break;
        }
    }
    if (!sLive) say("p3replay: %u assets, %u draws issued: %u meshes, %u Im, %u DATE meshes, canvas %ux%u; %u mesh draws outside the view left out\n",
        (unsigned)(sNextAsset - firstAsset), sDrawCount, meshes, ims, dateDraws, (unsigned)file->canvasWidth, (unsigned)file->canvasHeight, culled);
    depth_reads();
    if (!sLive) say_alpha_tests("p3replay");
    alpha_reads();
    const unsigned byGroup = test_pairs();
    if (!sLive) say("p3replay: alpha test: %u meshes drawn twice by their triangles' groups\n", byGroup);
    fuse_pairs();
    fold_flashes();
    fold_again();
    unsigned pairs = 0, rewritten = 0, alone = 0, unread = 0, thinned = 0, dropped = 0, fusable = 0, cut = 0, restored = 0, rays = 0, quads = 0;
    for (unsigned i = 0; i < sDrawCount; i++) {
        const Draw *d = &sDraws[i];
        pairs += d->clip == CLIP_STAMP;
        rewritten += d->clip == CLIP_LAYER && d->alphaRewritten;
        fusable += d->fused == FUSED_LAYER;
        alone += d->alphaAlone;
        unread += d->alphaAlone && d->alphaReads == 0;
        thinned += d->seen != NULL;
        if (d->seen != NULL) dropped += triangle_count(d->primitive, d->indexCount) - d->seenCount / 3u;
        cut += d->cellRuns != 0;
        restored += d->restoreAlpha;
        rays += d->rays;
        quads += d->quadCut;
    }
    if (!sLive) say("p3replay: %u stamp and layer pairs cut to the stamp's alpha support, %u with no alpha redraw; %u draws writing alpha alone"
                    " drawn where it is read, %u of them left out; %u Im draws leave out %u triangles writing only an unread alpha\n", pairs,
                    rewritten, alone, unread, thinned, dropped);
    if (!sLive) say("p3replay: %u stamp and layer pairs can be drawn as one draw; P3GXM_FUSE %d\n", fusable, sFuse);
    if (!sLive) say("p3replay: %u Im draws cut to their texture's alpha cells, %u of them with their alpha written again; %u meshes of light rays and %u single quads cut to what shows\n",
                    cut, restored, rays, quads);
    return sDrawCount > 0;
}

/* ---- GXM ---- */

static SceGxmContext *sContext;
static SceGxmShaderPatcher *sPatcher;
static SceGxmRenderTarget *sTarget;
static SceGxmColorSurface sColour, sLiveColour[LIVE_SURFACES];
static SceGxmDepthStencilSurface sDepth;
/* P3GXM_HAZE_LOWRES: the haze target (its texture, and its colour surface as high as 1 to HAZE_SEGMENTS slots) and its stencil for the
 * cells. */
static SceGxmTexture sHazeTexture;
static SceGxmColorSurface sHazeColour[HAZE_SEGMENTS];
static SceGxmDepthStencilSurface sHazeDepth;
/* P3GXM_HAZE_FUSED: the half-size target. */
static SceGxmTexture sFusedHazeTexture;
static SceGxmColorSurface sFusedHazeColour;
static SceGxmDepthStencilSurface sFusedHazeDepth;
static SceGxmSyncObject *sLiveSync[LIVE_SURFACES];

int64_t p3gxm_live_step = -1;
typedef struct { void *address; int64_t step; } DisplayData;

extern uint64_t p4_os_now_ns(void);
#define CLOCK_LOG_FLIPS 9000
static unsigned sFlips; /* the display queue thread's flips */
static int sFlipVcount;
static unsigned sLate; /* flips that came more than 2 vblanks after the flip before: a frame held past 30 fps; read and reset by the perf line */

/* The display queue's thread: show the finished surface at the vblank its game step asks for (pace.h), or the next one, and wait for it. The game
 * paces its steps on the host clock (kernel_thread.c), at the screen's 59.94 Hz. A full queue (two swaps pending) blocks the render
 * thread in sceGxmDisplayQueueAddEntry. The vblank count against the host clock at flip 0 and every CLOCK_LOG_FLIPS flips measures how
 * the two clocks drift, for deciding whether the game's frame boundary should follow the vblank. */
static void display_callback(const void *data)
{
    const DisplayData *d = data;
    if (d->address == NULL) return;
    if (d->step >= 0) {
        static GxmPace pace;
        const int show = gxm_pace_show(&pace, (uint32_t)d->step, sceDisplayGetVcount() + 1);
        /* Counted: were the vblank count to start again at a wake of the console, `show` would be hours away. */
        for (int left = GXM_PACE_REACH + 1; left > 0 && sceDisplayGetVcount() + 1 < show; left--) sceDisplayWaitVblankStart();
    }
    SceDisplayFrameBuf fb = {sizeof fb, d->address, WIDTH, SCE_DISPLAY_PIXELFORMAT_A8B8G8R8, WIDTH, HEIGHT};
    sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitVblankStart();
    const int vcount = sceDisplayGetVcount();
    if (sFlips > 0 && vcount - sFlipVcount > 2) __atomic_add_fetch(&sLate, 1u, __ATOMIC_RELAXED);
    sFlipVcount = vcount;
    if (sFlips % CLOCK_LOG_FLIPS == 0) say("p3gxm: clock flip=%u vcount=%d host_ns=%llu\n", sFlips, vcount, (unsigned long long)p4_os_now_ns());
    sFlips++;
}

static void gxm_init(void)
{
    SceGxmInitializeParams init = {0};
    init.displayQueueMaxPendingCount = LIVE_SURFACES - 1;
    init.displayQueueCallback = display_callback;
    init.displayQueueCallbackDataSize = sizeof(DisplayData);
    init.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
    int err = sceGxmInitialize(&init);
    if (err < 0) fail("sceGxmInitialize", err);

    SceGxmContextParams params = {0};
    params.hostMem = malloc(SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE);
    params.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE;
    params.vdmRingBufferMem = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE, SCE_GXM_MEMORY_ATTRIB_READ);
    params.vdmRingBufferMemSize = SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE;
    params.vertexRingBufferMem = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE, SCE_GXM_MEMORY_ATTRIB_READ);
    params.vertexRingBufferMemSize = SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE;
    params.fragmentRingBufferMem = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE, SCE_GXM_MEMORY_ATTRIB_READ);
    params.fragmentRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE;
    params.fragmentUsseRingBufferMem = usse_alloc(SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE, 1, &params.fragmentUsseRingBufferOffset);
    params.fragmentUsseRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE;
    err = sceGxmCreateContext(&params, &sContext);
    if (err < 0) fail("sceGxmCreateContext", err);

    SceGxmRenderTargetParams rt = {0};
    rt.width = WIDTH;
    rt.height = HEIGHT;
    rt.scenesPerFrame = 1;
    rt.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
    rt.driverMemBlock = -1;
    err = sceGxmCreateRenderTarget(&rt, &sTarget);
    if (err < 0) fail("sceGxmCreateRenderTarget", err);

    sColourMem = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, WIDTH * HEIGHT * 4, SCE_GXM_MEMORY_ATTRIB_RW);
    err = sceGxmColorSurfaceInit(&sColour, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                 SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, WIDTH, HEIGHT, WIDTH, sColourMem);
    if (err < 0) fail("sceGxmColorSurfaceInit", err);

    const unsigned depthWidth = (WIDTH + 31) & ~31u, depthHeight = (HEIGHT + 31) & ~31u;
    void *depth = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, depthWidth * depthHeight * 4, SCE_GXM_MEMORY_ATTRIB_RW);
    err = sceGxmDepthStencilSurfaceInit(&sDepth, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, depthWidth, depth, NULL);
    if (err < 0) fail("sceGxmDepthStencilSurfaceInit", err);
    sceGxmDepthStencilSurfaceSetBackgroundDepth(&sDepth, 1.0f);
    sceGxmDepthStencilSurfaceSetBackgroundStencil(&sDepth, 0);
    for (int fused = 0; fused <= (P3GXM_HAZE_FUSED != 0); fused++) {
        if (!sHazeLowres) break;
        const unsigned w = fused ? FUSED_HAZE_W : HAZE_W, h = fused ? FUSED_HAZE_H : HAZE_SLOT_H * HAZE_SEGMENTS;
        SceGxmTexture *texture = fused ? &sFusedHazeTexture : &sHazeTexture;
        SceGxmDepthStencilSurface *stencil = fused ? &sFusedHazeDepth : &sHazeDepth;
        void *haze = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, w * h * 4, SCE_GXM_MEMORY_ATTRIB_RW);
        for (unsigned slots = 1; err >= 0 && slots <= (fused ? 1u : HAZE_SEGMENTS); slots++)
            err = sceGxmColorSurfaceInit(fused ? &sFusedHazeColour : &sHazeColour[slots - 1], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                         SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, w, fused ? h : HAZE_SLOT_H * slots, w, haze);
        if (err >= 0) err = sceGxmTextureInitLinear(texture, haze, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, w, h, 0);
        if (err < 0) fail("haze target", err);
        sceGxmTextureSetMinFilter(texture, SCE_GXM_TEXTURE_FILTER_LINEAR);
        sceGxmTextureSetMagFilter(texture, SCE_GXM_TEXTURE_FILTER_LINEAR);
        sceGxmTextureSetUAddrMode(texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
        sceGxmTextureSetVAddrMode(texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
        const unsigned hazeDepthWidth = (w + 31) & ~31u, hazeDepthHeight = (h + 31) & ~31u;
        void *hazeDepth = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, hazeDepthWidth * hazeDepthHeight * 4, SCE_GXM_MEMORY_ATTRIB_RW);
        err = sceGxmDepthStencilSurfaceInit(stencil, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, hazeDepthWidth, hazeDepth, NULL);
        if (err < 0) fail("sceGxmDepthStencilSurfaceInit (haze)", err);
        sceGxmDepthStencilSurfaceSetBackgroundDepth(stencil, 1.0f);
        sceGxmDepthStencilSurfaceSetBackgroundStencil(stencil, 0);
    }

    SceGxmShaderPatcherParams pp = {0};
    pp.hostAllocCallback = patcher_host_alloc;
    pp.hostFreeCallback = patcher_host_free;
    pp.bufferMem = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, PATCHER_BUFFER, SCE_GXM_MEMORY_ATTRIB_READ);
    pp.bufferMemSize = PATCHER_BUFFER;
    pp.vertexUsseMem = usse_alloc(PATCHER_USSE, 0, &pp.vertexUsseOffset);
    pp.vertexUsseMemSize = PATCHER_USSE;
    pp.fragmentUsseMem = usse_alloc(PATCHER_USSE, 1, &pp.fragmentUsseOffset);
    pp.fragmentUsseMemSize = PATCHER_USSE;
    err = sceGxmShaderPatcherCreate(&pp, &sPatcher);
    if (err < 0) fail("sceGxmShaderPatcherCreate", err);

    sArena = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, ARENA_SIZE, SCE_GXM_MEMORY_ATTRIB_READ);

    uint16_t *quads = pool_alloc(&sIndexPool, QUAD_CORNERS / 4u * 6u * sizeof *quads);
    if (quads == NULL) fail("quad indices", 0);
    sQuadIndices = quads;
    for (uint32_t c = 0; c < QUAD_CORNERS; c += 4u) {
        *quads++ = (uint16_t)c;
        *quads++ = (uint16_t)(c + 1u);
        *quads++ = (uint16_t)(c + 2u);
        *quads++ = (uint16_t)c;
        *quads++ = (uint16_t)(c + 2u);
        *quads++ = (uint16_t)(c + 3u);
    }
    uint16_t *strip = pool_alloc(&sIndexPool, QUAD_CORNERS * sizeof *strip);
    if (strip == NULL) fail("strip indices", 0);
    sStripIndices = strip;
    for (uint32_t c = 0; c < QUAD_CORNERS; c++) strip[c] = (uint16_t)c;
}

typedef struct {
    const SceGxmProgram *gxp;
    SceGxmShaderPatcherId id;
} Program;

static unsigned sProgramsRegistered, sProgramBytes, sFragmentProgramsMade;

#if P3GXM_BENCH
static int sInFloats; /* the programs built now are the bench's in floats (draw_in_floats) */

/* A fragment program's text with its half floats as floats. */
static const char *in_floats(const char *source)
{
    static char text[2048];
    if (strstr(source, "fogAdded") != NULL && strstr(source, "discard") == NULL) return source;
    size_t n = 0;
    while (*source != '\0' && n + 6 < sizeof text) {
        if (strncmp(source, "half", 4) == 0) {
            memcpy(text + n, "float", 5);
            n += 5;
            source += 4;
        } else {
            const int suffix = *source == 'h' && n > 0 && text[n - 1] >= '0' && text[n - 1] <= '9';
            text[n++] = suffix ? 'f' : *source;
            source++;
        }
    }
    if (*source != '\0') fail("in_floats: a program's text is too long", (int)n);
    text[n] = '\0';
    return text;
}
#endif

static int program(const char *name, const char *source, int fragment, Program *out)
{
#if P3GXM_BENCH
    if (sInFloats && fragment) source = in_floats(source);
#endif
    out->gxp = shader(name, source, fragment);
    if (out->gxp == NULL) return 0;
    const int err = sceGxmShaderPatcherRegisterProgram(sPatcher, out->gxp, &out->id);
    if (err < 0) {
        say("p3replay: register %s: 0x%08x\n", name, (unsigned)err);
        return 0;
    }
    sProgramsRegistered++;
    sProgramBytes += sceGxmProgramGetSize(out->gxp);
    return 1;
}

static SceGxmFragmentProgram *fragment_program(const Program *fp, const Program *vp, const SceGxmBlendInfo *blend)
{
    SceGxmFragmentProgram *out = NULL;
    const SceUInt64 start = sceKernelGetProcessTimeWide();
    const int err = sceGxmShaderPatcherCreateFragmentProgram(sPatcher, fp->id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, blend, vp->gxp, &out);
    if (err < 0) fail("sceGxmShaderPatcherCreateFragmentProgram", err);
    first_use(FIRST_FRAGMENT_PROGRAM, start);
    sFragmentProgramsMade++;
    return out;
}

/* The programs and what the shader patcher holds of them (the patcher's own counts; Vita3K does not implement them). */
static void say_programs(const char *who)
{
    say("%s: programs: %u registered (%u bytes of GXP), %u fragment programs made; patcher memory used: buffer %u of %u, vertex USSE %u of %u,"
        " fragment USSE %u of %u, host %u\n",
        who, sProgramsRegistered, sProgramBytes, sFragmentProgramsMade, sceGxmShaderPatcherGetBufferMemAllocated(sPatcher), PATCHER_BUFFER,
        sceGxmShaderPatcherGetVertexUsseMemAllocated(sPatcher), PATCHER_USSE, sceGxmShaderPatcherGetFragmentUsseMemAllocated(sPatcher), PATCHER_USSE,
        sceGxmShaderPatcherGetHostMemAllocated(sPatcher));
}

static const SceGxmProgramParameter *param(const SceGxmProgram *p, const char *name)
{
    const SceGxmProgramParameter *found = sceGxmProgramFindParameterByName(p, name);
    if (found == NULL) say("p3replay: no parameter %s\n", name);
    return found;
}

/* Timing: the scene's vertex and fragment notifications, stamped by a thread on another core. The watcher publishes each stamp with a 64-bit
 * atomic store and then the serial it belongs to; the main thread waits for the serial and only then reads the stamp. Before, the main thread
 * read the 64-bit stamps while the watcher wrote them (two 32-bit halves on ARMv7: a torn value), and a frame whose stamp never came was still
 * averaged in. Now a frame without both stamps is counted apart and left out of the means. */
static volatile unsigned int *sNotify;
static SceUInt64 sStamp[2];
static unsigned int sStamped[2], sWatchValue;
static volatile int sQuit;

static int watcher(SceSize args, void *argp)
{
    (void)args; (void)argp;
    while (!sQuit) {
        const unsigned int want = __atomic_load_n(&sWatchValue, __ATOMIC_ACQUIRE);
        for (int i = 0; i < 2; i++) {
            if (sNotify[i] == want && __atomic_load_n(&sStamped[i], __ATOMIC_RELAXED) != want) {
                __atomic_store_n(&sStamp[i], sceKernelGetProcessTimeWide(), __ATOMIC_RELAXED);
                __atomic_store_n(&sStamped[i], want, __ATOMIC_RELEASE);
            }
        }
    }
    return 0;
}

#define FRAMES 100

typedef struct {
    double gpuMs[FRAMES], vertexMs[FRAMES], wallMs[FRAMES], issueMs[FRAMES];
    int count, missed;
} Times;

static SceGxmContext *sCtx;
static unsigned int sFrameSerial;

static void end_scene(SceUInt64 begin, Times *t)
{
    const unsigned int value = ++sFrameSerial;
    SceGxmNotification v = {&sNotify[0], value}, f = {&sNotify[1], value};
    __atomic_store_n(&sWatchValue, value, __ATOMIC_RELEASE);
    const SceUInt64 end = sceKernelGetProcessTimeWide();
    const int err = sceGxmEndScene(sCtx, &v, &f);
    if (err < 0) fail("sceGxmEndScene", err);
    sceGxmNotificationWait(&f);
    /* A notification the watcher never sees must not hang the run: 100 ms is far beyond any frame. */
    while ((__atomic_load_n(&sStamped[0], __ATOMIC_ACQUIRE) != value || __atomic_load_n(&sStamped[1], __ATOMIC_ACQUIRE) != value) &&
           sceKernelGetProcessTimeWide() - end < 100000) {
    }
    if (__atomic_load_n(&sStamped[0], __ATOMIC_ACQUIRE) != value || __atomic_load_n(&sStamped[1], __ATOMIC_ACQUIRE) != value) {
        t->missed++;
        return;
    }
    const SceUInt64 vertexDone = __atomic_load_n(&sStamp[0], __ATOMIC_RELAXED), fragmentDone = __atomic_load_n(&sStamp[1], __ATOMIC_RELAXED);
    t->gpuMs[t->count] = fragmentDone > end ? (double)(fragmentDone - end) / 1000.0 : 0.0;
    t->vertexMs[t->count] = vertexDone > end ? (double)(vertexDone - end) / 1000.0 : 0.0;
    t->wallMs[t->count] = (double)(fragmentDone - begin) / 1000.0;
    t->issueMs[t->count] = (double)(end - begin) / 1000.0;
    t->count++;
}

static int cmp_double(const void *a, const void *b)
{
    const double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static double report(const char *name, Times *t)
{
    double sum = 0, vsum = 0, wsum = 0;
    if (t->count == 0) {
        say("p3replay: %s: no stamped frame (%d missed)\n", name, t->missed);
        return 0.0;
    }
    for (int i = 0; i < t->count; i++) {
        sum += t->gpuMs[i];
        vsum += t->vertexMs[i];
        wsum += t->wallMs[i];
    }
    qsort(t->gpuMs, (size_t)t->count, sizeof(double), cmp_double);
    say("p3replay: %s: %d frames (%d not stamped), GPU (end of scene to fragment done) mean %.3f ms median %.3f min %.3f max %.3f;"
        " vertex done mean %.3f ms; begin of scene to fragment done mean %.3f ms\n",
        name, t->count, t->missed, sum / t->count, t->gpuMs[t->count / 2], t->gpuMs[0], t->gpuMs[t->count - 1], vsum / t->count, wsum / t->count);
    return sum / t->count;
}

static void save_png(const char *name)
{
    char path[128];
    sceGxmFinish(sCtx);
    snprintf(path, sizeof path, DATA_DIR "/%s.png", name);
    /* The surface keeps its alpha because DATE reads it; the file is what the display scans out. */
    const int err = png_write_opaque(path, (const uint8_t *)sColourMem, WIDTH, HEIGHT, WIDTH * 4);
    say("p3replay: wrote %s (%d)\n", path, err);
    SceDisplayFrameBuf fb = {sizeof fb, sColourMem, WIDTH, SCE_DISPLAY_PIXELFORMAT_A8B8G8R8, WIDTH, HEIGHT};
    sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
}

/* What the readback holds: the non-zero pixel count and a few pixels (A8B8G8R8 words, so 0xAABBGGRR). */
static unsigned probe(const char *label)
{
    sceGxmFinish(sCtx);
    unsigned nonzero = 0;
    for (unsigned i = 0; i < WIDTH * HEIGHT; i++) nonzero += sColourMem[i] != 0u;
    say("p3replay: probe %s: %u non-zero pixels; (2,2) %08x (480,100) %08x (480,300) %08x (480,490) %08x (800,450) %08x\n", label, nonzero,
        (unsigned)sColourMem[2 * WIDTH + 2], (unsigned)sColourMem[100 * WIDTH + 480], (unsigned)sColourMem[300 * WIDTH + 480],
        (unsigned)sColourMem[490 * WIDTH + 480], (unsigned)sColourMem[450 * WIDTH + 800]);
    return nonzero;
}

/* ---- Programs ---- */

static SceGxmVertexProgram *sImVp, *sImSubtractVp, *sImAddedVp, *sProjectedVp;
static Program sMeshProg, sImProg, sImSubtractProg, sImAddedProg, sProjectedProg, sSeedProg, sDateProg;
static const SceGxmProgramParameter *sTex;
static unsigned sTexUnit; /* sTex's */
static SceGxmFragmentProgram *sSeedFp, *sDateFp;
/* P3GXM_HAZE_LOWRES (haze_scene, draw_haze): the group's program on the haze target and the composite's. */
static SceGxmFragmentProgram *sHazeFp, *sHazeAddFp, *sHazeCompositeFp;
/* The same for a segment of layers blended Cd - Cs * As: their sum on the target, and the sum taken off the frame. */
static SceGxmFragmentProgram *sHazeSumFp, *sHazeSubtractFp;
/* mesh_program_source's programs by switches; vp NULL for a set no draw takes */
static struct {
    Program program;
    SceGxmVertexProgram *vp;
    const SceGxmProgramParameter *u;
} sMeshPrograms[MESH_PROGRAMS];

/* fragment_source's programs, and the uniforms each has (NULL: none). */
typedef struct {
    Program program;
    GxmFragmentParameters uniforms;
    const SceGxmProgramParameter *stampTex; /* fused_source's: the stamp's texture */
} FragmentVariant;
static FragmentVariant sFragment[FRAGMENT_VARIANTS];
/* fused_source's programs by P3GXM_FUSE mode and layer variant, built for the mode in use (build_fused); and their vertex program. */
static FragmentVariant sFused[FUSE_MODES][FUSED_VARIANTS];
static Program sFusedVertexProg;
static SceGxmVertexProgram *sFusedVp;
/* kDualSource's programs; stampTex is the dual texture. */
static FragmentVariant sDual[DUAL_KINDS][2];
static SceGxmFragmentProgram *sDualFp[DUAL_KINDS][2];
/* kFlashSource's program, whose flash takes the fog colour's place in the uniforms. */
static FragmentVariant sFlash;
static SceGxmFragmentProgram *sFlashFp;
static Program sTwiceProg; /* kTwiceSource's */
static SceGxmFragmentProgram *sTwiceFp;

#define BLENDS 13
#define BLEND_HAZE_SUM 10 /* Cs * As + Cd, the alpha kept: a layer added up on the haze target */

static SceGxmBlendInfo blend_info(uint8_t blend, uint8_t mask)
{
    /* The Draw.blend table; the subtractive ones as the GL back half draws GS SUB (p4gl_gsblend.h): REVERSE_SUBTRACT, Cd - src. */
    static const SceGxmBlendFactor src[BLENDS] = {SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
        SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_DST_ALPHA, SCE_GXM_BLEND_FACTOR_DST_ALPHA,
        SCE_GXM_BLEND_FACTOR_DST_ALPHA, SCE_GXM_BLEND_FACTOR_ZERO, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
        SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ONE};
    static const SceGxmBlendFactor dst[BLENDS] = {SCE_GXM_BLEND_FACTOR_ZERO, SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_ONE,
        SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA,
        SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ONE,
        SCE_GXM_BLEND_FACTOR_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_DST_ALPHA};
    const SceGxmBlendFunc func = blend == 0 ? SCE_GXM_BLEND_FUNC_NONE
                               : blend == 4 || blend == 5 || blend == 9 ? SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT
                               : blend == 11 || blend == 12 ? SCE_GXM_BLEND_FUNC_SUBTRACT : SCE_GXM_BLEND_FUNC_ADD;
    /* The GS writes the source alpha whatever the blend: ONE, ZERO on alpha. */
    const SceGxmBlendInfo info = {mask, func, blend ? SCE_GXM_BLEND_FUNC_ADD : SCE_GXM_BLEND_FUNC_NONE,
                                  src[blend], dst[blend], blend == BLEND_HAZE_SUM ? SCE_GXM_BLEND_FACTOR_ZERO : SCE_GXM_BLEND_FACTOR_ONE,
                                  blend == BLEND_HAZE_SUM ? SCE_GXM_BLEND_FACTOR_ONE : SCE_GXM_BLEND_FACTOR_ZERO};
    return info;
}

/* A program that writes the outputs of every MV_FOG_ADDED one a variant may follow. */
static const Program *added_fog_program(void) { return &sMeshPrograms[MV_LIT | MV_FOG | MV_FOG_ADDED].program; }

/* Draw d takes its fog from the vertex program: not one with two textures (no program), nor one writing alpha alone. */
static int fog_added(const Draw *d) { return d->fogAdded && !d->dual && d->mask != SCE_GXM_COLOR_MASK_A && textured(&d->texture); }

/* Draw d divides its colour by the w beside it: one with no texture is flat on the screen (gxm_gouraud_project), and an Im draw like any other. */
static int projects_texture(const Draw *d) { return d->projected && textured(&d->texture); }

/* The program whose outputs draw d's fragment programs read. */
static const Program *program_before(const Draw *d)
{
    if (projects_texture(d)) return &sProjectedProg;
    return fog_added(d) ? added_fog_program() : d->kind == MESH && !d->rays ? &sMeshProg : &sImProg;
}

static SceGxmFragmentProgram *sBlended[FRAGMENT_VARIANTS][3][BLENDS][16];
static SceGxmFragmentProgram *blended_with(unsigned variant, const Program *vp, uint8_t blend, uint8_t mask)
{
    SceGxmFragmentProgram **at = &sBlended[variant][vp == &sMeshProg ? 1 : vp == added_fog_program() ? 2 : 0][blend % BLENDS][mask & 15u];
    const SceGxmBlendInfo info = blend_info(blend, mask);
    if (*at == NULL) *at = fragment_program(&sFragment[variant].program, vp, &info);
    return *at;
}

/* A fused pair's program, blended as its layer is with the source alpha, which holds the stamp's, in place of the destination's:
 * Cd - Cs * Ad, (Cs - Cd) * Ad + Cd and Cs * Ad + Cd (Draw.blend 5, 6, 7) become 4, 1 and 2. */
static SceGxmFragmentProgram *sFusedBlended[FUSE_MODES][FUSED_VARIANTS][3];
static SceGxmFragmentProgram *fused_with(unsigned mode, unsigned variant, uint8_t blend, uint8_t mask)
{
    const uint8_t bySource = blend == 5 ? 4 : blend == 6 ? 1 : 2;
    SceGxmFragmentProgram **at = &sFusedBlended[mode][variant][blend - 5];
    const SceGxmBlendInfo info = blend_info(bySource, mask);
    if (*at == NULL) *at = fragment_program(&sFused[mode][variant].program, &sFusedVertexProg, &info);
    return *at;
}

static void attribute(SceGxmVertexAttribute *a, const Program *p, const char *name, unsigned short offset, SceGxmAttributeFormat format, unsigned char count)
{
    a->streamIndex = 0;
    a->offset = offset;
    a->format = format;
    a->componentCount = count;
    a->regIndex = (unsigned short)sceGxmProgramParameterGetResourceIndex(param(p->gxp, name));
}

static void build_fragment_variants(void)
{
    for (unsigned v = 0; v < FRAGMENT_VARIANTS; v++) {
        if (!fragment_variant_built(v)) continue;
        const unsigned test = v >> FP_TEST_SHIFT;
        char name[48];
        snprintf(name, sizeof name, "fp%s%s%s%s%s", v & FP_TEXTURE ? "-tex" : "", v & FP_PROJECTED ? "-projected" : v & FP_FOG_ADDED ? "-fog-added" : v & FP_FOG ? "-fog" : "", v & FP_FIX ? "-fix" : "", v & FP_SUBTRACT ? "-subtract" : "",
                 test == TEST_KEEP_PASSING ? "-keep-passing" : test == TEST_KEEP_FAILING ? "-keep-failing" : "");
        FragmentVariant *f = &sFragment[v];
        if (!program(name, fragment_source(v), 1, &f->program)) fail("fragment variant", (int)v);
        f->uniforms.fogColour = v & FP_FOG ? param(f->program.gxp, "fogColour") : NULL;
        f->uniforms.test = test != TEST_NONE ? param(f->program.gxp, "test") : NULL;
        f->uniforms.fix = v & FP_FIX ? param(f->program.gxp, "fix") : NULL;
        if (!(v & FP_TEXTURE)) continue;
        /* draw_pass binds the texture before it picks the program: every textured variant must sample it from the same unit */
        const SceGxmProgramParameter *tex = param(f->program.gxp, "tex");
        if (sTex == NULL && tex != NULL) sTex = tex, sTexUnit = sceGxmProgramParameterGetResourceIndex(tex);
        if (tex == NULL || sceGxmProgramParameterGetResourceIndex(tex) != sceGxmProgramParameterGetResourceIndex(sTex)) fail("fragment variant's texture unit", (int)v);
    }
}

static void build_dual(int kind, int fog)
{
    FragmentVariant *f = &sDual[kind][fog];
    char name[24];
    snprintf(name, sizeof name, "dual-%s%s", kind == DUAL_OVER ? "over" : "add", fog ? "-fog" : "");
    if (!program(name, kDualSource[kind][fog], 1, &f->program)) fail("dual shader", kind);
    f->uniforms.fogColour = fog ? param(f->program.gxp, "fogColour") : NULL;
    f->stampTex = param(f->program.gxp, "dualTex");
    const SceGxmProgramParameter *tex = param(f->program.gxp, "tex");
    if (f->stampTex == NULL || tex == NULL || sceGxmProgramParameterGetResourceIndex(tex) != sTexUnit ||
        sceGxmProgramParameterGetResourceIndex(f->stampTex) == sTexUnit)
        fail("dual program's texture units", kind);
    const SceGxmBlendInfo opaque = blend_info(0, SCE_GXM_COLOR_MASK_ALL);
    sDualFp[kind][fog] = fragment_program(&f->program, &sMeshPrograms[MV_DUAL | MV_LIT | (fog ? MV_FOG : 0)].program, &opaque);
}

/* fused_source's programs for one P3GXM_FUSE mode, every layer variant (a layer has no test), and once their vertex program. The stamp's
 * texture takes its own unit: draw_pass binds it after the layer's, which a variant with no texture of its own does not sample. */
static void build_fused(unsigned mode)
{
    if (sFused[mode][0].program.gxp != NULL) return;
    if (sFusedVp == NULL) {
        if (!program("fused-vertex", kFusedVertexSource, 0, &sFusedVertexProg)) fail("fused vertex program", 0);
        SceGxmVertexAttribute a[6];
        attribute(&a[0], &sFusedVertexProg, "position", 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4);
        attribute(&a[1], &sFusedVertexProg, "colour", 16, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4);
        attribute(&a[2], &sFusedVertexProg, "uv", 32, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2);
        attribute(&a[3], &sFusedVertexProg, "fog", 40, SCE_GXM_ATTRIBUTE_FORMAT_F32, 1);
        attribute(&a[4], &sFusedVertexProg, "stampColour", 16, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4);
        attribute(&a[5], &sFusedVertexProg, "stampUv", 32, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2);
        a[4].streamIndex = a[5].streamIndex = 1;
        const SceGxmVertexStream streams[2] = {{sizeof(ImVertex), SCE_GXM_INDEX_SOURCE_INDEX_16BIT}, {sizeof(ImVertex), SCE_GXM_INDEX_SOURCE_INDEX_16BIT}};
        const int err = sceGxmShaderPatcherCreateVertexProgram(sPatcher, sFusedVertexProg.id, a, 6, streams, 2, &sFusedVp);
        if (err < 0) fail("fused vertex program", err);
    }
    if (sFlashFp == NULL) {
        if (!program("flash", kFlashSource, 1, &sFlash.program)) fail("flash shader", 0);
        sFlash.uniforms.fogColour = param(sFlash.program.gxp, "flash");
        sFlash.stampTex = param(sFlash.program.gxp, "stampTex");
        const SceGxmProgramParameter *tex = param(sFlash.program.gxp, "tex");
        if (sFlash.stampTex == NULL || tex == NULL || sceGxmProgramParameterGetResourceIndex(tex) != sTexUnit ||
            sceGxmProgramParameterGetResourceIndex(sFlash.stampTex) == sTexUnit)
            fail("flash program's texture units", 0);
        const SceGxmBlendInfo add = blend_info(3, SCE_GXM_COLOR_MASK_ALL);
        sFlashFp = fragment_program(&sFlash.program, &sFusedVertexProg, &add);
    }
    if (sTwiceFp == NULL) {
        if (!program("twice", kTwiceSource, 1, &sTwiceProg)) fail("twice shader", 0);
        const SceGxmProgramParameter *tex = param(sTwiceProg.gxp, "tex");
        if (tex == NULL || sceGxmProgramParameterGetResourceIndex(tex) != sTexUnit) fail("twice program's texture unit", 0);
        const SceGxmBlendInfo info = {SCE_GXM_COLOR_MASK_ALL, SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FACTOR_ONE,
                                      SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO};
        sTwiceFp = fragment_program(&sTwiceProg, &sImProg, &info);
    }
    static const char *modes[FUSE_MODES] = {"off", "raw", "round", "floor"};
    for (unsigned v = 0; v < FUSED_VARIANTS; v++) {
        char name[48];
        snprintf(name, sizeof name, "fused-%s%s%s%s", modes[mode], v & FP_TEXTURE ? "-tex" : "", v & FP_FOG ? "-fog" : "", v & FP_FIX ? "-fix" : "");
        FragmentVariant *f = &sFused[mode][v];
        if (!program(name, fused_source(mode, v), 1, &f->program)) fail("fused variant", (int)v);
        f->uniforms.fogColour = v & FP_FOG ? param(f->program.gxp, "fogColour") : NULL;
        f->uniforms.fix = v & FP_FIX ? param(f->program.gxp, "fix") : NULL;
        f->stampTex = param(f->program.gxp, "stampTex");
        const SceGxmProgramParameter *tex = v & FP_TEXTURE ? param(f->program.gxp, "tex") : NULL;
        if (f->stampTex == NULL || (tex != NULL && sceGxmProgramParameterGetResourceIndex(tex) != sceGxmProgramParameterGetResourceIndex(sTex)) ||
            (tex != NULL && sceGxmProgramParameterGetResourceIndex(f->stampTex) == sceGxmProgramParameterGetResourceIndex(sTex)))
            fail("fused variant's texture units", (int)v);
    }
}

/* The MeshVertex attributes p reads: a mesh program that does not light, skin or read one of the UV sets has no parameter for them. */
static SceGxmVertexProgram *mesh_vertex_program(const Program *p)
{
    static const struct {
        const char *name;
        unsigned short offset;
        SceGxmAttributeFormat format;
        unsigned char count;
    } kLayout[] = {
        {"position", 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3},  {"normal", 12, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3},
        {"uv", 24, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2},       {"prelit", 32, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4},
        {"boneIndex", 36, SCE_GXM_ATTRIBUTE_FORMAT_U8, 4}, {"boneWeight", 40, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4},
        {"uv2", 56, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2},
    };
    SceGxmVertexAttribute attributes[7];
    unsigned count = 0;
    for (unsigned a = 0; a < 7; a++) {
        const SceGxmProgramParameter *found = sceGxmProgramFindParameterByName(p->gxp, kLayout[a].name);
        if (found == NULL) continue;
        attributes[count++] = (SceGxmVertexAttribute){0, kLayout[a].offset, kLayout[a].format, kLayout[a].count,
                                                      (unsigned short)sceGxmProgramParameterGetResourceIndex(found)};
    }
    const SceGxmVertexStream stream = {sizeof(MeshVertex), SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    SceGxmVertexProgram *vp = NULL;
    const int err = sceGxmShaderPatcherCreateVertexProgram(sPatcher, p->id, attributes, count, &stream, 1, &vp);
    if (err < 0) fail("mesh vertex program", err);
    return vp;
}

static SceGxmVertexProgram *im_vertex_program(const Program *p)
{
    SceGxmVertexAttribute im[4];
    attribute(&im[0], p, "position", 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4);
    attribute(&im[1], p, "colour", 16, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4);
    attribute(&im[2], p, "uv", 32, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2);
    attribute(&im[3], p, "fog", 40, SCE_GXM_ATTRIBUTE_FORMAT_F32, 1);
    const SceGxmVertexStream stream = {sizeof(ImVertex), SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    SceGxmVertexProgram *vp = NULL;
    const int err = sceGxmShaderPatcherCreateVertexProgram(sPatcher, p->id, im, 4, &stream, 1, &vp);
    if (err < 0) fail("im vertex program", err);
    return vp;
}

static void build_mesh_programs(void)
{
    for (unsigned s = 0; s < MESH_PROGRAMS; s++) {
        if (!(s & MV_SKINNED) && mesh_weights(s) != 1u) continue;
        if ((s & MV_DUAL) && (s & (MV_SKINNED | MV_UV2))) continue;
        if ((s & MV_FOG_ADDED) && ((s & (MV_SKINNED | MV_UV2 | MV_DUAL)) || !(s & MV_FOG))) continue;
        if ((s & MV_ENV) && (s & (MV_UV2 | MV_DUAL | MV_FOG_ADDED))) continue;
        char name[64], weights[2] = {0};
        if ((s & MV_SKINNED) && mesh_weights(s) < 4u) weights[0] = (char)('0' + mesh_weights(s));
        snprintf(name, sizeof name, "mesh-%s%s%s%s%s%s%s", s & MV_SKINNED ? "skinned" : "rigid", weights, s & MV_LIT ? "-lit" : "",
                 s & MV_FOG_ADDED ? "-fog-added" : s & MV_FOG ? "-fog" : "", s & MV_UV2 ? "-uv2" : "", s & MV_DUAL ? "-dual" : "", s & MV_ENV ? "-env" : "");
        if (!program(name, mesh_program_source(s), 0, &sMeshPrograms[s].program)) fail("mesh program", (int)s);
        sMeshPrograms[s].vp = mesh_vertex_program(&sMeshPrograms[s].program);
        sMeshPrograms[s].u = param(sMeshPrograms[s].program.gxp, "u");
    }
}

/* P3GXM_HAZE_LOWRES: P in RGB as the draws blend it, (Cs - Cd) * As + Cd, and T in alpha, Ad * (1 - As); the composite Cs + Cd * As over
 * RGB, the frame's alpha left to restore_alpha. */
static const SceGxmBlendInfo kHazeLayer = {SCE_GXM_COLOR_MASK_ALL, SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
                                           SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_ZERO, SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA};

/* P3GXM_HAZE_FUSED: a fused layer variant's program with the haze target's blend. */
static SceGxmFragmentProgram *sFusedHaze[FUSED_VARIANTS];
static SceGxmFragmentProgram *fused_haze_fp(unsigned variant)
{
    if (sFusedHaze[variant] == NULL) sFusedHaze[variant] = fragment_program(&sFused[sFuse][variant].program, &sFusedVertexProg, &kHazeLayer);
    return sFusedHaze[variant];
}

static void build_haze(void)
{
    sHazeFp = fragment_program(&sFragment[FP_TEXTURE].program, &sImProg, &kHazeLayer);
    const SceGxmBlendInfo add = {SCE_GXM_COLOR_MASK_ALL, SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
                                 SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO, SCE_GXM_BLEND_FACTOR_ONE};
    sHazeAddFp = fragment_program(&sFragment[FP_TEXTURE].program, &sImProg, &add);
    const SceGxmBlendInfo composite = {SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B, SCE_GXM_BLEND_FUNC_ADD,
                                       SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_ONE,
                                       SCE_GXM_BLEND_FACTOR_ZERO};
    sHazeCompositeFp = fragment_program(&sFragment[FP_TEXTURE].program, &sImProg, &composite);
    sHazeSumFp = fragment_program(&sFragment[FP_TEXTURE | FP_SUBTRACT].program, &sImProg, &add);
    sHazeSubtractFp = blended_with(FP_TEXTURE, &sImProg, 9, SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B);
}

/* Every program a mesh layer can ask for (mesh_may_layer), made at the start: the patcher takes too long inside a frame. */
static void build_haze_meshes(void)
{
    static const uint8_t mesh[] = {0, FP_TEXTURE, FP_FOG, FP_TEXTURE | FP_FOG}, im[] = {0, FP_TEXTURE, FP_TEXTURE | FP_PROJECTED};
    for (unsigned k = 0; k < sizeof mesh; k++) blended_with(mesh[k], &sMeshProg, BLEND_HAZE_SUM, SCE_GXM_COLOR_MASK_ALL);
    for (unsigned k = 0; k < sizeof im; k++) blended_with(im[k], im[k] & FP_PROJECTED ? &sProjectedProg : &sImProg, BLEND_HAZE_SUM, SCE_GXM_COLOR_MASK_ALL);
    blended_with(FP_TEXTURE | FP_FOG_ADDED, added_fog_program(), BLEND_HAZE_SUM, SCE_GXM_COLOR_MASK_ALL);
}

static void build_programs(void)
{
    say("p3replay: mesh program: %s (%u bones, uniform buffer 0)\n", kMeshVariants[0].name, MAX_BONES);
    char meshName[48];
    snprintf(meshName, sizeof meshName, "mesh-%s", kMeshVariants[0].name);
    if (!program(meshName, mesh_source(0), 0, &sMeshProg) || !program("im", kImSource, 0, &sImProg) || !program("im-subtract", kImSubtractSource, 0, &sImSubtractProg) ||
        !program("im-added", kImAddedSource, 0, &sImAddedProg) ||
        !program("projected", kProjectedSource, 0, &sProjectedProg)) fail("shaders", 0);
    build_mesh_programs();
    build_fragment_variants();
    for (int fog = 0; fog < 2; fog++) {
        build_dual(DUAL_OVER, fog);
        build_dual(DUAL_ADD, fog);
    }
    sImVp = im_vertex_program(&sImProg);
    sImSubtractVp = im_vertex_program(&sImSubtractProg);
    sImAddedVp = im_vertex_program(&sImAddedProg);
    sProjectedVp = im_vertex_program(&sProjectedProg);
    if (program("seed", kSeedSource, 1, &sSeedProg)) sSeedFp = fragment_program(&sSeedProg, &sImProg, NULL);
    if (program("date", kDateSource, 1, &sDateProg)) sDateFp = fragment_program(&sDateProg, &sMeshProg, NULL);

    if (sFuse != FUSE_OFF) build_fused((unsigned)sFuse);
    if (sHazeLowres) build_haze();
    if (sHazeLowres && P3GXM_HAZE_MESHES) build_haze_meshes();
}

/* The mesh program for a draw's uniforms, decided as the generic program decides them (mesh_source), less what cannot show: a draw writing
 * alpha alone needs no colour, and a black material (a flat shadow) makes any vertex colour black. The vertex alpha is the prelit one
 * times the material's in every program. */
static void assign_mesh_program(Draw *d)
{
    if (d->rays) {
        d->vp = projects_texture(d) ? sProjectedVp : sImVp;
        d->uniforms = NULL;
        return;
    }
    const int alphaAlone = d->mask == SCE_GXM_COLOR_MASK_A;
    const int black = d->u[36] == 0.0f && d->u[37] == 0.0f && d->u[38] == 0.0f;
    const int coloured = !alphaAlone && !black;
    const unsigned lit = coloured && d->u[19] > 0.5f ? MV_LIT : 0u;
    const unsigned skin = d->weights == 0 ? 0u : MV_SKINNED | (d->weights - 1u) << MV_WEIGHTS_SHIFT;
    const unsigned fog = !alphaAlone && d->u[42] > 0.5f ? MV_FOG : 0u;
    const unsigned s = d->u[59] > 0.0f ? skin | lit | fog | MV_ENV : skin | lit | fog |
                       (d->u[58] > 0.5f ? MV_UV2 : 0u) | (d->dual ? MV_DUAL : 0u) | (fog_added(d) ? MV_FOG_ADDED : 0u);
    d->vp = sMeshPrograms[s].vp;
    d->uniforms = sMeshPrograms[s].u;
}

static int haze_solid_kind(const Draw *d)
{
    const GxmHazeDraw draw = {d->pass == 0, d->kind == CLEAR, d->depthWrite, d->testMode != ALPHA_TEST_OFF};
    return gxm_haze_solid(&draw);
}

/* Each draw's programs: its mesh program (assign_mesh_program), and its fragment programs: the variant with what it uses, blended and
 * masked as it draws. A clear has the white texture, no fog, FIX 1 and no test: the vertex colour alone. */
static void assign_programs(void)
{
    for (unsigned i = 0; i < sDrawCount; i++) {
        Draw *d = &sDraws[i];
        const Program *vp = program_before(d);
        if (d->kind == MESH) assign_mesh_program(d);
        else d->vp = fog_added(d) ? sImAddedVp : sImVp;
        const unsigned colours = d->mask == SCE_GXM_COLOR_MASK_A ? 0u : (fog_added(d) ? FP_FOG_ADDED : d->fog ? FP_FOG : 0u) | (d->fix != 1.0f ? FP_FIX : 0u);
        const unsigned features = (textured(&d->texture) ? FP_TEXTURE : 0u) | (projects_texture(d) ? FP_PROJECTED : 0u) | colours | (d->kind == IM3D && d->blend == 4 ? FP_SUBTRACT : 0u); /* fog and FIX touch RGB alone */
        d->variant[0] = (uint8_t)(features | (d->testMode == ALPHA_TEST_OFF ? TEST_NONE : TEST_KEEP_PASSING) << FP_TEST_SHIFT);
        d->variant[1] = (uint8_t)(features | TEST_KEEP_FAILING << FP_TEST_SHIFT);
        if (d->variant[0] == FP_SUBTRACT_SCALED) d->vp = sImSubtractVp;
        d->fp[0] = blended_with(d->variant[0], vp, d->blend, d->mask);
        if (d->testMode == ALPHA_TEST_TWO_PASS)
            d->fp[1] = blended_with(d->variant[1], vp, d->blend, d->failRgbOnly ? (d->mask & (SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B)) : d->mask);
        if (haze_solid_kind(d) == GXM_HAZE_TESTED) blended_with(d->variant[0], vp, 0, SCE_GXM_COLOR_MASK_NONE); /* haze_solids */
        if (d->pairGroup != NULL) { /* the depth's program is the passing half's own: another may round an alpha across the threshold */
            d->pairVariant[0] = (uint8_t)features;
            d->pairVariant[1] = d->variant[0];
            d->pairFp[0] = blended_with(d->pairVariant[0], vp, d->blend, d->mask);
            d->pairFp[1] = blended_with(d->pairVariant[1], vp, 0, SCE_GXM_COLOR_MASK_NONE);
        }
        /* The layer's As: the texel's alpha times the vertex colour's (fog and FIX touch RGB alone), the vertex colour's when every texel's is 1. */
        if (d->clip == CLIP_LAYER) d->fill = blended_with(d->textureOpaque ? 0u : FP_TEXTURE, vp, 0, SCE_GXM_COLOR_MASK_A);
        /* The cut draw's own program writing alpha alone, blending off: the alpha it writes, whatever the blend. */
        if (d->restoreAlpha) d->fill = blended_with(d->variant[0], vp, 0, SCE_GXM_COLOR_MASK_A);
        if (d->fused == FUSED_LAYER && sFuse != FUSE_OFF) fused_with((unsigned)sFuse, d->variant[0], d->blend, d->mask);
    }
}

/* The mesh draws per mesh program, by switches (MV_*; "generic": the generic program), as gpu-model.py's MESH_INSTRUCTIONS keys them. */
static void say_mesh_programs(const char *who)
{
    unsigned draws[MESH_PROGRAMS + 1] = {0};
    for (unsigned i = 0; i < sDrawCount; i++) {
        if (sDraws[i].kind != MESH || sDraws[i].rays) continue;
        unsigned s = 0;
        while (s < MESH_PROGRAMS && sMeshPrograms[s].vp != sDraws[i].vp) s++;
        draws[s]++;
    }
    char line[512];
    int used = snprintf(line, sizeof line, "generic %u", draws[MESH_PROGRAMS]);
    for (unsigned s = 0; s < MESH_PROGRAMS; s++)
        if (draws[s] != 0 && used < (int)sizeof line) used += snprintf(line + used, sizeof line - (size_t)used, ", %02x %u", s, draws[s]);
    say("%s: mesh draws per mesh program: %s\n", who, line);
}

/* The index pool's bytes in use (spans with their headers), and its buckets by how bucket_indices keeps them. */
static void say_index_pool(const char *who)
{
    size_t used = 0, copies = 0, reordered = 0;
    for (int b = 0; b < sIndexPool.count; b++) {
        used += sIndexPool.block[b].size;
        for (const Span *s = sIndexPool.block[b].free; s != NULL; s = s->next) used -= s->size;
    }
    enum { UNDRAWN, FIRST, REORDERED };
    unsigned count[3] = {0}, copied = 0;
    for (int slot = 0; slot < MAX_ASSETS; slot++) {
        if (sMeshBuckets[slot] == NULL) continue;
        for (uint32_t b = 0; b <= sGeometry[slot].head->materialCount; b++) {
            const Bucket *k = &sMeshBuckets[slot][b];
            count[k->order.reordered != NULL ? REORDERED : k->order.first != NULL ? FIRST : UNDRAWN]++;
            if (k->order.reordered != NULL) reordered += ((const Span *)((const uint8_t *)k->order.reordered - SPAN_HEADER))->size;
            if (k->asRecorded == NULL) continue;
            copied++;
            copies += ((const Span *)((const uint8_t *)k->asRecorded - SPAN_HEADER))->size;
        }
    }
    say("%s: index pool: %u bytes in use, %u of them in %u RW-order copies, %u in reordered ones; buckets %u reordered, %u in their first order, "
        "%u not drawn\n", who, (unsigned)used, (unsigned)copies, copied, (unsigned)reordered, count[REORDERED], count[FIRST], count[UNDRAWN]);
}

/* ---- The frame ---- */

/* The frame's GPU-visible copies (Im arrays, palettes, quads), one ring per context: frame F fills its context's from the start while the
 * GPU may still read frame F - 1's in the other. The replay uses context 0 only. */
#define RING_SIZE (4 * 1024 * 1024)
static uint8_t *sRing[CONTEXTS];

/* NULL when the frame's ring has no room left: the caller leaves out what it was for. */
static void *ring_reserve(SceSize *used, SceSize size)
{
    void *p = gxm_ring_reserve(sRing[sFrameContext], RING_SIZE, used, size);
    static int told;
    if (p == NULL && !told++)
        say("p3gxm: frame %u needs more than its ring of %u KiB (%u taken, %u bytes asked): draws are left out\n", sBuildSerial, RING_SIZE / 1024u,
            (unsigned)*used, (unsigned)size);
    return p;
}

static void *ring(SceSize *used, const void *src, SceSize size)
{
    void *p = ring_reserve(used, size);
    if (p != NULL) memcpy(p, src, size);
    return p;
}

/* The vertices of an Im draw that `count` indices name, and those indices, in the ring. */
typedef struct { const ImVertex *vertices; const uint16_t *indices; } ImCopy;

static ImCopy ring_named(SceSize *used, const Draw *d, const uint16_t *indices, uint32_t count)
{
    const GxmVertexSpan span = gxm_vertex_span(indices, count);
    const ImVertex *vertices = ring(used, (const ImVertex *)d->vertices + span.first, span.count * sizeof(ImVertex));
    uint16_t *own = vertices != NULL ? ring_reserve(used, count * sizeof *own) : NULL;
    if (own != NULL) gxm_span_indices(own, indices, count, span);
    return (ImCopy){vertices, own};
}

enum { DATE_STENCIL, DATE_NATIVE };

static GxmState sState;

static void set_depth(int test, int write)
{
    gxm_want_raster(&sState, GXM_RASTER_DEPTH_FUNC | GXM_RASTER_DEPTH_WRITE,
                    (uint32_t)(test ? SCE_GXM_DEPTH_FUNC_LESS_EQUAL : SCE_GXM_DEPTH_FUNC_ALWAYS) |
                        (uint32_t)(write ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED));
}

static unsigned sLimit = ~0u; /* the probe replays only the draws below this index */
/* The bench's sweep (p3gxm_bench): the draws below this index, drawn as the whole frame draws them (fused, the haze group at its size, cut
 * as when every draw is drawn), so the GPU time of each prefix is the shipped frame's up to that draw. */
static unsigned sStop = ~0u;

static unsigned drawn_end(void)
{
    const unsigned end = sLimit < sStop ? sLimit : sStop;
    return end < sDrawCount ? end : sDrawCount;
}
static unsigned sHazeFirst, sHazeEnd; /* P3GXM_HAZE_LOWRES: this frame's haze group, or from its first segment to its last (find_haze); empty
                                       * when sHazeEnd <= sHazeFirst */
/* P3GXM_HAZE_LOWRES: smoke drawn on one slot of the haze target and composited at its first draw's place: the draws from first to end whose
 * Draw.segment names it. Those from first to solidEnd have no other draw of the main target between them; past it only draws that
 * do to the frame what they do (hazejoin.h). */
typedef struct {
    unsigned first, solidEnd, end, count, runs;
    float pixels, area, fine; /* its draws' on-screen pixels, a cut one's inside its cells; its triangles' area and the finer than the target's (haze_area) */
    float row[HAZE_ROWS][2];  /* the composite's x0 and x1 in each row, empty when x1 <= x0 */
    float redrawnMost;        /* no more of its pixels are drawn again than these (haze_redrawn) */
    int depth;                /* its layers meet the solids' depth on the haze target, and the composite is all the main target gets (haze_solids) */
    float far;                /* its farthest layer's depth (haze_depth) */
    unsigned meshes;          /* its layers that are meshes: it is then drawn against the solids' depth (gxm_haze_ended) */
    unsigned solidsFrom;      /* the first draw whose depth its layers can meet (haze_solids_from) */
} HazeSegment;
static HazeSegment sSegments[HAZE_SEGMENTS];
static unsigned sSegmentCount;
static int sHazeFused;                /* P3GXM_HAZE_FUSED: the group is fused pairs, drawn at FUSED_HAZE_SCALE over sHazeBox */
static uint16_t sHazeBox[4];          /* the fused group's bounding box in pixels */
static unsigned sSkipBlend, sSkipKind; /* replay variants: Draw.blend and Draw.kind bits whose draws are left out */

/* Probe overrides: replay only draw 0 (the frame-start clear) and `only`, with that draw's state changed. fp[0] serves Im draws, fp[1] meshes;
 * an override program has no uniforms. cull is a SceGxmCullMode plus 1 (0: as recorded). */
static struct {
    unsigned only;
    int depthAlways, cull;
    SceGxmFragmentProgram *fp[2];
} sOv = {~0u, 0, 0, {NULL, NULL}};

static void override_state(unsigned i)
{
    if (i != sOv.only) return;
    if (sOv.depthAlways) set_depth(0, 0);
    if (sOv.cull) gxm_want_raster(&sState, GXM_RASTER_CULL, (SceGxmCullMode)(sOv.cull - 1));
}

static SceGxmFragmentProgram *override_fp(unsigned i, const Draw *d)
{
    return i == sOv.only ? sOv.fp[d->kind == MESH] : NULL;
}


/* The uniforms of draw d's fragment program, of the draw (half 0) or of a two-pass test's failing half (1). The passing half keeps alpha >=
 * the threshold; the failing half keeps alpha <= the float just below it, so every alpha lands in exactly one half. */
static void variant_uniforms(const FragmentVariant *v, const Draw *d, int half)
{
    if (v->uniforms.fogColour == NULL && v->uniforms.test == NULL && v->uniforms.fix == NULL) return;
    sState.fragmentParameters = &v->uniforms;
    memcpy(sState.want.fragment, d->fogColour, sizeof d->fogColour);
    sState.want.fragment[4] = half == 0 ? d->alphaThreshold : nextafterf(d->alphaThreshold, -INFINITY);
    sState.want.fragment[5] = d->fix;
}

static void fragment_uniforms(const Draw *d, int half) { variant_uniforms(&sFragment[d->variant[half]], d, half); }

/* The GPU cost bench's switches (p3gxm_bench): each isolates one mechanism of the draw walk. All zero is the frame as recorded. */
static struct {
    const SceGxmTexture *texture; /* per draw index, in place of Draw.texture; NULL: as recorded */
    int fp;                       /* every draw's fragment program, a variant with no uniforms, plus 1; 0: as recorded */
    int noBlend, oneTestPass, noDepth, noTargetScenes;
    int mapsApart;                /* a scene for each shadow map */
    int hazeFull, hazeNoDepth;    /* the haze at full size; no segment drawn against the solids' depth */
    int twin;                     /* fp drawn by one program (0), or by it and its twin in turn (TWIN_RECORDED, TWIN_EVERY_DRAW) */
    unsigned scenes;              /* this frame's scenes */
    unsigned programs;            /* this frame's changes of the fragment program from one draw to the next, and the last one */
    const SceGxmFragmentProgram *lastProgram;
    double fragments, area;       /* this frame's covered pixels (sum of triangle areas, not clipped), and the current draw's */
} sBench;
/* The switches inside code the game runs too: the replay app alone is built with them (its CMakeLists.txt). */
#if P3GXM_BENCH
#define BENCH_ASKS(name) sBench.name
#else
#define BENCH_ASKS(name) 0
#endif
enum { TWIN_NONE, TWIN_RECORDED, TWIN_EVERY_DRAW };
/* sFragment's place, one no draw takes, for the textured program built a second time: the same instructions at another address. */
#define FP_TWIN (FP_TEXTURE | FP_FIX | FP_SUBTRACT)
static float sDrawArea[MAX_DRAWS];

/* The bench and P3VITA_DIAG=gpu: the sceGxmDraw calls, and all the calls to the context (state, uniforms, draws, scenes, the flip), summed
 * until read. */
static int sCounting;
static struct { unsigned draws, calls; } sGxmCount;

/* Indices live in sIndexPool (the mesh index blocks, the quads all cells share) or the frame ring (Im, quads, a mesh whose geometry has no
 * index block). A pointer anywhere else, such as newlib's heap, is unmapped for the GPU:
 * its MMU faults and the whole Vita hangs (seen on hardware). Such a draw is left out, as is one the ring had no room for. */
static void gxm_draw(SceGxmPrimitiveType primitive, const void *indices, unsigned count)
{
    const uint8_t *at = indices;
    const int inRing = at >= sRing[sFrameContext] && at + count * 2u <= sRing[sFrameContext] + RING_SIZE;
    if (sState.want.stream[0] == NULL || (!inRing && !pool_holds(&sIndexPool, at, count * 2u))) {
        static int told;
        if (!told++) say("p3gxm: frame %u: a draw without its vertices or indices in GPU memory (%p) is left out\n", sBuildSerial, indices);
        return;
    }
#if P3GXM_AUDIT
    if ((freed_span(&sFreed[0], at) || freed_span(&sFreed[1], at) || freed_span(&sQuarantine, at)) && sAuditTrips++ < 20)
        say("p3gxm: audit: frame %u draws from a freed index span\n", sBuildSerial);
#endif
    if (sCounting) {
        sGxmCount.draws++;
        sGxmCount.calls += gxm_state_apply(&sState, sCtx) + 1u;
        sBench.fragments += sBench.area;
        sBench.programs += sState.want.fp != sBench.lastProgram;
        sBench.lastProgram = sState.want.fp;
    } else {
        gxm_state_apply(&sState, sCtx);
    }
    sceGxmDraw(sCtx, primitive, SCE_GXM_INDEX_FORMAT_U16, indices, count);
}

/* A mesh with its dual texture (Draw.dual), whose vertex program assign_mesh_program chose. */
static void issue_dual(const Draw *d, const void *indices)
{
    const FragmentVariant *f = &sDual[d->dual][d->fog];
    gxm_want_texture(&sState, sceGxmProgramParameterGetResourceIndex(f->stampTex), &d->dualTexture);
    sState.want.fp = sDualFp[d->dual][d->fog];
    variant_uniforms(f, d, 0);
    gxm_draw(d->primitive, indices, d->indexCount);
}

static int bench_draws_differ(void) { return sBench.fp != 0 || sBench.noBlend || sBench.oneTestPass || sBench.noDepth; }

/* A draw under the bench's switches: its program (or the bench's), its blend (or none), the alpha test's failing half (or not). */
static void bench_issue(const Draw *d, const Program *vp, const void *indices)
{
    static const SceGxmFragmentProgram *recorded;
    static int twin;
    if (sBench.twin == TWIN_EVERY_DRAW || (sBench.twin == TWIN_RECORDED && d->fp[0] != recorded)) twin = !twin;
    recorded = d->fp[0];
    const int passes = d->testMode == ALPHA_TEST_TWO_PASS && !sBench.oneTestPass ? 2 : 1;
    for (int half = 0; half < passes; half++) {
        const uint8_t mask = half == 1 && d->failRgbOnly ? (d->mask & (SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B)) : d->mask;
        const unsigned variant = sBench.twin && twin ? FP_TWIN : sBench.fp != 0 ? (unsigned)(sBench.fp - 1) : d->variant[half];
        set_depth(d->depthTest && !sBench.noDepth, half == 0 && d->depthWrite && !sBench.noDepth);
        if (d->dual && sBench.fp == 0) {
            issue_dual(d, indices);
            continue;
        }
        sState.want.fp = blended_with(variant, vp, sBench.noBlend ? 0 : d->blend, mask);
        if (sBench.fp == 0) fragment_uniforms(d, half);
        gxm_draw(d->primitive, indices, d->indexCount);
    }
}

/* Draw d with its fragment program: the draw (half 0), or a two-pass test's failing half (1). */
static void issue_part(const Draw *d, int half, const void *indices, unsigned count)
{
    sState.want.fp = d->fp[half];
    fragment_uniforms(d, half);
    gxm_draw(d->primitive, indices, count);
}

static void issue(const Draw *d, int half, const void *indices) { issue_part(d, half, indices, d->indexCount); }

/* The indices of a group's triangles of one class, in the ring. */
static const uint16_t *pair_indices(const Draw *d, const GxmPairGroup *g, uint8_t kind, uint32_t *count, SceSize *used)
{
    uint32_t n = 0;
    for (uint32_t t = g->first; t < g->end; t++) n += d->pairKind[t] == kind;
    *count = n * 3u;
    if (n == 0) return NULL;
    uint16_t *const out = ring_reserve(used, *count * sizeof *out);
    if (out == NULL) return NULL;
    for (uint32_t t = g->first, k = 0; t < g->end; t++)
        if (d->pairKind[t] == kind) memcpy(out + k++ * 3u, d->pairIndex + t * 3u, 3u * sizeof *out);
    return out;
}

/* A two-pass test's mesh by its triangles' groups (testpair.h), in its order. */
static void issue_pairs(const Draw *d, const uint16_t *indices, SceSize *used)
{
    for (unsigned k = 0; k < d->pairGroups; k++) {
        const GxmPairGroup *g = &d->pairGroup[k];
        const uint16_t *own = indices + g->first * 3u;
        const uint32_t count = (g->end - g->first) * 3u;
        set_depth(1, g->kind == GXM_PAIR_PASSES || g->kind == GXM_PAIR_BOTH);
        if (g->kind == GXM_PAIR_BOTH) {
            issue_part(d, 0, own, count);
            set_depth(1, 0);
            issue_part(d, 1, own, count);
            continue;
        }
        sState.want.fp = d->pairFp[0];
        variant_uniforms(&sFragment[d->pairVariant[0]], d, 0);
        gxm_draw(d->primitive, own, count);
        if (g->kind != GXM_PAIR_APART) continue;
        set_depth(1, 1);
        uint32_t passing, tested;
        const uint16_t *pass = pair_indices(d, g, GXM_PAIR_PASSES, &passing, used), *test = pair_indices(d, g, GXM_PAIR_TESTED, &tested, used);
        if (passing != 0) {
            gxm_want_raster(&sState, GXM_RASTER_PROGRAM, SCE_GXM_FRAGMENT_PROGRAM_DISABLED);
            gxm_draw(d->primitive, pass, passing);
            gxm_want_raster(&sState, GXM_RASTER_PROGRAM, SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
        }
        if (tested == 0) continue;
        sState.want.fp = d->pairFp[1];
        variant_uniforms(&sFragment[d->pairVariant[1]], d, 0);
        gxm_draw(d->primitive, test, tested);
    }
}

/* A fused pair (fuse_pairs) as one draw: the layer's vertices (stream 0, set) and the stamp's (stream 1, in the ring) through the same
 * indices, the layer's texture (bound) and the stamp's, fused_source's program for the P3GXM_FUSE mode in use. */
static void issue_fused(const Draw *layer, const void *stampStream, const SceGxmTexture *stampTexture, const void *indices, uint32_t count,
                        SceGxmFragmentProgram *fp)
{
    if (stampStream == NULL) return;
    const FragmentVariant *v = &sFused[sFuse][layer->variant[0]];
    sState.want.vp = sFusedVp;
    sState.want.stream[1] = stampStream;
    gxm_want_texture(&sState, sceGxmProgramParameterGetResourceIndex(v->stampTex), stampTexture);
    sState.want.fp = fp;
    variant_uniforms(v, layer, 0);
    gxm_draw(layer->primitive, indices, count);
}

/* A fused pair with the flash after it (fold_flashes): the pair's draw adds the flash too, then, when the pair is cut, the flash is drawn where
 * the stencil does not hold the pair's value. */
static void issue_flash(const Draw *layer, int cut, const void *stampStream, const SceGxmTexture *stampTexture, const void *indices, const Draw *flash,
                        const void *flashStream, const void *flashIndices)
{
    if (stampStream == NULL) return;
    sState.want.vp = sFusedVp;
    sState.want.stream[1] = stampStream;
    gxm_want_texture(&sState, sceGxmProgramParameterGetResourceIndex(sFlash.stampTex), stampTexture);
    sState.want.fp = sFlashFp;
    sState.fragmentParameters = &sFlash.uniforms;
    flash_colour(flash, sState.want.fragment);
    gxm_draw(layer->primitive, indices, layer->indexCount);
    if (!cut) return;

    gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_NOT_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
    sState.want.vp = flash->vp;
    sState.want.stream[0] = flashStream;
    issue(flash, 0, flashIndices);
}

/* A clear writes colour with the vertex colour alone, or only depth with the fragment program disabled: the ISP writes the depth and no
 * fragment is shaded, as vitaGL's glClear clears depth. The bench's switches leave clears as they are. */
static void draw_clear(const Draw *d, const void *indices)
{
    set_depth(0, d->depthWrite);
    sState.want.fp = d->fp[0];
    if (d->mask != SCE_GXM_COLOR_MASK_NONE) {
        gxm_draw(d->primitive, indices, d->indexCount);
        return;
    }
    if (!d->depthWrite) return; /* depth_reads */
    gxm_want_raster(&sState, GXM_RASTER_PROGRAM, SCE_GXM_FRAGMENT_PROGRAM_DISABLED);
    gxm_draw(d->primitive, indices, d->indexCount);
    gxm_want_raster(&sState, GXM_RASTER_PROGRAM, SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
}

/* One frame, every draw in record order; a group in `skip` is left out (the per-kind split is the difference). */
static unsigned sPassTop; /* the first row of the pass's target in its scene: 0 but for the maps of a joined scene */

/* The region clip on a box of the pass's target, ends inclusive. */
static void want_pass_clip(unsigned x0, unsigned y0, unsigned x1, unsigned y1) { gxm_want_clip(&sState, x0, sPassTop + y0, x1, sPassTop + y1); }

static SceGxmColorSurface *sSceneColour = &sColour;
static SceGxmSyncObject *sSceneSync;

/* GXM render targets by size, made at a camera-texture target's first scene. */
static SceGxmRenderTarget *render_target(unsigned width, unsigned height)
{
    static struct { unsigned width, height; SceGxmRenderTarget *rt; } made[16];
    unsigned i = 0;
    for (; i < 16 && made[i].rt != NULL; i++)
        if (made[i].width == width && made[i].height == height) return made[i].rt;
    if (i == 16) fail("render target sizes", 16);
    SceGxmRenderTargetParams rt = {0};
    rt.width = (uint16_t)width;
    rt.height = (uint16_t)height;
    rt.scenesPerFrame = 1;
    rt.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
    rt.driverMemBlock = -1;
    const int err = sceGxmCreateRenderTarget(&rt, &made[i].rt);
    if (err < 0) fail("sceGxmCreateRenderTarget (target)", err);
    made[i].width = width;
    made[i].height = height;
    return made[i].rt;
}

static void begin_scene(SceGxmRenderTarget *rt, SceGxmSyncObject *sync, SceGxmColorSurface *colour, unsigned width, unsigned height,
                        SceGxmDepthStencilSurface *depth)
{
    const int err = sceGxmBeginScene(sCtx, 0, rt, NULL, NULL, sync, colour, depth);
    if (err < 0) fail("sceGxmBeginScene", err);
    sceGxmSetViewport(sCtx, width / 2.0f, width / 2.0f, height / 2.0f, -(float)height / 2.0f, 0.5f, 0.5f);
    sGxmCount.calls += gxm_state_begin(&sState, sCtx, width, height) + 3u; /* the scene's begin, viewport and end */
}

static void draw_pass(unsigned pass, unsigned skip, int dateRoute, SceSize *ringUsed);
static int find_haze(void);
static int find_im3d_haze(void);
static void haze_scene(SceSize *used);

/* The colour of a pass that is one clear of every channel and no other draw, NULL for any other. */
static const float *only_clear(unsigned pass)
{
    const Draw *clear = NULL;
    for (unsigned i = 0; i < drawn_end(); i++) {
        const Draw *d = &sDraws[i];
        if (d->pass != pass && clear != NULL) break; /* a target's draws are neighbours */
        if (d->pass != pass) continue;
        if (clear != NULL || d->kind != CLEAR || d->mask != SCE_GXM_COLOR_MASK_ALL) return NULL;
        clear = d;
    }
    return clear != NULL ? ((const ImVertex *)clear->vertices)->col : NULL;
}

/* 1 << row of each map the pass's draws sample. */
static uint32_t maps_sampled(unsigned pass)
{
    uint32_t rows = 0;
    int found = 0;
    for (unsigned i = 0; i < drawn_end(); i++) {
        const Draw *d = &sDraws[i];
        if (d->pass != pass && found) break; /* a target's draws are neighbours */
        if (d->pass != pass) continue;
        found = 1;
        const int row = map_row(sceGxmTextureGetData(&d->texture)), dual = d->dual != DUAL_NONE ? map_row(sceGxmTextureGetData(&d->dualTexture)) : -1;
        if (row >= 0) rows |= 1u << row;
        if (dual >= 0) rows |= 1u << dual;
    }
    return rows;
}

/* A joined scene's next map: the state a scene of its own would start from, on the map's rows. */
static void begin_map(unsigned top)
{
    sPassTop = top;
    sceGxmSetViewport(sCtx, GXM_MAP_SIZE / 2.0f, GXM_MAP_SIZE / 2.0f, (float)top + GXM_MAP_SIZE / 2.0f, -GXM_MAP_SIZE / 2.0f, 0.5f, 0.5f);
    sGxmCount.calls += gxm_state_begin(&sState, sCtx, GXM_MAP_SIZE, GXM_MAP_SIZE) + 1u;
    want_pass_clip(0, 0, GXM_MAP_SIZE - 1, GXM_MAP_SIZE - 1);
}

/* The camera-texture targets first, in record order (a main draw samples what they rendered), then the main target. A target that already
 * holds what its pass would leave has no scene (gxm_target_needs_scene), neighbouring maps share one (gxm_maps_joined), any other has its own. */
static void live_end_scene(SceUInt64 firstEnd, unsigned targets, int haze);

static void replay_frame(unsigned skip, int dateRoute, Times *t)
{
    SceSize used = 0;
    const SceUInt64 begin = sceKernelGetProcessTimeWide();
    SceUInt64 firstEnd = 0;
    unsigned targets = 0;
    const int asRecorded = skip == 0 && sSkipBlend == 0 && sSkipKind == 0 && sOv.only == ~0u && sLimit == ~0u && !bench_draws_differ();
    unsigned drawn[MAX_PASSES], count = 0;
    GxmMapPass maps[MAX_PASSES];
    for (unsigned p = 1; p < sPassCount && !sBench.noTargetScenes; p++) {
        const int slot = sPassSlot[p];
        if (!gxm_target_needs_scene(&sTargetHeld[slot], asRecorded ? only_clear(p) : NULL)) continue;
        maps[count] = (GxmMapPass){map_row(sceGxmTextureGetData(&sTexture[slot])), maps_sampled(p)};
        drawn[count++] = p;
    }
    for (unsigned i = 0, joined; i < count; i += joined) {
        const int slot = sPassSlot[drawn[i]];
        int top;
        joined = BENCH_ASKS(mapsApart) ? 1u : gxm_maps_joined(&maps[i], count - i, &top);
        sBench.scenes++;
        targets++;
        if (joined > 1) begin_scene(render_target(GXM_MAP_SIZE, GXM_MAP_SIZE * joined), NULL, &sMapSurface[top][joined - 1], GXM_MAP_SIZE, GXM_MAP_SIZE * joined, &sDepth);
        else begin_scene(render_target(sTargetW[slot], sTargetH[slot]), NULL, &sTargetSurface[slot], sTargetW[slot], sTargetH[slot], &sDepth);
        for (unsigned k = i; k < i + joined; k++) {
            if (joined > 1) begin_map(GXM_MAP_SIZE * (unsigned)(maps[k].row - top));
            draw_pass(drawn[k], skip, dateRoute, &used);
        }
        sPassTop = 0;
        if (targets == 1) firstEnd = sceKernelGetProcessTimeWide();
        const int err = sceGxmEndScene(sCtx, NULL, NULL);
        if (err < 0) fail("sceGxmEndScene (target)", err);
    }
    const int haze = sHazeLowres && !BENCH_ASKS(hazeFull) && asRecorded && find_haze() && sHazeFirst < sStop;
    if (!haze) sHazeFirst = sHazeEnd = 0;
    if (haze) haze_scene(&used);
    sBench.scenes++;
    begin_scene(sTarget, sSceneSync, sSceneColour, WIDTH, HEIGHT, &sDepth);
    draw_pass(0, skip, dateRoute, &used);
    if (t != NULL) {
        end_scene(begin, t);
        return;
    }
    live_end_scene(firstEnd, targets, haze);
}

/* 1 when draw i is not drawn in this pass: another pass's, a group in `skip`, a variant's or the probe's. */
static int left_out(unsigned i, unsigned pass, unsigned skip)
{
    const Draw *d = &sDraws[i];
    return d->pass != pass || (skip & (1u << d->group)) || (sSkipBlend & (1u << d->blend)) || (sSkipKind & (1u << d->kind)) ||
           (sOv.only != ~0u && i != 0 && i != sOv.only);
}

/* The union of the boxes of the DATE run draw `first` starts: the DATE draws drawn after it until a draw drawn that is not DATE. */
static void run_box(unsigned first, unsigned pass, unsigned skip, uint16_t box[4])
{
    memcpy(box, sDraws[first].box, 4 * sizeof *box);
    for (unsigned i = first + 1; i < drawn_end(); i++) {
        const Draw *d = &sDraws[i];
        if (left_out(i, pass, skip) || (d->date && wholly_unseen(d))) continue;
        if (!d->date) break;
        if (d->box[2] <= d->box[0] || d->box[3] <= d->box[1]) continue;
        if (box[2] <= box[0] || box[3] <= box[1]) {
            memcpy(box, d->box, 4 * sizeof *box);
            continue;
        }
        for (int k = 0; k < 2; k++) {
            if (d->box[k] < box[k]) box[k] = d->box[k];
            if (d->box[k + 2] > box[k + 2]) box[k + 2] = d->box[k + 2];
        }
    }
}

/* Stencil quads over boxes of the pass's target, stencil always replaced by `ref`, but for the bits `keep`; ref stays the reference: the DATE seed (ref > 0), where
 * the seed program keeps only fragments whose live alpha has GS bit 7; or, with the fragment program disabled, so the ISP alone, a seed
 * where every pixel's has (`whole`) or a reset to 0. A disabled draw binds a program that keeps every fragment: Vita3K runs the bound one with
 * no colour behind FRAGCOLOR, so the seed's reads alpha 0 and discards the draw's stencil. An empty box draws nothing. */
static void stencil_quads(const uint16_t (*box)[4], uint32_t count, unsigned pass, unsigned ref, uint8_t keep, int whole, SceSize *used)
{
    gxm_want_raster(&sState, GXM_RASTER_REF, (ref) << 8);
    unsigned width, height;
    target_size(pass, &width, &height);
    ImVertex quad[4 * 4];
    uint32_t corners = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (box[i][2] <= box[i][0] || box[i][3] <= box[i][1]) continue;
        for (int k = 0; k < 4; k++) {
            const float x = (float)box[i][k == 1 || k == 2 ? 2 : 0], y = (float)box[i][k >= 2 ? 1 : 3];
            quad[corners++] = (ImVertex){{x / (float)width * 2.0f - 1.0f, 1.0f - y / (float)height * 2.0f, 0, 1}, {0}, {0}, 1};
        }
    }
    if (corners == 0) return;
    sState.want.vp = sImVp;
    sState.want.stream[0] = ring(used, quad, corners * sizeof *quad);
    sState.want.u = NULL; /* a DATE mesh's, wanted again after its seed */
    gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_REPLACE, SCE_GXM_STENCIL_OP_REPLACE, 0xff, (uint8_t)~keep);
    sState.want.fp = whole ? blended_with(0, &sImProg, 0, SCE_GXM_COLOR_MASK_ALL) : sSeedFp;
    if (whole) gxm_want_raster(&sState, GXM_RASTER_PROGRAM, SCE_GXM_FRAGMENT_PROGRAM_DISABLED);
    gxm_draw(SCE_GXM_PRIMITIVE_TRIANGLES, sQuadIndices, corners / 4u * 6u);
    if (whole) gxm_want_raster(&sState, GXM_RASTER_PROGRAM, SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
}

static void stencil_quad(const uint16_t box[4], unsigned pass, unsigned ref, int whole, SceSize *used)
{
    uint16_t one[1][4];
    memcpy(one[0], box, sizeof one[0]);
    stencil_quads((const uint16_t (*)[4])one, 1, pass, ref, 0, whole, used);
}

/* A stencil value no earlier DATE run or clipped pair of the scene used, from *ref, the last one taken. Past 255 the whole target goes
 * back to the background value, 0, and the values start again. */
static unsigned next_stencil_ref(unsigned pass, unsigned *ref, SceSize *used)
{
    if (*ref == 255) {
        unsigned width, height;
        target_size(pass, &width, &height);
        const uint16_t whole[4] = {0, 0, (uint16_t)width, (uint16_t)height};
        stencil_quad(whole, pass, 0, 1, used);
        *ref = 0;
    }
    return ++*ref;
}

/* Triangles of draw d's target into the stencil as ref, the ISP alone, whatever the depth and the draw's culling, except over pixels whose
 * stencil holds any of the bits `keep` (ref holds none); vertices are in the ring and order in GPU memory. The draw still pairs the vertex program with
 * the bound fragment program: d's own, made for it, as a fused draw's before it is not (Vita3K drops the draw). */
static void stencil_mark(const Draw *d, unsigned ref, uint8_t keep, SceGxmPrimitiveType primitive, const ImVertex *vertices, const uint16_t *order,
                         uint32_t count)
{
    set_depth(0, 0);
    gxm_want_raster(&sState, GXM_RASTER_CULL, SCE_GXM_CULL_NONE);
    gxm_want_raster(&sState, GXM_RASTER_REF, (ref) << 8);
    gxm_want_stencil(&sState, keep ? SCE_GXM_STENCIL_FUNC_EQUAL : SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP,
                              SCE_GXM_STENCIL_OP_REPLACE, SCE_GXM_STENCIL_OP_REPLACE, keep ? keep : 0xff, 0xff);
    sState.want.vp = sImVp;
    sState.want.stream[0] = vertices;
    sState.want.fp = d->fp[0];
    gxm_want_raster(&sState, GXM_RASTER_PROGRAM, SCE_GXM_FRAGMENT_PROGRAM_DISABLED);
    gxm_draw(primitive, order, count);
    gxm_want_raster(&sState, GXM_RASTER_PROGRAM, SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    gxm_want_raster(&sState, GXM_RASTER_CULL, (SceGxmCullMode)d->cull);
}

/* A stamp's support polygon (clip_to_support) into the stencil as ref. */
static void stencil_support(const Draw *d, unsigned ref, SceSize *used)
{
    uint16_t fan[GXM_SUPPORT_MAX];
    for (uint16_t k = 0; k < d->supportCount; k++) fan[k] = k;
    stencil_mark(d, ref, 0, SCE_GXM_PRIMITIVE_TRIANGLE_FAN, ring(used, d->supportPolygon, d->supportCount * sizeof *d->supportPolygon),
                 ring(used, fan, d->supportCount * sizeof *fan), d->supportCount);
}

/* Four vertices at out, in order as write-combined memory wants them: the pixels of (u, v), and one depth and w, colour and fog 1. */
static inline ImVertex *write_corners(ImVertex *out, const GxmCellClip *clip, float32x4_t u, float32x4_t v, float32x2_t zw, float32x4_t colour)
{
    const float32x4_t x = vmulq_lane_f32(gxm_cell_x(clip, u, v), zw, 1), y = vmulq_lane_f32(gxm_cell_y(clip, u, v), zw, 1);
    const float32x4x2_t xy = vzipq_f32(x, y), uv = vzipq_f32(u, v);
    const float32x2_t position[4] = {vget_low_f32(xy.val[0]), vget_high_f32(xy.val[0]), vget_low_f32(xy.val[1]), vget_high_f32(xy.val[1])};
    const float32x2_t texture[4] = {vget_low_f32(uv.val[0]), vget_high_f32(uv.val[0]), vget_low_f32(uv.val[1]), vget_high_f32(uv.val[1])};
    float *to = out->pos;
#pragma GCC unroll 4
    for (int k = 0; k < 4; k++) {
        vst1_f32(to, position[k]), to = gxm_moved(to + 2);
        vst1_f32(to, zw), to = gxm_moved(to + 2);
        vst1q_f32(to, colour), to = gxm_moved(to + 4);
        vst1_f32(to, texture[k]), to = gxm_moved(to + 2);
        *to = 1.0f, to = gxm_moved(to + 1);
    }
    return out + 4;
}

/* A cell from its low corner (u0, v0) and its high one (u1, v1): the u and the v of its corners (u0, v0), (u1, v0), (u1, v1), (u0, v1). */
static inline void cell_corners(float32x2_t low, float32x2_t high, float32x4_t *u, float32x4_t *v)
{
    const float32x2x2_t by = vtrn_f32(low, high);
    *u = vcombine_f32(by.val[0], vrev64_f32(by.val[0]));
    *v = vcombine_f32(vdup_lane_f32(by.val[1], 0), vdup_lane_f32(by.val[1], 1));
}

/* The cells of run g of cut draw d into the stencil as ref (stencil_mark). Only the positions are written: a mark runs no fragment program,
 * so nothing reads what the ring last held in the colour, the texture coordinates and the fog. */
static void stencil_cells(const Draw *d, uint32_t g, unsigned ref, uint8_t keep, SceSize *used)
{
    unsigned width, height;
    target_size(d->pass, &width, &height);
    const CellMap *m = &d->cellMaps[g];
    const GxmCellClip clip = gxm_cell_clip(m->map, (float)width * 0.5f, (float)height * 0.5f);
    const float32x2_t grow = vld1_f32(&m->growU), zw = vset_lane_f32(1.0f, vdup_n_f32(0.0f), 1);
    ImVertex *cells = ring_reserve(used, m->bands * 4u * sizeof *cells), *corner = cells;
    if (cells == NULL) return;
    for (const GxmSupportBand *band = m->cells, *end = band + m->bands; band < end; band++, corner += 4) {
        float32x4_t u, v;
        cell_corners(vsub_f32(vld1_f32(&band->u0), grow), vadd_f32(vld1_f32(&band->u1), grow), &u, &v);
        const float32x4x2_t xy = vzipq_f32(gxm_cell_x(&clip, u, v), gxm_cell_y(&clip, u, v));
        vst1q_f32(corner[0].pos, vcombine_f32(vget_low_f32(xy.val[0]), zw));
        vst1q_f32(corner[1].pos, vcombine_f32(vget_high_f32(xy.val[0]), zw));
        vst1q_f32(corner[2].pos, vcombine_f32(vget_low_f32(xy.val[1]), zw));
        vst1q_f32(corner[3].pos, vcombine_f32(vget_high_f32(xy.val[1]), zw));
    }
    stencil_mark(d, ref, keep, SCE_GXM_PRIMITIVE_TRIANGLES, cells, sQuadIndices, m->bands * 6u);
}

/* The alpha a run of cut draws (first to end, exclusive, of the pass) left wrong, written again: outside its cells a cut draw wrote no
 * alpha, where the draw writes its own wherever it covers. Each pixel's alpha is its last writer's, so the runs of triangles go in reverse
 * order, each with its own program writing alpha alone, blending off (Draw.fill), and the first to pass the depth test at a pixel writes it
 * and takes the stencil value the walk took: later ones fail there. A pixel is shaded at most once, against every pixel of every run when
 * each draw wrote its own alpha uncut. The boss fight's haze: 64 cut draws whose alpha the frame's end reads (bossfine-2822 to -2858).
 * A run that a run drawn before it in the walk hides (cover.h gxm_run_hides: inside its outline and farther) would fail the stencil at
 * every pixel, so it is left out: binning the haze's sprites, most larger than half the screen, was most of the walk's cost. */
#define RESTORE_COVERS 128

static void restore_alpha(unsigned first, unsigned end, unsigned pass, unsigned skip, unsigned *stencilRef, SceSize *used)
{
    static GxmRunCover drawn[RESTORE_COVERS];
    unsigned drawnCount = 0;
    unsigned width, height;
    target_size(pass, &width, &height);
    const unsigned ref = next_stencil_ref(pass, stencilRef, used);
    gxm_want_raster(&sState, GXM_RASTER_REF, (ref) << 8);
    gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_NOT_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_REPLACE, 0xff, 0xff);
    for (unsigned i = end; i-- > first;) {
        const Draw *d = &sDraws[i];
        if (left_out(i, pass, skip) || !d->restoreAlpha) continue;
        const ImVertex *v = d->vertices;
        uint8_t shown[256];
        unsigned shownCount = 0;
        for (unsigned g = d->cellRuns; g-- > 0;) {
            const unsigned from = g == 0 ? 0u : d->cellRunEnd[g - 1], triangles = d->cellRunEnd[g] - from;
            GxmRunCover run;
            const float *p[6] = {NULL, NULL, NULL, NULL, NULL, NULL};
            for (unsigned k = 0; k < triangles * 3u && k < 6u; k++) p[k] = v[d->indices[from * 3u + k]].pos;
            const int known = gxm_run_cover(p, (int)triangles, (float)width, (float)height, d->depthTest, d->cull != SCE_GXM_CULL_NONE, &run);
            int hidden = known && run.count == 0;
            for (unsigned k = 0; known && k < drawnCount && !hidden; k++) hidden = gxm_run_hides(&drawn[k], &run);
            shown[g] = (uint8_t)!hidden;
            shownCount += !hidden;
            if (!hidden && known && run.covers && drawnCount < RESTORE_COVERS) drawn[drawnCount++] = run;
        }
        if (shownCount == 0) continue;
        const uint16_t *idx = ring(used, d->indices, d->indexCount * 2);
        sState.want.vp = d->vp;
        gxm_want_raster(&sState, GXM_RASTER_CULL, (SceGxmCullMode)d->cull);
        sState.want.stream[0] = ring(used, d->vertices, d->vertexBytes);
        gxm_want_texture(&sState, sTexUnit, &d->texture);
        set_depth(d->depthTest, 0);
        sState.want.fp = d->fill;
        fragment_uniforms(d, 0);
        for (unsigned g = d->cellRuns; g-- > 0;) {
            if (!shown[g]) continue;
            const unsigned from = g == 0 ? 0u : d->cellRunEnd[g - 1];
            gxm_draw(d->primitive, idx + from * 3u, (d->cellRunEnd[g] - from) * 3u);
        }
    }
}

/* The vertices of triangle i of a draw's indices. */
static void triangle_at(SceGxmPrimitiveType primitive, const uint16_t *order, uint32_t i, uint32_t corner[3])
{
    const uint32_t first = primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? i * 3 : i;
    corner[0] = order[primitive == SCE_GXM_PRIMITIVE_TRIANGLE_FAN ? 0 : first];
    corner[1] = order[first + 1];
    corner[2] = order[first + 2];
}

/* P3GXM_HAZE_LOWRES: an Im3D triangle list blended (Cs - Cd) * As + Cd, depth-tested, writing every channel and no depth, its program the
 * texture alone, with one w > 0 at the three vertices of each triangle (haze_area), as a cut draw (cut_to_cells) has; or one blended
 * Cs * As + Cd, which may be an Im2D draw (Armageddon's 21 glows), or Cd - Cs * As. The composite writes no alpha, so only a cut over-blended or subtracted draw, which restore_alpha follows, may
 * write one a later draw reads. */
static int haze_draw(const Draw *d)
{
    const unsigned variant = d->blend == 4 ? FP_TEXTURE | FP_SUBTRACT : FP_TEXTURE;
    const int particles = d->kind == IM3D && d->primitive == SCE_GXM_PRIMITIVE_TRIANGLES && (d->blend == 1 || d->blend == 2 || d->blend == 4);
    const int glow = d->kind == IM2D && d->primitive != SCE_GXM_PRIMITIVE_LINES && d->blend == 2;
    if ((!particles && !glow) || !d->depthTest || d->depthWrite ||
        d->date || d->mask != SCE_GXM_COLOR_MASK_ALL || d->variant[0] != variant)
        return 0;
    if (d->cellRuns != 0) return d->blend != 2 || !d->restoreAlpha;
    if (!d->alphaUnread) return 0;
    if (d->sprites) return 1;
    const ImVertex *v = d->vertices;
    for (uint32_t i = 0; i < triangle_count(d->primitive, d->indexCount); i++) {
        uint32_t corner[3];
        triangle_at(d->primitive, d->indices, i, corner);
        const float w = v[corner[0]].pos[3];
        if (!(w > 0.0f) || v[corner[1]].pos[3] != w || v[corner[2]].pos[3] != w) return 0;
    }
    return 1;
}

/* P3GXM_HAZE_LOWRES: a haze_draw draw's (or a fused layer's) triangles' area in pixels, and in *fine the area of those where a texel spans fewer than
 * P3GXM_HAZE_SCALE pixels along some direction: the smaller singular value of the triangle's map from texels to pixels, which its one w
 * makes affine. A triangle mapping no texel area has no texel detail to lose. */
static float haze_area(const Draw *d, float *fine, int fineScale)
{
    const ImVertex *v = d->vertices;
    const float texW = (float)sceGxmTextureGetWidth(&d->texture), texH = (float)sceGxmTextureGetHeight(&d->texture);
    float all = 0.0f;
    if (d->cellRuns != 0) { /* a run's triangles share its map */
        const float overW = 1.0f / texW, overH = 1.0f / texH;
        for (const CellMap *m = d->cellMaps, *end = m + d->cellRuns; m < end; m++) {
            all += m->area;
            if (gxm_haze_fine(m->map[1] * overW, m->map[2] * overH, m->map[4] * overW, m->map[5] * overH, (float)fineScale)) *fine += m->area;
        }
        return all;
    }
    if (d->sprites) {
        const float overW = 1.0f / texW, overH = 1.0f / texH;
        for (const GxmSprite *s = d->placed, *end = s + d->indexCount / GXM_SPRITE_INDICES; s < end; s++) {
            for (int t = 0; t < 2; t++) {
                float slope[4];
                gxm_sprite_slopes(s, t, slope);
                all += s->twice[t] * 0.5f;
                if (gxm_haze_fine(slope[0] * overW, slope[1] * overH, slope[2] * overW, slope[3] * overH, (float)fineScale)) *fine += s->twice[t] * 0.5f;
            }
        }
        return all;
    }
    const uint32_t triangles = triangle_count(d->primitive, d->indexCount);
    for (uint32_t i = 0; i < triangles; i++) {
        uint32_t corner[3];
        triangle_at(d->primitive, d->indices, i, corner);
        float x[3], y[3], u[3], t[3];
        for (int k = 0; k < 3; k++) {
            const ImVertex *p = &v[corner[k]];
            x[k] = (p->pos[0] / p->pos[3] + 1.0f) * 0.5f * (float)WIDTH;
            y[k] = (1.0f - p->pos[1] / p->pos[3]) * 0.5f * (float)HEIGHT;
            u[k] = p->uv[0] * texW;
            t[k] = p->uv[1] * texH;
        }
        const float ex = x[1] - x[0], ey = y[1] - y[0], fx = x[2] - x[0], fy = y[2] - y[0];
        const float su = u[1] - u[0], sv = t[1] - t[0], tu = u[2] - u[0], tv = t[2] - t[0];
        const float area = fabsf(ex * fy - fx * ey) * 0.5f, texels = su * tv - sv * tu;
        all += area;
        if (texels == 0.0f) continue;
        const float m00 = (ex * tv - fx * sv) / texels, m01 = (fx * su - ex * tu) / texels;
        const float m10 = (ey * tv - fy * sv) / texels, m11 = (fy * su - ey * tu) / texels;
        if (gxm_haze_fine(m00, m01, m10, m11, (float)fineScale)) *fine += area;
    }
    return all;
}

/* P3GXM_HAZE_FUSED: stamp i and its layer i + 1, fused (fuse_pairs), uncut, the layer blending (Cs - Cd) * As + Cd. */
static int fused_haze_pair(unsigned i)
{
    const Draw *stamp = &sDraws[i], *layer = &sDraws[i + 1];
    return sFuse != FUSE_OFF && stamp->fused == FUSED_STAMP && layer->fused == FUSED_LAYER && layer->kind == IM2D && layer->blend == 6 &&
           layer->pass == 0 && stamp->pass == 0 && stamp->cellRuns == 0 && layer->cellRuns == 0 && !layer->depthWrite && !layer->date;
}

/* P3GXM_HAZE_FUSED: the haze group, the first run of fused_haze_pair pairs that saves more than it costs at half size (FUSED_HAZE_LAYER_NS)
 * with at most FUSED_HAZE_FINE_SHARE of its layers' area finer than FUSED_HAZE_SCALE, and its bounding box (even, so it lands on whole
 * target pixels). */
static struct {
    unsigned first, pairs;
    float area, fine, boxPixels;
} sFusedBest; /* P3GXM_HAZE_FUSED: the group's run, or when none is taken the frame's longest run of fused_haze_pair pairs: the replay's line */

static int find_fused_haze(void)
{
    unsigned first = 0, count = 0;
    sFusedBest.pairs = 0;
    float area = 0.0f, fine = 0.0f, box[4] = {(float)WIDTH, (float)HEIGHT, 0.0f, 0.0f};
    for (unsigned i = 0; i <= sDrawCount; i++) {
        if (i + 1 < sDrawCount && fused_haze_pair(i)) {
            const Draw *layer = &sDraws[i + 1];
            const ImVertex *v = layer->vertices;
            if (count++ == 0) first = i;
            sHazeEnd = i + 2;
            area += haze_area(layer, &fine, FUSED_HAZE_SCALE);
            for (uint32_t k = 0; k < layer->indexCount; k++) {
                const float *p = v[layer->indices[k]].pos;
                if (!(p[3] > 0.0f)) continue;
                const float x = (p[0] / p[3] + 1.0f) * 0.5f * (float)WIDTH, y = (1.0f - p[1] / p[3]) * 0.5f * (float)HEIGHT;
                box[0] = gxm_minf(box[0], x), box[1] = gxm_minf(box[1], y), box[2] = gxm_maxf(box[2], x), box[3] = gxm_maxf(box[3], y);
            }
            i++;
            continue;
        }
        if (count == 0) continue;
        const int x0 = (int)gxm_maxf(0.0f, gxm_floorf(box[0])) & ~1, y0 = (int)gxm_maxf(0.0f, gxm_floorf(box[1])) & ~1;
        const int x1 = ((int)gxm_minf((float)WIDTH, gxm_ceilf(box[2])) + 1) & ~1, y1 = ((int)gxm_minf((float)HEIGHT, gxm_ceilf(box[3])) + 1) & ~1;
        const float boxPixels = x1 > x0 && y1 > y0 ? (float)((x1 - x0) * (y1 - y0)) : 0.0f;
        const int taken = count > 0 && boxPixels > 0.0f && area * FUSED_HAZE_LAYER_NS >= boxPixels * FUSED_HAZE_BOX_NS + FUSED_HAZE_SCENE_NS &&
                          fine <= area * FUSED_HAZE_FINE_SHARE;
        if (taken || count > sFusedBest.pairs)
            sFusedBest.first = first, sFusedBest.pairs = count, sFusedBest.area = area, sFusedBest.fine = fine, sFusedBest.boxPixels = boxPixels;
        if (taken) {
            sHazeFirst = first;
            sHazeBox[0] = (uint16_t)x0, sHazeBox[1] = (uint16_t)y0, sHazeBox[2] = (uint16_t)x1, sHazeBox[3] = (uint16_t)y1;
            return 1;
        }
        count = 0;
        area = fine = 0.0f;
        box[0] = (float)WIDTH, box[1] = (float)HEIGHT, box[2] = box[3] = 0.0f;
    }
    return 0;
}

static int find_haze(void)
{
    sHazeFused = 0;
    if (find_im3d_haze()) return 1;
    sHazeFused = P3GXM_HAZE_FUSED != 0 && find_fused_haze();
    return sHazeFused;
}

static HazeSegment sIm3dBest; /* P3GXM_HAZE_LOWRES: the frame's segment of most pixels, taken or not: the replay's and the live diagnosis's line */

static GxmRows sSegmentRows; /* the open segment's rows, HazeSegment.row once close_segment has them */
_Static_assert(HAZE_ROWS <= GXM_ROWS_MOST, "a row each");

/* Widens the composite's rows to the box x0 to x1, y0 to y1 (pixels) and the target's filter around it; returns the box's area on screen. */
static float segment_reach(float x0, float y0, float x1, float y1)
{
    x0 = gxm_maxf(0.0f, x0 - (float)P3GXM_HAZE_SCALE), y0 = gxm_maxf(0.0f, y0 - (float)P3GXM_HAZE_SCALE);
    x1 = gxm_minf((float)WIDTH, x1 + (float)P3GXM_HAZE_SCALE), y1 = gxm_minf((float)HEIGHT, y1 + (float)P3GXM_HAZE_SCALE);
    if (x1 <= x0 || y1 <= y0) return 0.0f;
    gxm_rows_widen(&sSegmentRows, (int)y0 / HAZE_ROW, ((int)gxm_ceilf(y1) + HAZE_ROW - 1) / HAZE_ROW, x0, x1);
    return (x1 - x0) * (y1 - y0);
}

/* The box in pixels of the rectangle of UV that holds a run's cells, of which it has some. */
static void run_cells_box(const CellMap *m, float box[4])
{
    const GxmSupportBand *uv = m->hull;
    const float u0 = uv->u0 - m->growU, u1 = uv->u1 + m->growU, v0 = uv->v0 - m->growV, v1 = uv->v1 + m->growV;
    for (int k = 0; k < 2; k++) {
        const float at = m->map[k * 3], u = m->map[k * 3 + 1], v = m->map[k * 3 + 2];
        box[k] = at + gxm_minf(u * u0, u * u1) + gxm_minf(v * v0, v * v1);
        box[k + 2] = at + gxm_maxf(u * u0, u * u1) + gxm_maxf(v * v0, v * v1);
    }
}

/* An uncut draw's triangles in the segment: the rows they reach, and as pixels each one's area times the share of its box on screen. */
static void segment_add_whole(HazeSegment *s, const Draw *d)
{
    const ImVertex *v = d->vertices;
    const uint16_t *kept = d->seen != NULL ? d->seen : d->indices;
    const uint32_t count = d->seen != NULL ? d->seenCount : d->indexCount;
    if (d->sprites) {
        for (uint32_t at = 0; at < count; at += GXM_SPRITE_INDICES) {
            const GxmSprite *sprite = &d->placed[kept[at] / GXM_SPRITE_CORNERS];
            for (int t = 0; t < 2; t++) {
                if (sprite->twice[t] == 0.0f) continue;
                float box[4];
                gxm_sprite_half_box(sprite, t, box);
                s->pixels += sprite->twice[t] * 0.5f * gxm_minf(1.0f, segment_reach(box[0], box[1], box[2], box[3]) / ((box[2] - box[0]) * (box[3] - box[1])));
            }
        }
        return;
    }
    const uint32_t triangles = triangle_count(d->primitive, count);
    for (uint32_t i = 0; i < triangles; i++) {
        uint32_t corner[3];
        triangle_at(d->primitive, kept, i, corner);
        float x[3], y[3];
        for (int k = 0; k < 3; k++) {
            const float *p = v[corner[k]].pos;
            x[k] = (p[0] / p[3] + 1.0f) * 0.5f * (float)WIDTH;
            y[k] = (1.0f - p[1] / p[3]) * 0.5f * (float)HEIGHT;
        }
        const float x0 = gxm_minf(x[0], gxm_minf(x[1], x[2])), x1 = gxm_maxf(x[0], gxm_maxf(x[1], x[2]));
        const float y0 = gxm_minf(y[0], gxm_minf(y[1], y[2])), y1 = gxm_maxf(y[0], gxm_maxf(y[1], y[2]));
        const float area = fabsf((x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])) * 0.5f;
        if (area == 0.0f) continue;
        s->pixels += area * gxm_minf(1.0f, segment_reach(x0, y0, x1, y1) / ((x1 - x0) * (y1 - y0)));
    }
}

static void segment_add(HazeSegment *s, const Draw *d, float area, float fine)
{
    s->count++;
    if (d->hazeMesh) { /* its box once: a fan covers less and laps itself more */
        s->meshes++;
        s->pixels += segment_reach(d->hazeBox[0], d->hazeBox[1], d->hazeBox[2], d->hazeBox[3]);
        return;
    }
    s->area += area;
    s->fine += fine;
    s->redrawnMost += d->cellRuns != 0 ? d->cutPixels : area;
    if (d->cellRuns == 0) {
        segment_add_whole(s, d);
        return;
    }
    float whole = 0.0f, shown = 0.0f;
    for (uint32_t g = 0; g < d->cellRuns; g++) {
        if (d->cellMaps[g].bands == 0) continue;
        s->runs++;
        float box[4];
        run_cells_box(&d->cellMaps[g], box);
        whole += (box[2] - box[0]) * (box[3] - box[1]);
        shown += segment_reach(box[0], box[1], box[2], box[3]);
    }
    if (whole > 0.0f) s->pixels += d->cutPixels * gxm_minf(1.0f, shown / whole);
}

static float haze_weight(const HazeSegment *s) { return sDraws[s->first].blend == 4 ? HAZE_SUBTRACT_WEIGHT : 1.0f; }

/* What the segment saves of the frame, in ns, the haze target's scene left out. */
static float segment_saves(const HazeSegment *s)
{
    float composite = 0.0f;
    for (int r = 0; r < HAZE_ROWS; r++) composite += (s->row[r][1] - s->row[r][0]) * (float)HAZE_ROW;
    return s->pixels * haze_weight(s) * HAZE_PIXEL_NS - composite * HAZE_COMPOSITE_NS;
}

/* A mesh that only adds to the frame or only subtracts from it (hazejoin.h). */
static int one_way_mesh(const Draw *d)
{
    return d->kind == MESH && (d->blend == 2 || d->blend == 4) && !d->depthWrite && !d->date && d->testMode == ALPHA_TEST_OFF;
}

static void segment_box(const HazeSegment *s, uint16_t box[4]);
static float haze_depth(unsigned segment, unsigned first, unsigned end);

/* The first draw whose depth the segment's layers can meet: past the last clear of the depth before them. */
static unsigned haze_solids_from(const HazeSegment *s)
{
    const HazeSegment *before = s == sSegments ? NULL : s - 1;
    unsigned from = before == NULL ? 0u : before->solidsFrom;
    for (unsigned i = before == NULL ? 0u : before->first; i < s->first; i++)
        if (haze_solid_kind(&sDraws[i]) == GXM_HAZE_EMPTIED) from = i + 1;
    return from;
}

/* The draw's bucket lies wholly outside one side of the view (cover.h). */
static int mesh_outside(const Draw *d, const float view[16])
{
    if (d->weights != 0) return gxm_spheres_outside(&sMeshBucketBones[d->geometry][d->bucket], d->bones, view);
    const float *box = sMeshBucketBox[d->geometry][d->bucket];
    return gxm_box_outside(box, box + 3, d->bones, view);
}

/* Per segment, the views its solids are looked for in, under the camera of the last one looked for: a scene's draws share theirs. */
static struct { float clip[16], box[16], behind[16]; int made; } sHazeViews[HAZE_SEGMENTS];
/* Per draw, a bit each segment: it was looked for there (from bit 0), and it is a solid of it (from bit HAZE_SEGMENTS). */
static uint8_t sHazeSolid[MAX_DRAWS];
_Static_assert(HAZE_SEGMENTS * 2u <= 8u, "sHazeSolid's bits");

/* Draw i is a solid that a layer of the segment can lie behind. An Im draw's place is not looked at. Each is worked out once a frame. */
static int haze_solid_in(unsigned i, unsigned segment)
{
    const Draw *d = &sDraws[i];
    if (haze_solid_kind(d) < GXM_HAZE_SOLID) return 0;
    if (d->kind != MESH || d->rays) return 1;
    const unsigned k = segment - 1u, asked = 1u << k, solid = asked << HAZE_SEGMENTS;
    if (sHazeSolid[i] & asked) return (sHazeSolid[i] & solid) != 0;
    if (!sHazeViews[k].made || !gxm_same_clip(sHazeViews[k].clip, d->u)) {
        uint16_t box[4];
        segment_box(&sSegments[k], box);
        memcpy(sHazeViews[k].clip, d->u, sizeof sHazeViews[k].clip);
        gxm_haze_view(d->u, box, (float)WIDTH, (float)HEIGHT, sHazeViews[k].box);
        gxm_haze_behind_view(d->u, sSegments[k].far, sHazeViews[k].behind);
        sHazeViews[k].made = 1;
    }
    const int found = !mesh_outside(d, sHazeViews[k].box) && !mesh_outside(d, sHazeViews[k].behind);
    sHazeSolid[i] |= (uint8_t)(asked | (found ? solid : 0u));
    return found;
}

/* The depth (clip z / w) of a cut draw's run: its triangles share w, and so do a sprite's z. */
static float run_depth(const Draw *d, uint32_t g)
{
    const ImVertex *v = d->vertices;
    const float *p = v[d->indices[g == 0 ? 0u : d->cellRunEnd[g - 1] * 3u]].pos;
    return p[2] / p[3];
}

/* The on-screen pixels of a segment's layers nearer than its farthest one: its pixels by their share of the triangles' area. */
static float nearer_pixels(unsigned segment)
{
    const HazeSegment *s = &sSegments[segment - 1u];
    float nearer = 0.0f, all = 0.0f, z = 0.0f, w = 0.0f, scale = 0.0f; /* a sprite's triangles, and mostly the next one's, share z and w */
    int isNearer = 0;
    for (unsigned i = s->first; i < s->end; i++) {
        const Draw *d = &sDraws[i];
        if (d->segment != segment) continue;
        for (uint32_t g = 0; g < d->cellRuns; g++) {
            const float area = d->cellMaps[g].area;
            all += area;
            if (run_depth(d, g) < s->far) nearer += area;
        }
        if (d->cellRuns != 0) continue;
        if (d->sprites) {
            const ImVertex *v = d->vertices;
            for (const GxmSprite *p = d->placed, *end = p + d->indexCount / GXM_SPRITE_INDICES; p < end; p++, v += GXM_SPRITE_CORNERS) {
                const float area = (p->twice[0] + p->twice[1]) * 0.5f;
                all += area;
                if (v->pos[2] / v->pos[3] < s->far) nearer += area;
            }
            continue;
        }
        const uint32_t triangles = triangle_count(d->primitive, d->indexCount);
        for (uint32_t k = 0; k < triangles; k++) {
            uint32_t corner[3];
            triangle_at(d->primitive, d->indices, k, corner);
            const ImVertex *v = d->vertices;
            const float *a = v[corner[0]].pos, *b = v[corner[1]].pos, *c = v[corner[2]].pos;
            if (a[2] != z || a[3] != w) {
                z = a[2], w = a[3];
                scale = 0.125f * (float)WIDTH * (float)HEIGHT / (w * w);
                isNearer = z / w < s->far;
            }
            const float area = fabsf((b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1])) * scale;
            all += area;
            if (isNearer) nearer += area;
        }
    }
    return all > 0.0f ? s->pixels * nearer / all : 0.0f;
}

/* How far a segment's layers reach: the largest clip w of its triangles. */
static float haze_farthest(unsigned segment)
{
    const HazeSegment *s = &sSegments[segment - 1u];
    float far = 0.0f;
    for (unsigned i = s->first; i < s->end; i++) {
        const Draw *d = &sDraws[i];
        if (d->segment != segment) continue;
        const ImVertex *v = d->vertices;
        for (uint32_t g = 0; g < d->cellRuns; g++) far = gxm_maxf(far, v[d->indices[g == 0 ? 0u : d->cellRunEnd[g - 1] * 3u]].pos[3]);
        for (uint32_t k = d->cellRuns != 0 ? d->indexCount : 0u; k < d->indexCount; k++) far = gxm_maxf(far, v[d->indices[k]].pos[3]);
    }
    return far;
}

/* Adds what solid d hides of the layers no farther than far (clip z / w) and farW (clip w) to the tiles: nothing when it lies wholly behind them. An Im
 * draw's place is not looked at but for its box. Returns the layers' pixels drawn again for it (gxm_haze_tiles_add). */
static float haze_tiles_solid(GxmHazeTiles *tiles, const GxmHazeLayers *layers, Draw *d, float far, float farW)
{
    float box[6][4];
    float back[16]; /* the view with clip w negated: its farthest is the nearest */
    if (d->kind == MESH && !d->rays) {
        memcpy(back, d->u, sizeof back);
        for (int k = 12; k < 16; k++) back[k] = -back[k];
    }
    if (d->kind == MESH && !d->rays && d->weights == 0) {
        const float *b = sMeshBucketBox[d->geometry][d->bucket];
        const float share = gxm_haze_nearer_share(-gxm_box_farthest(b, b + 3, d->bones, back), gxm_box_farthest(b, b + 3, d->bones, d->u), farW);
        if (share == 0.0f) return 0.0f;
        const int count = gxm_haze_nearer_boxes(b, b + 3, d->bones, d->u, far, (float)WIDTH, (float)HEIGHT, box);
        return gxm_haze_tiles_add(tiles, layers, (const float (*)[4])box, count, share);
    }
    float share = 1.0f;
    if (d->kind == MESH && !d->rays) {
        const GxmBucketBones *b = &sMeshBucketBones[d->geometry][d->bucket];
        share = gxm_haze_nearer_share(-gxm_spheres_farthest(b, d->bones, back), gxm_spheres_farthest(b, d->bones, d->u), farW);
        if (share == 0.0f) return 0.0f;
        const uint16_t whole[4] = {0, 0, WIDTH, HEIGHT};
        float view[16];
        gxm_haze_view(d->u, whole, (float)WIDTH, (float)HEIGHT, view);
        if (mesh_outside(d, view)) return 0.0f;
        gxm_haze_behind_view(d->u, far, view);
        if (mesh_outside(d, view)) return 0.0f;
    }
    uint16_t kept[4];
    memcpy(kept, d->box, sizeof kept);
    if (d->kind != MESH || !d->rays) reach_box(d);
    for (int k = 0; k < 4; k++) box[0][k] = (float)d->box[k];
    memcpy(d->box, kept, sizeof kept);
    return gxm_haze_tiles_add(tiles, layers, (const float (*)[4])box, 1, share);
}

/* Adds draw d's layers nearer than far to the tiles, a cut one's by its cells' share. */
static void haze_layers_draw(GxmHazeLayers *layers, const Draw *d, float far)
{
    if (d->cellRuns != 0) {
        float all = 0.0f;
        for (uint32_t g = 0; g < d->cellRuns; g++) all += d->cellMaps[g].area;
        const float share = all > 0.0f ? d->cutPixels / all : 0.0f;
        for (uint32_t g = 0; g < d->cellRuns; g++)
            if (run_depth(d, g) < far) gxm_haze_layers_add(layers, d->cellMaps[g].box, d->cellMaps[g].area * share);
        return;
    }
    const ImVertex *v = d->vertices;
    if (d->sprites) {
        for (const GxmSprite *p = d->placed, *end = p + d->indexCount / GXM_SPRITE_INDICES; p < end; p++, v += GXM_SPRITE_CORNERS) {
            if (!(v->pos[2] / v->pos[3] < far)) continue;
            float box[2][4];
            gxm_sprite_half_box(p, 0, box[0]);
            gxm_sprite_half_box(p, 1, box[1]);
            const int one = memcmp(box[0], box[1], sizeof box[0]) == 0;
            gxm_haze_layers_add(layers, box[0], (p->twice[0] + (one ? p->twice[1] : 0.0f)) * 0.5f);
            if (!one) gxm_haze_layers_add(layers, box[1], p->twice[1] * 0.5f);
        }
        return;
    }
    const uint32_t triangles = triangle_count(d->primitive, d->indexCount);
    float w = 0.0f, over = 0.0f; /* a sprite's corners share w */
    float last[4] = {0}, pixels = 0.0f; /* a sprite's two triangles fill one box */
    float clipZ = 0.0f, depth = 0.0f;
    for (uint32_t k = 0; k < triangles; k++) {
        uint32_t corner[3];
        triangle_at(d->primitive, d->indices, k, corner);
        float x[3], y[3], z = INFINITY;
        for (int c = 0; c < 3; c++) {
            const float *p = v[corner[c]].pos;
            if (p[2] != clipZ || p[3] != w) clipZ = p[2], w = p[3], over = 1.0f / w, depth = clipZ / w; /* as haze_depth's: the farthest is not nearer */
            x[c] = (p[0] * over + 1.0f) * 0.5f * (float)WIDTH;
            y[c] = (1.0f - p[1] * over) * 0.5f * (float)HEIGHT;
            z = gxm_minf(z, depth);
        }
        if (!(z < far)) continue;
        const float box[4] = {gxm_minf(x[0], gxm_minf(x[1], x[2])), gxm_minf(y[0], gxm_minf(y[1], y[2])), gxm_maxf(x[0], gxm_maxf(x[1], x[2])), gxm_maxf(y[0], gxm_maxf(y[1], y[2]))};
        if (box[0] != last[0] || box[1] != last[1] || box[2] != last[2] || box[3] != last[3]) {
            gxm_haze_layers_add(layers, last, pixels);
            memcpy(last, box, sizeof last);
            pixels = 0.0f;
        }
        pixels += fabsf((x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])) * 0.5f;
    }
    gxm_haze_layers_add(layers, last, pixels);
}

/* Adds to the frame the on-screen pixels of a segment's layers the main target draws again after its composite: those nearer than its farthest one, where the
 * scene is. Each solid only adds to them, so it stops at the first that takes the frame's cost past `line`. */
static void haze_redrawn(GxmHazeFrame *f, unsigned segment, float line)
{
    static GxmHazeTiles tiles;
    static GxmHazeLayers layers;
    const HazeSegment *s = &sSegments[segment - 1u];
    const float far = s->far, farW = haze_farthest(segment), weight = haze_weight(s);
    memset(&tiles, 0, sizeof tiles);
    memset(&layers, 0, sizeof layers);
    for (unsigned i = s->first; i < s->end; i++)
        if (sDraws[i].segment == segment) haze_layers_draw(&layers, &sDraws[i], far);
    gxm_haze_layers_sum(&layers);
    for (unsigned i = s->solidsFrom; i < s->first && gxm_haze_frame_ns(f) <= line; i++)
        if (haze_solid_kind(&sDraws[i]) >= GXM_HAZE_SOLID) f->redrawn += haze_tiles_solid(&tiles, &layers, &sDraws[i], far, farW) * weight;
}

/* An Im draw's, or a mesh of light rays', on-screen pixels: a cut one's inside its cells, the triangles that change a colour alone when they are known. */
static float drawn_pixels(const Draw *d)
{
    const ImVertex *v = d->vertices;
    const uint16_t *kept = d->seen != NULL ? d->seen : d->indices;
    const uint32_t triangles = d->seen != NULL ? d->seenCount / 3 : triangle_count(d->primitive, d->indexCount);
    const SceGxmPrimitiveType primitive = d->seen != NULL ? SCE_GXM_PRIMITIVE_TRIANGLES : d->primitive;
    float pixels = 0.0f, whole = 0.0f;
    for (uint32_t i = 0; i < triangles; i++) {
        const uint32_t first = primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? i * 3 : i;
        float x[3], y[3];
        for (uint32_t k = 0; k < 3; k++) {
            const float *p = v[kept[primitive == SCE_GXM_PRIMITIVE_TRIANGLE_FAN && k == 0 ? 0 : first + k]].pos;
            x[k] = (p[0] / p[3] + 1.0f) * 0.5f * (float)WIDTH;
            y[k] = (1.0f - p[1] / p[3]) * 0.5f * (float)HEIGHT;
        }
        whole += fabsf((x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])) * 0.5f;
        for (int k = 0; k < 3; k++) {
            x[k] = gxm_minf(gxm_maxf(x[k], 0.0f), (float)WIDTH);
            y[k] = gxm_minf(gxm_maxf(y[k], 0.0f), (float)HEIGHT);
        }
        pixels += fabsf((x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])) * 0.5f;
    }
    return d->cellRuns != 0 && whole > 0.0f ? d->cutPixels * pixels / whole : pixels;
}

/* A draw of the main target outside the segments whose pixels the frame's cost counts. */
static int haze_frame_blended(const Draw *d)
{
    return d->pass == 0 && d->blend != 0 && d->kind != CLEAR && d->segment == 0 && d->fused != FUSED_AGAIN;
}

/* The frame's GPU cost with every segment's layers redrawn where its composite's one depth fails (hazedepth.h), as far as its side of `line` tells
 * gxm_haze_soft: no part is below 0, so the parts are added from the cheapest to know to the dearest, only until the sum is past the line, or
 * could not pass it with every layer drawn again. */
static float haze_frame_ns(float line)
{
    GxmHazeFrame f = {0};
    float redrawnMost = 0.0f;
    for (unsigned i = 0; i < sDrawCount; i++) {
        const Draw *d = &sDraws[i];
        f.meshes += (float)(d->kind == MESH && d->segment == 0 && d->fused != FUSED_AGAIN);
    }
    for (const HazeSegment *s = sSegments; s < sSegments + sSegmentCount; s++) {
        for (int r = 0; r < HAZE_ROWS; r++) f.composites += (s->row[r][1] - s->row[r][0]) * (float)HAZE_ROW;
        f.layers += s->pixels;
        redrawnMost += s->redrawnMost * haze_weight(s);
    }
    for (unsigned i = 0; i < sDrawCount; i++) {
        const Draw *d = &sDraws[i];
        if (!haze_frame_blended(d) || (d->kind == MESH && !d->rays)) continue;
        if (gxm_haze_frame_ns(&f) > line) return gxm_haze_frame_ns(&f);
        f.imPixels += drawn_pixels(d);
    }
    for (unsigned i = 0; i < sDrawCount; i++) {
        Draw *d = &sDraws[i];
        if (!haze_frame_blended(d) || d->kind != MESH || d->rays) continue;
        if (gxm_haze_frame_ns(&f) > line) return gxm_haze_frame_ns(&f);
        uint16_t kept[4];
        memcpy(kept, d->box, sizeof kept);
        reach_box(d);
        if (d->box[2] > d->box[0] && d->box[3] > d->box[1]) f.meshPixels += (float)(d->box[2] - d->box[0]) * (float)(d->box[3] - d->box[1]);
        memcpy(d->box, kept, sizeof kept);
    }
    GxmHazeFrame most = f;
    most.redrawn = redrawnMost * 1.001f; /* the sums' rounding */
    if (gxm_haze_frame_ns(&most) < line) return gxm_haze_frame_ns(&most);
    for (unsigned segment = 1; segment <= sSegmentCount && gxm_haze_frame_ns(&f) <= line; segment++) haze_redrawn(&f, segment, line);
    return gxm_haze_frame_ns(&f);
}

/* Drawing a segment's layers against the solids' depth on the haze target saves `least` at least (hazedepth.h), `nearer` being nearer_pixels by the
 * segment's weight. The layers keep the order recorded there, so one blended over the others covers what it covers at full size, and what a solid
 * hides of any is left out before the next. When it pays with every solid before the segment drawn, none is looked for here. */
static int segment_depth_pays(unsigned segment, float nearer, float least)
{
    const HazeSegment *s = &sSegments[segment - 1u];
    uint32_t solids = 0, indices = 0;
    for (unsigned i = s->solidsFrom; i < s->first; i++) {
        if (haze_solid_kind(&sDraws[i]) < GXM_HAZE_SOLID) continue;
        solids++;
        indices += sDraws[i].indexCount;
    }
    if (gxm_haze_depth_gain(nearer, solids, indices) >= least) return 1;
    solids = indices = 0;
    for (unsigned i = s->solidsFrom; i < s->first && gxm_haze_depth_gain(nearer, solids, indices) >= least; i++) {
        if (!haze_solid_in(i, segment)) continue;
        solids++;
        indices += sDraws[i].indexCount;
    }
    return gxm_haze_depth_gain(nearer, solids, indices) >= least;
}

/* What a segment must save against the solids' depth, and the frame's cost that makes it heavy (gxm_haze_soft). */
static GxmHazeHold *haze_hold(void)
{
    static GxmHazeHold live, alone;
    alone = (GxmHazeHold){0};
    return sLive ? &live : &alone;
}
static float haze_least(void) { return haze_hold()->soft ? GXM_HAZE_DEPTH_KEEP_NS : GXM_HAZE_DEPTH_LEAST_NS; }

/* Takes the segment sSegments[sSegmentCount] when it passes its own tests, else frees its draws (gxm_haze_ended). Adds what it saves. */
static int close_segment(float *saved)
{
    HazeSegment *s = &sSegments[sSegmentCount];
    gxm_rows_spans(&sSegmentRows, HAZE_ROWS, s->row);
    if (s->pixels >= sIm3dBest.pixels) sIm3dBest = *s;
    const float saves = segment_saves(s);
    const int passes = saves > 0.0f && s->fine <= s->area * (sDraws[s->first].blend == 4 ? HAZE_SUBTRACT_FINE_SHARE : HAZE_FINE_SHARE);
    int worth = 0;
    if (s->meshes != 0 && passes) {
        s->far = 1.0f; /* as far as any solid: its meshes' depths are not looked at */
        s->solidsFrom = haze_solids_from(s);
        sHazeViews[sSegmentCount].made = 0;
        for (unsigned i = s->solidsFrom; i < s->first; i++) sHazeSolid[i] &= (uint8_t)~(1u << sSegmentCount | 1u << (sSegmentCount + HAZE_SEGMENTS));
        worth = segment_depth_pays(sSegmentCount + 1u, saves / GXM_HAZE_REDRAW_NS, haze_least());
    }
    const int ended = gxm_haze_ended((int)s->meshes, passes, worth);
    if (ended == GXM_HAZE_TAKEN) {
        sSegmentCount++;
        *saved += saves;
        return ended;
    }
    for (unsigned i = s->first; i < s->end; i++) {
        if (sDraws[i].segment != sSegmentCount + 1u) continue;
        sDraws[i].segment = 0;
        sDraws[i].hazeMesh = 0;
    }
    return ended;
}

/* Which segments' layers are drawn against the solids' depth: those it pays for, in a frame that needs the time (gxm_haze_soft). Its outlines are coarser,
 * so any other frame draws them again at full size. The game's frames remember the one before; a replayed capture decides alone. */
static void segments_choose_depth(void)
{
    GxmHazeHold *hold = haze_hold();
    const float least = haze_least(), line = hold->soft ? GXM_HAZE_CALM_NS : GXM_HAZE_HEAVY_NS;
    float nearer[HAZE_SEGMENTS];
    int may = 0, pays = 0;
    for (unsigned k = 0; k < sSegmentCount; k++) {
        HazeSegment *s = &sSegments[k];
        nearer[k] = 0.0f;
        if (s->meshes != 0) { /* close_segment has its solids: a mesh spans depths, and no one depth would do for its composite */
            s->depth = 1;
            continue;
        }
        s->far = haze_depth(k + 1u, s->first, s->end);
        s->solidsFrom = haze_solids_from(s);
        s->depth = 0;
        nearer[k] = s->pixels * haze_weight(s);
        if (!BENCH_ASKS(hazeNoDepth) && nearer[k] * 1.001f >= least) nearer[k] = nearer_pixels(k + 1u) * haze_weight(s);
        else nearer[k] = 0.0f;
        may |= nearer[k] >= least;
    }
    const float frame = may ? haze_frame_ns(line) : 0.0f;
    if (may && (hold->soft || frame >= line)) {
        for (unsigned k = 0; k < sSegmentCount; k++) {
            if (sSegments[k].meshes != 0) continue;
            for (unsigned i = 0; i < sDrawCount; i++) sHazeSolid[i] &= (uint8_t)~(1u << k | 1u << (k + HAZE_SEGMENTS));
            sHazeViews[k].made = 0;
            if (nearer[k] >= least) pays |= sSegments[k].depth = segment_depth_pays(k + 1u, nearer[k], least);
        }
    }
    const int soft = gxm_haze_soft(hold, pays ? frame : 0.0f);
    for (unsigned k = 0; k < sSegmentCount; k++) sSegments[k].depth &= soft || sSegments[k].meshes != 0;
}

/* P3GXM_HAZE_LOWRES: the main target's segments, runs of haze_draw draws that each save more than their composite costs (segment_saves), when
 * together they save more than the target's scene costs, each with at most HAZE_FINE_SHARE of its area finer than the target, its additive layers
 * left out: each of those has at most HAZE_ADD_FINE_SHARE of its own finer than HAZE_ADD_FINE_SCALE. Layers blended Cd - Cs * As make segments of their
 * own: the frame less each in turn, clamped at 0, is the frame less their sum, whole levels both (GXM_GS_SUBTRACT_ALPHA), so the target
 * sums them and the composite takes the sum off. An added or subtracted layer joins the segment before it over draws that do the same
 * (hazejoin.h); one finer than the target is itself such a draw, and stays at full size. A coarse over-blended layer after a
 * segment mostly too fine starts its own (gxm_haze_apart). With finer the additive layers' own limits are HAZE_ADD_FINER_SCALE and _SHARE; without,
 * finerPixels gets the pixels of the layers those would let in. Returns what the segments save, ns. */
static float find_segments(int finer, float *finerPixels)
{
    const int addScale = finer ? HAZE_ADD_FINER_SCALE : HAZE_ADD_FINE_SCALE;
    const float addShare = finer ? HAZE_ADD_FINER_SHARE : HAZE_ADD_FINE_SHARE;
    float saves = 0.0f;
    *finerPixels = 0.0f;
    GxmHazeRun run = {0};
    sSegmentCount = 0;
    memset(&sIm3dBest, 0, sizeof sIm3dBest);
    for (unsigned i = 0; i <= sDrawCount; i++) {
        if (i == sDrawCount) {
            if (!run.open || sSegmentCount == HAZE_SEGMENTS) break;
            const unsigned first = sSegments[sSegmentCount].first;
            run = (GxmHazeRun){0};
            if (close_segment(&saves) == GXM_HAZE_AGAIN) i = first - 1u;
            continue;
        }
        Draw *d = &sDraws[i];
        d->segment = 0;
        if (d->pass != 0 || sSegmentCount == HAZE_SEGMENTS) continue;
        float fine = 0.0f;
        const int mesh = d->hazeMesh, layer = mesh || haze_draw(d);
        if (layer && d->sprites) place_sprites(d);
        const float area = layer && !mesh ? haze_area(d, &fine, d->blend == 2 ? addScale : P3GXM_HAZE_SCALE) : 0.0f;
        const int tooFine = layer && d->blend != 1 && fine > area * (d->blend == 4 ? HAZE_SUBTRACT_FINE_SHARE : addShare);
        if (tooFine && !finer && d->blend == 2) {
            float finest = 0.0f;
            haze_area(d, &finest, HAZE_ADD_FINER_SCALE);
            if (finest <= area * HAZE_ADD_FINER_SHARE) *finerPixels += drawn_pixels(d);
        }
        const HazeSegment *open = &sSegments[sSegmentCount];
        const int apart = layer && d->blend == 1 && run.open && gxm_haze_apart(open->area, open->fine, area, fine, HAZE_FINE_SHARE);
        const GxmHazeStep step = {d->blend, (uint8_t)layer, (uint8_t)(tooFine || (!mesh && one_way_mesh(d))), (uint8_t)apart};
        const int wasOpen = run.open, does = gxm_haze_step(&run, &step);
        if (does & GXM_HAZE_ENDS) {
            const unsigned first = open->first;
            if (close_segment(&saves) == GXM_HAZE_AGAIN) {
                run = (GxmHazeRun){0};
                i = first - 1u;
                continue;
            }
        }
        if (!(does & GXM_HAZE_JOINS) || sSegmentCount == HAZE_SEGMENTS) continue;
        HazeSegment *s = &sSegments[sSegmentCount];
        if (!wasOpen || (does & GXM_HAZE_ENDS)) {
            *s = (HazeSegment){.first = i};
            gxm_rows_clear(&sSegmentRows);
        }
        d->segment = (uint8_t)(sSegmentCount + 1u);
        s->end = i + 1;
        if (!run.gap) s->solidEnd = i + 1;
        segment_add(s, d, area, d->blend == 2 ? 0.0f : fine);
    }
    return saves;
}

static int mesh_may_layer(const Draw *d)
{
    return one_way_mesh(d) && d->pass == 0 && d->depthTest && d->mask == SCE_GXM_COLOR_MASK_ALL && d->alphaUnread && d->weights == 0 && !d->dual &&
           d->fix == 1.0f && !d->heapIndices && d->seen == NULL && !(d->u[58] > 0.0f) && !(d->u[59] > 0.0f) && sMeshIndices[d->geometry] != NULL;
}

/* The last draw that washes out what was drawn before it (gxm_haze_washes); 0 when none does. */
static unsigned washed_before(void)
{
    for (unsigned i = sDrawCount; i-- > 1;) {
        const Draw *d = &sDraws[i];
        if (d->pass != 0 || d->kind != IM2D || d->blend != 2 || textured(&d->texture) || d->depthTest || d->testMode != ALPHA_TEST_OFF || d->fix != 1.0f || d->fog ||
            triangle_count(d->primitive, d->indexCount) != 2u) continue;
        uint32_t corner[2][3];
        for (uint32_t t = 0; t < 2; t++) triangle_at(d->primitive, d->indices, t, corner[t]);
        const uint16_t six[6] = {(uint16_t)corner[0][0], (uint16_t)corner[0][1], (uint16_t)corner[0][2], (uint16_t)corner[1][0], (uint16_t)corner[1][1], (uint16_t)corner[1][2]};
        if (gxm_haze_washes(d->vertices, six)) return i;
    }
    return 0;
}

static void mark_mesh_layers(void)
{
    for (unsigned i = 0; i < sDrawCount; i++) sDraws[i].hazeMesh = 0;
    if (!P3GXM_HAZE_MESHES || BENCH_ASKS(hazeNoDepth)) return;
    const unsigned washed = washed_before();
    for (unsigned i = 0; i < washed; i++) {
        Draw *d = &sDraws[i];
        if (!mesh_may_layer(d)) continue;
        uint16_t kept[4];
        memcpy(kept, d->box, sizeof kept);
        reach_box(d);
        memcpy(d->hazeBox, d->box, sizeof kept);
        memcpy(d->box, kept, sizeof kept);
        const uint16_t *b = d->hazeBox;
        d->hazeMesh = b[2] > b[0] && b[3] > b[1] && (float)(b[2] - b[0]) * (float)(b[3] - b[1]) >= GXM_HAZE_MESH_PIXELS;
    }
}

static void choose_segments(int finer, float *finerPixels)
{
    if (find_segments(finer, finerPixels) <= HAZE_SCENE_NS) {
        for (unsigned i = 0; i < sDrawCount; i++) sDraws[i].segment = 0;
        sSegmentCount = 0;
    }
    segments_choose_depth();
}

static int find_im3d_haze(void)
{
    mark_mesh_layers();
    float finerPixels;
    choose_segments(gxm_haze_finer_held(&haze_hold()->finer), &finerPixels);
    if (finerPixels >= GXM_HAZE_FINER_PIXELS && gxm_haze_finer(&haze_hold()->finer, haze_frame_ns(GXM_HAZE_HEAVY_NS))) choose_segments(1, &finerPixels);
    if (sSegmentCount == 0) return 0;
    sHazeFirst = sSegments[0].first;
    sHazeEnd = sSegments[sSegmentCount - 1].end;
    return 1;
}

/* P3GXM_HAZE_LOWRES: the largest depth, as clip z / w, of any vertex in front of the camera of the depth-tested draws of a segment (1 for
 * sSegments[0]) or, segment 0, of the fused group: no tested fragment of theirs is farther. -2 when none is tested: the composite is then drawn untested. An untested draw is left out, so
 * where it reaches past that depth it is redrawn at full size outside HAZE_BEHIND. */
static float haze_depth(unsigned segment, unsigned first, unsigned end)
{
    float far = -2.0f, z = 0.0f, w = 0.0f; /* the last vertex's: a sprite has one of each */
    for (unsigned i = first; i < end; i++) {
        const Draw *d = &sDraws[i];
        if (d->pass != 0 || d->segment != segment || !d->depthTest) continue;
        const ImVertex *v = d->vertices;
        for (uint32_t k = 0; k < d->indexCount; k += d->sprites ? GXM_SPRITE_INDICES : 1u) {
            const float *p = v[d->indices[k]].pos;
            if (p[2] == z && p[3] == w) continue;
            z = p[2], w = p[3];
            if (w > 0.0f) far = gxm_maxf(far, z / w);
        }
    }
    return far;
}

/* Run g of cut draw d is its whole texture drawn as two triangles, facing the camera at one depth, in one colour. */
static int flat_sprite(const Draw *d, uint32_t g)
{
    const uint32_t first = g == 0 ? 0u : d->cellRunEnd[g - 1];
    if (d->cellRunEnd[g] - first != 2u) return 0;
    const uint16_t *corner = d->indices + first * 3u;
    const ImVertex *v = d->vertices, *a = &v[corner[0]];
    const float32x2_t zw = vld1_f32(a->pos + 2);
    const uint32x4_t colour = vreinterpretq_u32_f32(vld1q_f32(a->col));
    float32x2_t low = vld1_f32(a->uv), high = low;
    uint32x2_t same = vdup_n_u32(~0u);
    uint32x4_t differ = vdupq_n_u32(0);
#pragma GCC unroll 5
    for (int k = 1; k < 6; k++) {
        const ImVertex *p = &v[corner[k]];
        const float32x2_t uv = vld1_f32(p->uv);
        same = vand_u32(same, vceq_f32(vld1_f32(p->pos + 2), zw));
        differ = vorrq_u32(differ, veorq_u32(vreinterpretq_u32_f32(vld1q_f32(p->col)), colour));
        low = vmin_f32(low, uv);
        high = vmax_f32(high, uv);
    }
    /* The corners each triangle has, a bit each: three of the four, and the two triangles leave out opposite ones. */
    const uint32x2_t lane = vset_lane_u32(2u, vdup_n_u32(1u), 1);
    uint32x2_t has[2] = {vdup_n_u32(0), vdup_n_u32(0)};
#pragma GCC unroll 6
    for (int k = 0; k < 6; k++) {
        const float32x2_t uv = vld1_f32(v[corner[k]].uv);
        const uint32x2_t isHigh = vceq_f32(uv, high), at = vand_u32(isHigh, lane);
        same = vand_u32(same, vorr_u32(isHigh, vceq_f32(uv, low)));
        has[k / 3] = vorr_u32(has[k / 3], vshl_u32(vdup_n_u32(1u), vreinterpret_s32_u32(vpadd_u32(at, at))));
    }
    same = vand_u32(same, vand_u32(vceq_f32(low, vdup_n_f32(0.0f)), vceq_f32(high, vdup_n_f32(1.0f))));
    const uint32x2_t differs = vorr_u32(vorr_u32(vget_low_u32(differ), vget_high_u32(differ)), vmvn_u32(same));
    if (vget_lane_u64(vreinterpret_u64_u32(differs), 0) != 0) return 0;
    const unsigned one = vget_lane_u32(has[0], 0), other = vget_lane_u32(has[1], 0), leftOut = one ^ other;
    return (one | other) == 15u && (leftOut == 9u || leftOut == 6u);
}

/* A cut draw that haze_cells can write: every run a flat_sprite, no culling. */
static int batches(const Draw *d)
{
    if (d->cellRuns == 0 || d->cull != SCE_GXM_CULL_NONE) return 0;
    if (d->sprites) return 1;
    for (uint32_t g = 0; g < d->cellRuns; g++)
        if (!flat_sprite(d, g)) return 0;
    return 1;
}

/* The vertices haze_cells writes for cut draw d. */
static uint32_t haze_corners(const Draw *d)
{
    uint32_t corners = 0;
    for (uint32_t g = 0; g < d->cellRuns; g++) corners += d->cellMaps[g].strips == 0 ? 0u : (d->cellMaps[g].strips + 1u) * 4u;
    return corners;
}

/* The cells of cut draw d's runs at corner as triangle strips, end to end (support.h gxm_strip_open), with each run's texture coordinates and
 * colour. They keep the run's own z and w: z / w at w 1 is another float than the GPU's quotient, and where a layer meets the floor at the
 * same depth (boss-3200) one of the two passes the depth test and the other does not. */
static void haze_cells(const Draw *d, ImVertex *corner)
{
    unsigned width, height;
    target_size(d->pass, &width, &height);
    const int texH = (int)sceGxmTextureGetHeight(&d->texture);
    const ImVertex *vertices = d->vertices;
    for (uint32_t g = 0; g < d->cellRuns; g++) {
        const ImVertex *a = &vertices[d->indices[g == 0 ? 0u : d->cellRunEnd[g - 1] * 3u]];
        const CellMap *m = &d->cellMaps[g];
        if (m->strips == 0) continue;
        const GxmSupportBand *end = m->strip + m->strips;
        const GxmCellClip clip = gxm_cell_clip(m->map, (float)width * 0.5f, (float)height * 0.5f);
        const float32x2_t zw = vld1_f32(a->pos + 2);
        const float32x4_t colour = vld1q_f32(a->col);
        float32x4_t u, v;
        GxmStrip strip = gxm_strip_open(m->strip, m->growU, m->growV, texH, &u, &v);
        corner = write_corners(corner, &clip, u, v, zw, colour);
        for (const GxmSupportBand *band = m->strip + 1; band < end; band++) {
            gxm_strip_between(&strip, band, &u, &v);
            corner = write_corners(corner, &clip, u, v, zw, colour);
        }
        gxm_strip_close(&strip, &u, &v);
        corner = write_corners(corner, &clip, u, v, zw, colour);
    }
}

/* P3GXM_HAZE_LOWRES: a segment's runs of draws that one draw draws, on the haze target and again at full size: draws that batch, one after
 * another, of one texture and blend, their cells as one triangle strip in the draws' order, which is the order they blend in. A run of cells needs no stencil
 * mark, and the group no state between its runs: bossfine-2819's 88 runs were a mark and a draw each on both targets. A draw that does not
 * batch is drawn on its own between the batches before and after it. */
static void batch_haze(unsigned segment, SceSize *used)
{
    _Static_assert(sizeof(ImVertex) * 4u % 16u == 0, "one draw's cells follow the last's in the ring");
    Draw *first = NULL;
    const HazeSegment *s = &sSegments[segment - 1u];
    for (unsigned i = s->first; i < s->end; i++) {
        Draw *d = &sDraws[i];
        if (d->segment != segment) continue;
        d->hazeBatch = (HazeBatch){NULL, 0, 0};
        if (!batches(d)) {
            first = NULL;
            continue;
        }
        const uint32_t corners = haze_corners(d);
        if (corners > QUAD_CORNERS) {
            first = NULL;
            continue;
        }
        ImVertex *vertices = ring_reserve(used, corners * sizeof *vertices);
        if (vertices == NULL) { /* drawn on its own, as far as that fits */
            first = NULL;
            continue;
        }
        if (first == NULL || first->hazeBatch.corners + corners > QUAD_CORNERS || d->blend != first->blend || memcmp(&d->texture, &first->texture, sizeof d->texture) != 0) {
            first = d;
            d->hazeBatch.vertices = vertices;
        }
        haze_cells(d, vertices);
        first->hazeBatch.corners += corners;
        first->hazeBatch.end = i + 1;
    }
}

static void issue_haze_batch(const Draw *d, SceGxmFragmentProgram *fp)
{
    if (d->hazeBatch.corners == 0) return;
    gxm_want_raster(&sState, GXM_RASTER_CULL, SCE_GXM_CULL_NONE);
    sState.want.vp = d->vp;
    sState.want.stream[0] = d->hazeBatch.vertices;
    sState.want.fp = fp;
    gxm_want_texture(&sState, sTexUnit, &d->texture);
    gxm_draw(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, sStripIndices, d->hazeBatch.corners);
}

/* P3GXM_HAZE_LOWRES: the segments on the haze target, untested (the comment at the switch), its own scene before the main scene, each in its
 * slot (haze_slot). */
static void fused_haze_scene(SceSize *used);
static void haze_slot(unsigned segment, SceSize *used);

static void haze_scene(SceSize *used)
{
    if (sHazeFused) {
        fused_haze_scene(used);
        return;
    }
    const unsigned height = HAZE_SLOT_H * sSegmentCount;
    begin_scene(render_target(HAZE_W, height), NULL, &sHazeColour[sSegmentCount - 1], HAZE_W, height, &sHazeDepth);
    static const uint16_t strip[4] = {0, 1, 2, 3};
    const ImVertex clear[4] = {{{-1, -1, 0, 1}, {0, 0, 0, 1}, {0}, 1}, {{1, -1, 0, 1}, {0, 0, 0, 1}, {0}, 1},
                               {{-1, 1, 0, 1}, {0, 0, 0, 1}, {0}, 1}, {{1, 1, 0, 1}, {0, 0, 0, 1}, {0}, 1}};
    set_depth(0, 0);
    sState.want.vp = sImVp;
    sState.want.stream[0] = ring(used, clear, sizeof clear);
    sState.want.fp = blended_with(0, &sImProg, 0, SCE_GXM_COLOR_MASK_ALL);
    gxm_draw(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, ring(used, strip, sizeof strip), 4);
    for (unsigned segment = 1; segment <= sSegmentCount; segment++) haze_slot(segment, used);
    const int err = sceGxmEndScene(sCtx, NULL, NULL);
    if (err < 0) fail("sceGxmEndScene (the haze)", err);
}

/* The solids before a segment (haze_solid_in) into its slot's depth, no colour, in the order recorded: the smallest mesh program that places
 * their vertices, the fragment program disabled; a tested one by its own programs. The vertex programs all pair with the generic one's fragment programs. */
static void haze_solids(const HazeSegment *s, SceSize *used)
{
    const unsigned segment = (unsigned)(s - sSegments) + 1u;
    gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
    gxm_want_raster(&sState, GXM_RASTER_PROGRAM, SCE_GXM_FRAGMENT_PROGRAM_DISABLED);
    const float *paletteBones = NULL;
    const void *palette = NULL;
    for (unsigned i = s->solidsFrom; i < s->first; i++) {
        const Draw *d = &sDraws[i];
        if (!haze_solid_in(i, segment)) continue;
        const int mesh = d->kind == MESH && !d->rays, tested = haze_solid_kind(d) == GXM_HAZE_TESTED;
        set_depth(d->depthTest, 1);
        gxm_want_raster(&sState, GXM_RASTER_PROGRAM, tested ? SCE_GXM_FRAGMENT_PROGRAM_ENABLED : SCE_GXM_FRAGMENT_PROGRAM_DISABLED);
        gxm_want_raster(&sState, GXM_RASTER_CULL, (SceGxmCullMode)d->cull);
        sState.want.stream[0] = mesh ? d->vertices : ring(used, d->vertices, d->vertexBytes);
        sState.want.vp = sImVp;
        sState.want.u = NULL;
        if (mesh) {
            const unsigned skin = d->weights == 0 ? 0u : MV_SKINNED | (d->weights - 1u) << MV_WEIGHTS_SHIFT;
            sState.want.vp = sMeshPrograms[skin].vp;
            sState.vertexParameter = sMeshPrograms[skin].u;
            sState.want.u = d->u;
            if (d->bones != paletteBones) {
                palette = ring(used, d->bones, d->boneCount * 12 * sizeof(float));
                paletteBones = d->bones;
            }
            if (palette == NULL) continue;
            sState.want.palette = palette;
        }
        sState.want.fp = blended_with(0, mesh ? &sMeshProg : &sImProg, 0, SCE_GXM_COLOR_MASK_ALL);
        if (tested) {
            sState.want.vp = d->vp;
            if (mesh) sState.vertexParameter = d->uniforms;
            gxm_want_texture(&sState, sTexUnit, &d->texture);
            sState.want.fp = blended_with(d->variant[0], program_before(d), 0, SCE_GXM_COLOR_MASK_NONE);
            fragment_uniforms(d, 0);
        }
        gxm_draw(d->primitive, mesh && !d->heapIndices ? d->indices : ring(used, d->indices, d->indexCount * 2), d->indexCount);
    }
    gxm_want_raster(&sState, GXM_RASTER_PROGRAM, SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    sState.want.u = NULL;
}

/* A mesh layer on the haze target, added up whether it adds or subtracts: its alpha is the one it blends by at full size. */
static void haze_mesh(const Draw *d, SceSize *used)
{
    const ImCopy copy = d->rays ? ring_named(used, d, d->indices, d->indexCount) : (ImCopy){d->vertices, d->indices};
    const void *palette = d->rays ? NULL : ring(used, d->bones, d->boneCount * 12 * sizeof(float));
    if (copy.vertices == NULL || copy.indices == NULL || (!d->rays && palette == NULL)) return;
    set_depth(1, 0);
    gxm_want_raster(&sState, GXM_RASTER_CULL, (SceGxmCullMode)d->cull);
    gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
    gxm_want_texture(&sState, sTexUnit, &d->texture);
    sState.want.vp = d->vp;
    sState.want.stream[0] = copy.vertices;
    if (!d->rays) {
        sState.vertexParameter = d->uniforms;
        sState.want.u = d->u;
        sState.want.palette = palette;
    }
    sState.want.fp = blended_with(d->variant[0], program_before(d), BLEND_HAZE_SUM, SCE_GXM_COLOR_MASK_ALL);
    fragment_uniforms(d, 0);
    gxm_draw(d->primitive, copy.indices, d->indexCount);
}

/* A segment on its slot of the haze target. A batch (batch_haze) is one draw. Each run of any other cut draw is drawn inside its cells, as
 * draw_pass draws it, with the haze target's own stencil; an uncut one is drawn whole, or only its triangles drop_unseen keeps: the rest
 * have alpha 0, which changes nothing here. A segment that keeps the solids' depth (HazeSegment.depth) is tested against it. */
static void haze_slot(unsigned segment, SceSize *used)
{
    const HazeSegment *s = &sSegments[segment - 1u];
    const unsigned top = HAZE_SLOT_H * (segment - 1u);
    sceGxmSetViewport(sCtx, HAZE_W / 2.0f, HAZE_W / 2.0f, (float)top + HAZE_H / 2.0f, -HAZE_H / 2.0f, 0.5f, 0.5f);
    sGxmCount.calls++;
    gxm_want_clip(&sState, 0, top, HAZE_W - 1, top + HAZE_SLOT_H - 1);
    batch_haze(segment, used);
    if (s->depth) haze_solids(s, used);
    unsigned ref = 0;
    for (unsigned i = s->first; i < s->end; i++) {
        const Draw *d = &sDraws[i];
        if (d->segment != segment) continue;
        if (d->hazeMesh) {
            haze_mesh(d, used);
            continue;
        }
        SceGxmFragmentProgram *fp = d->blend == 4 ? sHazeSumFp : d->blend == 2 ? sHazeAddFp : sHazeFp;
        if (d->hazeBatch.end != 0) {
            set_depth(s->depth, 0);
            gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
            issue_haze_batch(d, fp);
            i = d->hazeBatch.end - 1;
            continue;
        }
        gxm_want_texture(&sState, sTexUnit, &d->texture);
        if (d->cellRuns == 0) {
            const uint32_t count = d->seen != NULL ? d->seenCount : d->indexCount;
            if (count == 0) continue;
            const ImCopy copy = ring_named(used, d, d->seen != NULL ? d->seen : d->indices, count);
            set_depth(s->depth, 0);
            gxm_want_raster(&sState, GXM_RASTER_CULL, (SceGxmCullMode)d->cull);
            sState.want.vp = d->vp;
            sState.want.stream[0] = copy.vertices;
            gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
            sState.want.fp = fp;
            gxm_draw(d->primitive, copy.indices, count);
            continue;
        }
        const void *stream = ring(used, d->vertices, d->vertexBytes);
        const uint16_t *idx = ring(used, d->indices, d->indexCount * 2);
        for (uint32_t g = 0, first = 0; g < d->cellRuns; first = d->cellRunEnd[g++]) {
            if (d->cellMaps[g].bands == 0) continue;
            stencil_cells(d, g, next_stencil_ref(0, &ref, used), 0, used);
            set_depth(s->depth, 0);
            sState.want.vp = d->vp;
            sState.want.stream[0] = stream;
            gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
            sState.want.fp = fp;
            gxm_draw(d->primitive, idx + first * 3u, (d->cellRunEnd[g] - first) * 3u);
        }
    }
}

/* sHazeBox in clip space, grown by grow pixels: x0, y0 (bottom), x1, y1 (top). */
static void haze_box_clip(int grow, float out[4])
{
    const float x0 = gxm_maxf(0.0f, (float)sHazeBox[0] - (float)grow), y0 = gxm_maxf(0.0f, (float)sHazeBox[1] - (float)grow);
    const float x1 = gxm_minf((float)WIDTH, (float)sHazeBox[2] + (float)grow), y1 = gxm_minf((float)HEIGHT, (float)sHazeBox[3] + (float)grow);
    out[0] = x0 / (float)WIDTH * 2.0f - 1.0f, out[2] = x1 / (float)WIDTH * 2.0f - 1.0f;
    out[1] = 1.0f - y1 / (float)HEIGHT * 2.0f, out[3] = 1.0f - y0 / (float)HEIGHT * 2.0f;
}

/* P3GXM_HAZE_FUSED: layers a and b of the haze group draw alike, so one draw may draw both: the same textures (each with its stamp's),
 * program, uniforms, cull and primitive, and, when the draw is depth-tested, the same test; and each pair's stamp has as many vertices as
 * its layer, so a pair's vertices start at the same place in both streams. */
static int same_fused_state(const Draw *a, const Draw *b, int tested)
{
    const Draw *stampA = a - 1, *stampB = b - 1;
    return memcmp(&a->texture, &b->texture, sizeof a->texture) == 0 && memcmp(&stampA->texture, &stampB->texture, sizeof a->texture) == 0 &&
           a->variant[0] == b->variant[0] && a->blend == b->blend && a->mask == b->mask && a->cull == b->cull && a->fix == b->fix &&
           memcmp(a->fogColour, b->fogColour, sizeof a->fogColour) == 0 && a->primitive == b->primitive &&
           (a->primitive == SCE_GXM_PRIMITIVE_TRIANGLES || a->primitive == SCE_GXM_PRIMITIVE_TRIANGLE_STRIP) &&
           stampA->vertexBytes == a->vertexBytes && stampB->vertexBytes == b->vertexBytes && (!tested || a->depthTest == b->depthTest);
}

/* P3GXM_HAZE_FUSED: the layer after the run of the haze group's layers from layer i that one draw draws (same_fused_state), its indices
 * within 16 bits. */
static unsigned fused_run_end(unsigned i, int tested)
{
    uint32_t vertices = sDraws[i].vertexBytes / sizeof(ImVertex);
    unsigned end = i + 2;
    for (; end < sHazeEnd && same_fused_state(&sDraws[i], &sDraws[end], tested); end += 2) {
        vertices += sDraws[end].vertexBytes / sizeof(ImVertex);
        if (vertices > 65536u) break;
    }
    return end;
}

/* P3GXM_HAZE_FUSED: the layers i, i + 2, ... before end (fused_run_end) with their stamps as one draw, each pair whole (or only the
 * triangles drop_unseen keeps), in order. Each stream holds the pairs' vertices end to end, a pair's indices offset by its first. Strips
 * join into one strip through repeated indices, whose triangles have no area, each pair's starting on an even triangle so the GPU takes
 * its triangles with their vertices in the order it takes them from the pair alone. The layer's texture is bound. */
static void issue_fused_run(unsigned i, unsigned end, SceGxmFragmentProgram *fp, SceSize *used)
{
    const int strip = sDraws[i].primitive == SCE_GXM_PRIMITIVE_TRIANGLE_STRIP;
    SceSize layerBytes = 0, stampBytes = 0;
    uint32_t indexBound = 0;
    for (unsigned k = i; k < end; k += 2) {
        layerBytes += sDraws[k].vertexBytes;
        stampBytes += sDraws[k - 1].vertexBytes;
        indexBound += sDraws[k].indexCount + 3u;
    }
    uint8_t *layers = ring_reserve(used, layerBytes), *stamps = ring_reserve(used, stampBytes);
    uint16_t *indices = ring_reserve(used, indexBound * sizeof *indices);
    if (layers == NULL || stamps == NULL || indices == NULL) return;
    uint32_t count = 0, base = 0;
    uint16_t last = 0; /* indices[count - 1], kept here: the ring is uncached, and a read from it waits on memory */
    SceSize layerAt = 0, stampAt = 0;
    for (unsigned k = i; k < end; k += 2) {
        const Draw *layer = &sDraws[k], *stamp = &sDraws[k - 1];
        const uint16_t *kept = layer->seen != NULL ? layer->seen : layer->indices;
        const uint32_t keptCount = layer->seen != NULL ? layer->seenCount : layer->indexCount;
        memcpy(layers + layerAt, layer->vertices, layer->vertexBytes);
        memcpy(stamps + stampAt, stamp->vertices, stamp->vertexBytes);
        if (strip && count != 0 && keptCount != 0) {
            indices[count++] = last;
            do indices[count++] = (uint16_t)(kept[0] + base);
            while (count & 1u);
        }
        for (uint32_t n = 0; n < keptCount; n++) indices[count++] = (uint16_t)(kept[n] + base);
        if (keptCount != 0) last = (uint16_t)(kept[keptCount - 1] + base);
        layerAt += layer->vertexBytes;
        stampAt += stamp->vertexBytes;
        base += layer->vertexBytes / sizeof(ImVertex);
    }
    if (count == 0) return;
    sState.want.stream[0] = layers;
    issue_fused(&sDraws[i], stamps, &sDraws[i - 1].texture, indices, count, fp);
}

/* P3GXM_HAZE_FUSED: the fused group on the half-size target, untested, each pair whole (the stamp's alpha is 0 outside its support, which
 * changes nothing here). The target is cleared over the box grown by a target pixel, which the composite's filter reaches. */
static void fused_haze_scene(SceSize *used)
{
    begin_scene(render_target(FUSED_HAZE_W, FUSED_HAZE_H), NULL, &sFusedHazeColour, FUSED_HAZE_W, FUSED_HAZE_H, &sFusedHazeDepth);
    static const uint16_t strip[4] = {0, 1, 2, 3};
    float b[4];
    haze_box_clip(2 * FUSED_HAZE_SCALE, b);
    const ImVertex clear[4] = {{{b[0], b[1], 0, 1}, {0, 0, 0, 1}, {0}, 1}, {{b[2], b[1], 0, 1}, {0, 0, 0, 1}, {0}, 1},
                               {{b[0], b[3], 0, 1}, {0, 0, 0, 1}, {0}, 1}, {{b[2], b[3], 0, 1}, {0, 0, 0, 1}, {0}, 1}};
    set_depth(0, 0);
    gxm_want_raster(&sState, GXM_RASTER_CULL, SCE_GXM_CULL_NONE);
    gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
    sState.want.vp = sImVp;
    sState.want.stream[0] = ring(used, clear, sizeof clear);
    sState.want.fp = blended_with(0, &sImProg, 0, SCE_GXM_COLOR_MASK_ALL);
    gxm_draw(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, ring(used, strip, sizeof strip), 4);
    for (unsigned i = sHazeFirst + 1, end; i < sHazeEnd; i = end) {
        const Draw *d = &sDraws[i];
        end = fused_run_end(i, 0);
        gxm_want_raster(&sState, GXM_RASTER_CULL, (SceGxmCullMode)d->cull);
        gxm_want_texture(&sState, sTexUnit, &d->texture);
        issue_fused_run(i, end, fused_haze_fp(d->variant[0]), used);
    }
    const int err = sceGxmEndScene(sCtx, NULL, NULL);
    if (err < 0) fail("sceGxmEndScene (the fused haze)", err);
}

/* A rectangle of the composite, x0 to x1 and y0 to y1 in pixels, at depth z, its texture's v from v0 to v1, its corners in sQuadIndices'
 * order: around its edge. */
static void composite_rectangle(ImVertex corner[4], float x0, float y0, float x1, float y1, float v0, float v1, float z)
{
    for (int k = 0; k < 4; k++) {
        const float x = k == 1 || k == 2 ? x1 : x0, y = k >= 2 ? y1 : y0;
        corner[k] = (ImVertex){{x / (float)WIDTH * 2.0f - 1.0f, 1.0f - y / (float)HEIGHT * 2.0f, z, 1}, {1, 1, 1, 1}, {x / (float)WIDTH, k >= 2 ? v1 : v0}, 1};
    }
}

/* The composite of a segment: its rows, sampling its slot. The outer half texel at the frame's top and bottom is its own rectangle, its v held
 * at the edge texel's centre, as the target's edge would clamp it: past it lies another slot. Returns the vertices. */
static uint32_t segment_composite(unsigned segment, float z, ImVertex *corner)
{
    const HazeSegment *s = &sSegments[segment - 1u];
    const float half = P3GXM_HAZE_SCALE * 0.5f, texel = 1.0f / (float)(HAZE_SLOT_H * HAZE_SEGMENTS), top = (float)(HAZE_SLOT_H * (segment - 1u));
    uint32_t corners = 0;
    for (int r = 0; r < HAZE_ROWS; r++) {
        const float x0 = s->row[r][0], x1 = s->row[r][1];
        if (x1 <= x0) continue;
        const float edges[4] = {(float)(r * HAZE_ROW), r == 0 ? half : (float)(r * HAZE_ROW), r == HAZE_ROWS - 1 ? (float)HEIGHT - half : (float)((r + 1) * HAZE_ROW),
                                r == HAZE_ROWS - 1 ? (float)HEIGHT : (float)((r + 1) * HAZE_ROW)};
        for (int part = 0; part < 3; part++) {
            const float y0 = edges[part], y1 = edges[part + 1];
            if (y1 <= y0) continue;
            const float t0 = part == 0 ? half : y0, t1 = part == 2 ? (float)HEIGHT - half : y1;
            composite_rectangle(corner + corners, x0, y0, x1, y1, (top + t0 / P3GXM_HAZE_SCALE) * texel, (top + t1 / P3GXM_HAZE_SCALE) * texel, z);
            corners += 4;
        }
    }
    return corners;
}

/* The pixels a segment's composite lies in: a box of whole rows. */
static void segment_box(const HazeSegment *s, uint16_t box[4])
{
    float x0 = (float)WIDTH, x1 = 0.0f;
    int top = HAZE_ROWS, bottom = 0;
    for (int r = 0; r < HAZE_ROWS; r++) {
        if (s->row[r][1] <= s->row[r][0]) continue;
        x0 = gxm_minf(x0, s->row[r][0]), x1 = gxm_maxf(x1, s->row[r][1]);
        if (top == HAZE_ROWS) top = r;
        bottom = r + 1;
    }
    box[0] = (uint16_t)x0, box[2] = (uint16_t)gxm_ceilf(x1);
    box[1] = (uint16_t)(top * HAZE_ROW), box[3] = (uint16_t)(bottom * HAZE_ROW < HEIGHT ? bottom * HAZE_ROW : HEIGHT);
}

/* The composite of a segment whose layers met the solids' depth on the haze target: their sum added or taken off once, with no test and
 * nothing redrawn. A solid's edge before the haze is then as soft as a pixel of the target; the edges of what lies behind the haze stay sharp. */
static void draw_haze_sum(unsigned segment, SceSize *used)
{
    ImVertex composite[(HAZE_ROWS + 2) * 4];
    const uint32_t corners = segment_composite(segment, 0.0f, composite);
    set_depth(0, 0);
    gxm_want_raster(&sState, GXM_RASTER_CULL, SCE_GXM_CULL_NONE);
    gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
    sState.want.vp = sImVp;
    sState.want.stream[0] = ring(used, composite, corners * sizeof *composite);
    sState.want.fp = sDraws[sSegments[segment - 1u].first].blend == 4 ? sHazeSubtractFp : sHazeCompositeFp;
    gxm_want_texture(&sState, sTexUnit, &sHazeTexture);
    gxm_draw(SCE_GXM_PRIMITIVE_TRIANGLES, sQuadIndices, corners / 4u * 6u);
}

/* P3GXM_HAZE_LOWRES: in the main scene, at a segment's first draw, or the fused group's (segment 0): the haze target blended on at the
 * farthest depth of its draws (haze_depth), depth-tested, marking HAZE_BEHIND where drawn, then its draws outside that mark: its batches
 * (batch_haze), and any other draw as draw_pass draws it, each cut run inside its cells, marked below HAZE_BEHIND and nowhere it is set. The
 * stencil starts and ends at 0, its values taken again from 1, and once more past the last below HAZE_BEHIND. Returns the first draw whose alpha restore_alpha writes again, ~0u for none. */
static unsigned draw_haze(unsigned segment, unsigned *stencilRef, SceSize *used)
{
    if (segment != 0 && sSegments[segment - 1u].depth) {
        const HazeSegment *s = &sSegments[segment - 1u];
        draw_haze_sum(segment, used);
        for (unsigned i = s->first; i < s->solidEnd; i++)
            if (sDraws[i].segment == segment && sDraws[i].restoreAlpha) return i;
        return ~0u;
    }
    const unsigned first = segment != 0 ? sSegments[segment - 1u].first : sHazeFirst, last = segment != 0 ? sSegments[segment - 1u].end : sHazeEnd;
    uint16_t box[4];
    if (segment != 0) segment_box(&sSegments[segment - 1u], box);
    else memcpy(box, sHazeBox, sizeof box);
    set_depth(0, 0);
    stencil_quad(box, 0, 0, 1, used);
    const float z = segment != 0 ? sSegments[segment - 1u].far : haze_depth(segment, first, last);
    ImVertex composite[(HAZE_ROWS + 2) * 4];
    uint32_t corners = 4;
    if (segment != 0) corners = segment_composite(segment, z, composite);
    else composite_rectangle(composite, (float)box[0], (float)box[1], (float)box[2], (float)box[3], (float)box[1] / (float)HEIGHT, (float)box[3] / (float)HEIGHT, z);
    set_depth(z > -2.0f, 0);
    gxm_want_raster(&sState, GXM_RASTER_CULL, SCE_GXM_CULL_NONE);
    gxm_want_raster(&sState, GXM_RASTER_REF, (HAZE_BEHIND) << 8);
    gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_REPLACE, 0xff, 0xff);
    sState.want.vp = sImVp;
    sState.want.stream[0] = ring(used, composite, corners * sizeof *composite);
    sState.want.fp = segment != 0 && sDraws[first].blend == 4 ? sHazeSubtractFp : sHazeCompositeFp;
    gxm_want_texture(&sState, sTexUnit, segment != 0 ? &sHazeTexture : &sFusedHazeTexture);
    gxm_draw(SCE_GXM_PRIMITIVE_TRIANGLES, sQuadIndices, corners / 4u * 6u);
    unsigned ref = 0, restoreFrom = ~0u, batchEnd = 0;
    for (unsigned i = first; i < last; i++) {
        const Draw *d = &sDraws[i];
        if (d->pass != 0 || d->segment != segment) continue;
        if (segment == 0) {
            if (d->fused != FUSED_LAYER || P3GXM_HAZE_FUSED == 2) continue;
            const unsigned end = fused_run_end(i, 1);
            set_depth(d->depthTest, 0);
            gxm_want_raster(&sState, GXM_RASTER_CULL, (SceGxmCullMode)d->cull);
            gxm_want_raster(&sState, GXM_RASTER_REF, (0) << 8);
            gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP,
                                      HAZE_BEHIND, 0xff);
            gxm_want_texture(&sState, sTexUnit, &d->texture);
            issue_fused_run(i, end, fused_with((unsigned)sFuse, d->variant[0], d->blend, d->mask), used);
            i = end - 1;
            continue;
        }
        if (d->cellRuns != 0 && d->restoreAlpha && restoreFrom == ~0u) restoreFrom = i;
        if (i < batchEnd) continue;
        if (d->hazeBatch.end != 0) {
            batchEnd = d->hazeBatch.end;
            set_depth(d->depthTest, d->depthWrite);
            gxm_want_raster(&sState, GXM_RASTER_REF, (0) << 8);
            gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP,
                                      HAZE_BEHIND, 0xff);
            issue_haze_batch(d, d->fp[0]);
            continue;
        }
        Draw seenOnly;
        if (d->seen != NULL) {
            if (wholly_unseen(d)) continue;
            seenOnly = *d;
            seenOnly.indices = d->seen;
            seenOnly.indexCount = d->seenCount;
            d = &seenOnly;
        }
        const ImCopy copy = ring_named(used, d, d->indices, d->indexCount);
        const void *stream = copy.vertices;
        const uint16_t *idx = copy.indices;
        sState.want.vp = d->vp;
        gxm_want_raster(&sState, GXM_RASTER_CULL, (SceGxmCullMode)d->cull);
        sState.want.stream[0] = stream;
        gxm_want_texture(&sState, sTexUnit, &d->texture);
        if (d->cellRuns == 0) {
            set_depth(d->depthTest, d->depthWrite);
            gxm_want_raster(&sState, GXM_RASTER_REF, (0) << 8);
            gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP,
                                      HAZE_BEHIND, 0xff);
            issue(d, 0, idx);
            continue;
        }
        for (uint32_t g = 0, from = 0; g < d->cellRuns; from = d->cellRunEnd[g++]) {
            if (d->cellMaps[g].bands == 0) continue;
            if (ref == HAZE_BEHIND - 1u) {
                set_depth(0, 0);
                stencil_quads((const uint16_t (*)[4])&box, 1, 0, 0, HAZE_BEHIND, 1, used);
                ref = 0;
            }
            stencil_cells(d, g, ++ref, HAZE_BEHIND, used);
            set_depth(d->depthTest, d->depthWrite);
            sState.want.vp = d->vp;
            sState.want.stream[0] = stream;
            gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
            issue_part(d, 0, idx + from * 3u, (d->cellRunEnd[g] - from) * 3u);
        }
    }
    set_depth(0, 0);
    stencil_quad(box, 0, 0, 1, used);
    *stencilRef = 0;
    return restoreFrom;
}

/* An Im draw that is its vertices, its indices and its state alone, so that its neighbours of the same state can join it. */
static int plain(const Draw *d)
{
    return (d->kind == IM2D || d->kind == IM3D) && d->indexCount >= 3 && !(d->date | d->alphaAlone | d->clip | d->fused | d->cellRuns | d->restoreAlpha | d->segment | d->map) &&
           d->seen == NULL && (d->primitive == SCE_GXM_PRIMITIVE_TRIANGLES || (d->primitive == SCE_GXM_PRIMITIVE_TRIANGLE_STRIP && d->indexCount % 2 == 0));
}

static const SceGxmTexture *drawn_texture(unsigned i) { return sBench.texture != NULL ? &sBench.texture[i] : &sDraws[i].texture; }

/* The programs hold the blend, the mask and the features. */
static int same_state(unsigned i, unsigned k)
{
    const Draw *a = &sDraws[i], *b = &sDraws[k];
    return a->fp[0] == b->fp[0] && a->fp[1] == b->fp[1] && a->testMode == b->testMode && a->primitive == b->primitive && a->depthTest == b->depthTest &&
           a->depthWrite == b->depthWrite && a->cull == b->cull && a->alphaThreshold == b->alphaThreshold && a->fix == b->fix &&
           gxm_same_words(a->fogColour, b->fogColour, sizeof a->fogColour / 4u) && gxm_same_words(drawn_texture(i), drawn_texture(k), sizeof(SceGxmTexture) / 4u);
}

#define JOINED_DRAWS 64u
#define JOINED_VERTICES 0x10000u

/* Draws plain draw `first` and those after it, before `end`, that join it (join.h), leaving out what reaches no pixel. The last one taken. */
static unsigned draw_plain(unsigned first, unsigned end, unsigned pass, SceSize *used)
{
    const Draw *d = &sDraws[first];
    const int twice = d->testMode == ALPHA_TEST_TWO_PASS;
    unsigned width, height, joined[JOINED_DRAWS], count = 0, i = first;
    uint32_t vertices = 0, indices = 0;
    GxmReach reach[JOINED_DRAWS];
    target_size(pass, &width, &height);
    for (; i < end && count < JOINED_DRAWS; i++) {
        const Draw *e = &sDraws[i];
        if (i != first && (e->pass != pass || !plain(e) || !same_state(first, i))) break;
        const uint32_t own = e->vertexBytes / sizeof(ImVertex);
        reach[count] = gxm_reach(e->vertices, own, (float)width, (float)height);
        if (gxm_reach_none(reach[count])) continue;
        int apart = 1;
        for (unsigned k = 0; twice && k < count && apart; k++) apart = gxm_reach_apart(reach[k], reach[count]);
        if (count != 0 && (!apart || vertices + own > JOINED_VERTICES)) break;
        joined[count++] = i;
        vertices += own;
        indices += e->indexCount + 2u;
    }
    if (count == 0) return i - 1u;

    ImVertex *stream = ring_reserve(used, vertices * sizeof *stream);
    GxmJoin join = {ring_reserve(used, indices * sizeof(uint16_t)), 0, 0, 0};
    if (stream == NULL || join.to == NULL) return i - 1u;
    sBench.area = 0.0f;
    for (unsigned k = 0; k < count; k++) {
        const Draw *e = &sDraws[joined[k]];
        memcpy(stream + join.vertices, e->vertices, e->vertexBytes);
        gxm_join(&join, d->primitive == SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, e->indices, e->indexCount, e->vertexBytes / sizeof(ImVertex));
        sBench.area += sDrawArea[joined[k]];
    }
    sState.want.vp = d->vp;
    sState.want.stream[0] = stream;
    gxm_want_raster(&sState, GXM_RASTER_CULL, (SceGxmCullMode)d->cull);
    gxm_want_texture(&sState, sTexUnit, drawn_texture(first));
    gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
    for (int half = 0; half <= twice; half++) {
        set_depth(d->depthTest, half == 0 && d->depthWrite);
        issue_part(d, half, join.to, join.count);
    }
    return i - 1u;
}

/* The end of the draws after i that may join it: a haze group drawn between them comes first. */
static unsigned before_haze(unsigned i, unsigned pass)
{
    return pass == 0 && sHazeEnd > sHazeFirst && i < sHazeFirst && sHazeFirst < drawn_end() ? sHazeFirst : drawn_end();
}

/* A cut draw that needs no stencil mark of its own: its cells drawn as they are (haze_cells), which write fog 1. */
static int strips(const Draw *d) { return !d->fog && d->seen == NULL && haze_corners(d) <= QUAD_CORNERS && batches(d); }

/* Draws cut draw `first`, which strips, and those after it, before `end`, that strip and share its state, as one strip of their cells in the
 * draws' order. A mark and a draw for each sprite were 600 of blocks-5080's 900 draws. The last one taken. */
static unsigned draw_strips(unsigned first, unsigned end, unsigned pass, SceSize *used)
{
    _Static_assert(sizeof(ImVertex) * 4u % 16u == 0, "one draw's cells follow the last's in the ring");
    const Draw *d = &sDraws[first];
    const ImVertex *vertices = NULL;
    uint32_t corners = 0;
    unsigned i = first;
    sBench.area = 0.0f;
    for (; i < end; i++) {
        const Draw *e = &sDraws[i];
        if (i != first && (e->pass != pass || e->segment != 0 || e->restoreAlpha != d->restoreAlpha || !same_state(first, i) || !strips(e))) break;
        const uint32_t own = haze_corners(e);
        if (corners + own > QUAD_CORNERS) break;
        ImVertex *cells = ring_reserve(used, own * sizeof *cells);
        if (cells == NULL) {
            i += corners == 0; /* left out; else tried again after the strip so far */
            break;
        }
        if (vertices == NULL) vertices = cells;
        haze_cells(e, cells);
        corners += own;
        sBench.area += sDrawArea[i];
    }
    if (corners == 0) return i - 1u;
    set_depth(d->depthTest, d->depthWrite);
    sState.want.vp = d->vp;
    sState.want.stream[0] = vertices;
    gxm_want_raster(&sState, GXM_RASTER_CULL, SCE_GXM_CULL_NONE);
    gxm_want_texture(&sState, sTexUnit, drawn_texture(first));
    gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
    sState.want.fp = d->fp[0];
    fragment_uniforms(d, 0);
    gxm_draw(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, sStripIndices, corners);
    return i - 1u;
}

static void draw_pass(unsigned pass, unsigned skip, int dateRoute, SceSize *ringUsed)
{
    SceSize used = *ringUsed;
    unsigned restoreFrom = ~0u; /* the first of the run of cut draws whose alpha restore_alpha writes again after its last */
    int seeded = 0;
    unsigned stencilRef = 0; /* the stencil value the scene took last (next_stencil_ref) */
    unsigned clippedLayer = 0; /* the layer after the stamp cut last: cut with it (draw 0, the frame clear, is never one) */
    /* alpha_reads holds when every draw is drawn: a variant that leaves one out may leave out a draw that rewrites or reads alpha */
    const int everyDraw = skip == 0 && sSkipBlend == 0 && sSkipKind == 0 && sOv.only == ~0u && sLimit == ~0u;
    const int fusing = sFuse != FUSE_OFF && everyDraw && !bench_draws_differ();
    const float *paletteBones = NULL; /* the last palette copied into the ring, and its copy: draws sharing a palette share the copy */
    const void *palette = NULL;
    for (unsigned i = 0; i < drawn_end(); i++) {
        const Draw *d = &sDraws[i];
        if (left_out(i, pass, skip)) continue;
        if (restoreFrom != ~0u && !(d->restoreAlpha && everyDraw)) {
            restore_alpha(restoreFrom, i, pass, skip, &stencilRef, &used);
            restoreFrom = ~0u;
        }
        if (pass == 0 && sHazeEnd > sHazeFirst && (d->segment != 0 || i == sHazeFirst)) {
            const HazeSegment *segment = d->segment != 0 ? &sSegments[d->segment - 1u] : NULL;
            if (segment != NULL && i != segment->first) { /* past solidEnd: drawn with the segment, but for its alpha */
                if (d->restoreAlpha && restoreFrom == ~0u) restoreFrom = i;
                continue;
            }
            const unsigned groupRestore = draw_haze(d->segment, &stencilRef, &used);
            if (restoreFrom == ~0u) restoreFrom = groupRestore;
            seeded = 0;
            i = (segment != NULL ? segment->solidEnd : sHazeEnd) - 1;
            continue;
        }
        if (!d->date) seeded = 0;
        if (everyDraw && !bench_draws_differ() && plain(d)) {
            i = draw_plain(i, before_haze(i, pass), pass, &used);
            continue;
        }
        if (everyDraw && !bench_draws_differ() && d->cellRuns != 0 && strips(d)) {
            if (d->restoreAlpha && restoreFrom == ~0u) restoreFrom = i;
            i = draw_strips(i, before_haze(i, pass), pass, &used);
            continue;
        }
        Draw seenOnly;
        if (d->seen != NULL && everyDraw && !bench_draws_differ()) {
            if (wholly_unseen(d)) continue;
            seenOnly = *d;
            seenOnly.indices = d->seen;
            seenOnly.indexCount = d->seenCount;
            d = &seenOnly;
        }
        sBench.area = sDrawArea[i];
        const SceGxmTexture *texture = sBench.texture != NULL ? &sBench.texture[i] : &d->texture;
        /* An Im draw's arrays are CPU memory, copied into the ring; only those copies may reach GXM, in every branch below (DATE too). */
        const int mesh = d->kind == MESH && !d->rays;
        const ImCopy copy = !mesh && d->seen != NULL ? ring_named(&used, d, d->indices, d->indexCount) : (ImCopy){NULL, NULL};
        const void *stream = mesh ? d->vertices : d->seen != NULL ? copy.vertices : ring(&used, d->vertices, d->vertexBytes);
        const void *idx = mesh && !d->heapIndices ? d->indices : !mesh && d->seen != NULL ? copy.indices : ring(&used, d->indices, d->indexCount * 2);
        if (mesh && d->bones != paletteBones) {
            palette = ring(&used, d->bones, d->boneCount * 12 * sizeof(float));
            paletteBones = d->bones;
        }
        if (stream == NULL || idx == NULL || (mesh && palette == NULL)) continue; /* the ring is full */
        sState.want.vp = d->vp;
        gxm_want_raster(&sState, GXM_RASTER_CULL, (SceGxmCullMode)d->cull);
        sState.want.stream[0] = stream;
        if (mesh) {
            sState.vertexParameter = d->uniforms;
            sState.want.u = sDraws[i].u; /* not a copy of the draw: it outlives this turn */
            sState.want.palette = palette;
            gxm_want_texture(&sState, sTexUnit, texture);
        } else {
            gxm_want_texture(&sState, sTexUnit, texture);
        }
        if (d->date) {
            set_depth(0, 0);
            if (dateRoute == DATE_STENCIL && !seeded) {
                /* The run's own stencil value where the live alpha has GS bit 7, over the pixels its draws can reach; the DATE draws then
                 * pass EQUAL and ZERO it where they write alpha, so a later fragment fails, as on the GS, where the shadow's own alpha write
                 * (below 0x80) makes it fail. A fragment that fails its alpha test writes none and leaves the value. A value no earlier run or clipped pair of the scene used: a pixel the seed leaves alone (alpha below 255, or outside
                 * the box) holds no earlier value equal to it, so it fails as on the GS. The scene starts at the background stencil, 0. */
                uint16_t box[4], part[4][4], rest[4];
                run_box(i, pass, skip, box);
                const uint32_t parts = everyDraw && !bench_draws_differ() && d->alphaKnown ? gxm_full_parts(box, d->alphaStain, box, 0, part, rest) : 0;
                const unsigned ref = next_stencil_ref(pass, &stencilRef, &used);
                if (parts != 0) stencil_quads((const uint16_t (*)[4])part, parts, pass, ref, 0, 1, &used);
                stencil_quad(parts != 0 ? rest : box, pass, ref, 0, &used);
                sState.want.vp = d->vp;
                if (d->kind == MESH) sState.want.u = sDraws[i].u;
                sState.want.stream[0] = stream;
                seeded = 1;
            }
            if (dateRoute == DATE_STENCIL)
                gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP,
                                 (d->mask & SCE_GXM_COLOR_MASK_A) != 0 ? SCE_GXM_STENCIL_OP_ZERO : SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
            set_depth(1, 0);
            if (dateRoute == DATE_NATIVE) {
                sState.want.fp = sDateFp;
                gxm_draw(d->primitive, idx, d->indexCount);
            } else {
                issue(d, 0, idx);
            }
            continue;
        }
        if (seeded == 0) gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
        if (d->kind == CLEAR) {
            draw_clear(d, idx);
            continue;
        }
        if (d->kind != MESH) {
            set_depth(d->depthTest, d->depthWrite);
            override_state(i);
            if (override_fp(i, d) != NULL) {
                sState.want.fp = override_fp(i, d);
                gxm_draw(d->primitive, idx, d->indexCount);
                continue;
            }
            if (fusing && d->fused == FUSED_AGAIN) continue;
            if (fusing && d->fused == FUSED_TWICE) {
                sState.want.fp = sTwiceFp;
                gxm_draw(d->primitive, idx, d->indexCount);
                continue;
            }
            if (bench_draws_differ()) {
                bench_issue(d, &sImProg, idx);
                continue;
            }
            if (d->alphaAlone && everyDraw && dateRoute == DATE_STENCIL) { /* the native read takes the alpha over the whole of its boxes */
                if (d->alphaReads == 0) continue;
                /* The region clip works in whole tiles, as the boxes are: no rounding of their edges can drop a pixel they hold (Vita3K
                 * rounds an inclusive end on a tile edge down to the tile before). Where two boxes meet, the same alpha is written twice. */
                unsigned width, height;
                target_size(pass, &width, &height);
                for (unsigned r = 0; r < d->alphaReads; r++) {
                    const uint16_t *box = d->alphaRead[r];
                    want_pass_clip(box[0], box[1], (box[2] < width ? box[2] : width) - 1u, (box[3] < height ? box[3] : height) - 1u);
                    issue(d, 0, idx);
                }
                want_pass_clip(0, 0, width - 1, height - 1);
                continue;
            }
            if (d->map && everyDraw) {
                if (d->mapBox[2] <= d->mapBox[0] || d->mapBox[3] <= d->mapBox[1]) continue;
                unsigned width, height;
                target_size(pass, &width, &height);
                want_pass_clip(d->mapBox[0], d->mapBox[1], (d->mapBox[2] < width ? d->mapBox[2] : width) - 1u,
                              (d->mapBox[3] < height ? d->mapBox[3] : height) - 1u);
                issue(d, 0, idx);
                if (d->testMode == ALPHA_TEST_TWO_PASS) {
                    set_depth(d->depthTest, 0);
                    issue(d, 1, idx);
                }
                want_pass_clip(0, 0, width - 1, height - 1);
                continue;
            }
            /* A pair is cut only when both its draws are drawn: a stamp alone writes Ad = 0 where its support is not, and a layer alone
             * blends by whatever alpha was there. */
            if (d->clip == CLIP_STAMP && i + 1 < drawn_end() && !left_out(i + 1, pass, skip)) {
                stencil_support(d, next_stencil_ref(pass, &stencilRef, &used), &used);
                set_depth(d->depthTest, d->depthWrite);
                sState.want.vp = d->vp;
                sState.want.stream[0] = stream;
                gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
                clippedLayer = i + 1;
            }
            /* Each run only over its texture's alpha cells, when no later draw reads the alpha it writes elsewhere (cut_to_cells, alpha_reads). */
            if (d->cellRuns != 0 && everyDraw) {
                if (d->restoreAlpha && restoreFrom == ~0u) restoreFrom = i;
                for (uint32_t g = 0, first = 0; g < d->cellRuns; first = d->cellRunEnd[g++]) {
                    if (d->cellMaps[g].bands == 0) continue;
                    stencil_cells(d, g, next_stencil_ref(pass, &stencilRef, &used), 0, &used);
                    set_depth(d->depthTest, d->depthWrite);
                    sState.want.vp = d->vp;
                    sState.want.stream[0] = stream;
                    gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
                    issue_part(d, 0, (const uint16_t *)idx + first * 3u, (d->cellRunEnd[g] - first) * 3u);
                }
                continue;
            }
            /* A fused pair's stamp is drawn by its layer (issue_fused), within the stencil its cut set above. */
            if (fusing && d->fused == FUSED_STAMP) continue;
            const int cut = d->clip == CLIP_LAYER && clippedLayer == i;
            if (cut)
                gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
            /* Its alpha is never read (fuse_pairs), so a cut one has no alpha redraw, and a layer has no test. */
            if (fusing && d->fused == FUSED_LAYER) {
                const Draw *flash = (cut || d->clip == CLIP_NONE) && sFuse == FUSE_RAW && i + 1 < drawn_end() && sDraws[i + 1].fused == FUSED_FLASH ? &sDraws[i + 1] : NULL;
                if (flash != NULL) {
                    issue_flash(d, cut, ring(&used, sDraws[i - 1].vertices, sDraws[i - 1].vertexBytes),
                                sBench.texture != NULL ? &sBench.texture[i - 1] : &sDraws[i - 1].texture, idx, flash,
                                ring(&used, flash->vertices, flash->vertexBytes), ring(&used, flash->indices, flash->indexCount * 2));
                    i++;
                    continue;
                }
                issue_fused(d, ring(&used, sDraws[i - 1].vertices, sDraws[i - 1].vertexBytes),
                            sBench.texture != NULL ? &sBench.texture[i - 1] : &sDraws[i - 1].texture, idx, d->indexCount,
                            fused_with((unsigned)sFuse, d->variant[0], d->blend, d->mask));
                continue;
            }
            issue(d, 0, idx);
            if (cut && !(everyDraw && d->alphaRewritten)) {
                gxm_want_stencil(&sState, SCE_GXM_STENCIL_FUNC_NOT_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
                sState.want.fp = d->fill;
                gxm_draw(d->primitive, idx, d->indexCount);
            }
            if (d->testMode == ALPHA_TEST_TWO_PASS) {
                set_depth(d->depthTest, 0);
                issue(d, 1, idx);
            }
            continue;
        }
        set_depth(d->depthTest, d->depthWrite);
        override_state(i);
        if (override_fp(i, d) != NULL) {
            sState.want.fp = override_fp(i, d);
            gxm_draw(d->primitive, idx, d->indexCount);
            continue;
        }
        if (bench_draws_differ()) {
            bench_issue(d, program_before(d), idx);
            continue;
        }
        if (d->onePass == ONE_PASS_DEPTH_ONLY) {
            gxm_want_raster(&sState, GXM_RASTER_PROGRAM, SCE_GXM_FRAGMENT_PROGRAM_DISABLED);
            issue(d, 0, idx);
            gxm_want_raster(&sState, GXM_RASTER_PROGRAM, SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
            continue;
        }
        if (d->dual) {
            issue_dual(d, idx);
            continue;
        }
        if (d->pairGroup != NULL && everyDraw) {
            issue_pairs(d, idx, &used);
            continue;
        }
        issue(d, 0, idx);
        if (d->testMode == ALPHA_TEST_TWO_PASS) {
            /* The failing half: colour (RGB only for RGB_ONLY), never Z. */
            set_depth(d->depthTest, 0);
            issue(d, 1, idx);
        }
    }
    if (restoreFrom != ~0u) restore_alpha(restoreFrom, drawn_end(), pass, skip, &stencilRef, &used);
    *ringUsed = used;
}

/* The bisect mode: when VARIANT_FILE names a mesh variant (one line), compile it fresh, print one result line and exit, with no frame. */

void p3gxm_compile_variant(const char *name)
{
    unsigned v = 0;
    while (v < MESH_VARIANTS && strcmp(kMeshVariants[v].name, name) != 0) v++;
    if (v == MESH_VARIANTS) {
        say("variant %s: FAILED no such variant\n", name);
        sceKernelExitProcess(0);
    }
    char label[64];
    snprintf(label, sizeof label, "mesh-%s", name);
    sDiagnostics[0] = 0;
    SceGxmProgram *gxp = compile(label, mesh_source(v), 0, 1);
    if (gxp != NULL)
        say("variant %s: compiled %u bytes\n", name, sceGxmProgramGetSize(gxp));
    else
        say("variant %s: FAILED %s\n", name, sCompilerLoaded ? sDiagnostics : "no shader compiler");
    sceKernelExitProcess(0);
}

/* The flash experiment: one PNG per variant, each one replay of the main target with a set of draws left out (Draw.blend / kind bits). */
static void replay_variants(int route)
{
    static const struct { const char *name; unsigned blend, kind; } variants[] = {
        {"v-all", 0, 0},
        {"v-no-im3d", 0, 1u << IM3D},
        {"v-no-im", 0, (1u << IM2D) | (1u << IM3D)},
        {"v-no-dstalpha", (1u << 5) | (1u << 6) | (1u << 7), 0},
        {"v-no-additive", (1u << 2) | (1u << 3) | (1u << 7), 0},
        {"v-no-58", 1u << 7, 0},
    };
    say("p3replay: first draw sampling a frame raster: %u of %u\n", sFrameDraw, sDrawCount);
    for (unsigned v = 0; v < sizeof variants / sizeof variants[0]; v++) {
        sSkipBlend = variants[v].blend;
        sSkipKind = variants[v].kind;
        replay_frame(0, route, NULL);
        save_png(variants[v].name);
    }
    sSkipBlend = sSkipKind = 0;
    if (sFrameDraw == ~0u) return;
    /* The frame raster as the frame so far: the draws before the first one sampling it, copied, then the whole frame over that copy. */
    sLimit = sFrameDraw;
    replay_frame(0, route, NULL);
    sceGxmFinish(sCtx);
    memcpy(sFrameCopy, sColourMem, WIDTH * HEIGHT * 4);
    save_png("v-before-frame-draw");
    sLimit = ~0u;
    replay_frame(0, route, NULL);
    save_png("v-frame-so-far");
}

/* GXM, the capture's assets and draws, the programs, and the notification watcher: what the replay and the bench share. The watcher's
 * thread ID, or a negative one when the capture holds nothing to replay. */
static SceUID replay_open(const uint8_t *data, size_t size, const char *source)
{
    gxm_init();
    sCtx = sContext;
    /* A linear texture's rows are 8 texels apart, so the 1x1 white texture owns a whole 8-texel row. */
    uint32_t *white = arena(8 * 4);
    for (int i = 0; i < 8; i++) white[i] = 0xffffffffu;
    const int whiteErr = sceGxmTextureInitLinear(&sWhite, white, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 1, 1, 0);
    if (whiteErr < 0) fail("sceGxmTextureInitLinear white", whiteErr);
    sRing[0] = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, RING_SIZE, SCE_GXM_MEMORY_ATTRIB_READ);
    sFrameCopy = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, WIDTH * HEIGHT * 4, SCE_GXM_MEMORY_ATTRIB_READ);
    memset(sFrameCopy, 0xff, WIDTH * HEIGHT * 4);

    sReorderAtOnce = P3GXM_REORDER_TRIANGLES > 0;
    if (!read_capture(data, size)) {
        say("p3replay: nothing to replay in %s (%u bytes)\n", source, (unsigned)size);
        return -1;
    }
    say("p3replay: %s: %u bytes, arena %u KB\n", source, (unsigned)size, (unsigned)(sArenaUsed / 1024));
    build_programs();
    assign_programs();
    if (sHazeLowres) find_haze();
    if (sHazeLowres && sIm3dBest.count > 0)
        say("p3replay: im3d segment from draw %u, %u draws: cut %.3fM pixels, saves %.2f ms, fine %.4f of %.4f, runs %u\n", sIm3dBest.first,
            sIm3dBest.count, (double)sIm3dBest.pixels / 1e6, (double)segment_saves(&sIm3dBest) / 1e6,
            sIm3dBest.area > 0.0f ? (double)(sIm3dBest.fine / sIm3dBest.area) : 0.0, (double)HAZE_FINE_SHARE, sIm3dBest.runs);
    if (P3GXM_HAZE_FUSED && sHazeLowres && (!find_haze() || sHazeFused))
        say("p3replay: fused run from draw %u, %u pairs: layers %.3fM pixels, box %.3fM, saves %.2f ms, fine %.4f of %.4f\n", sFusedBest.first,
            sFusedBest.pairs, (double)sFusedBest.area / 1e6, (double)sFusedBest.boxPixels / 1e6,
            (double)(sFusedBest.area * FUSED_HAZE_LAYER_NS - sFusedBest.boxPixels * FUSED_HAZE_BOX_NS - FUSED_HAZE_SCENE_NS) / 1e6,
            sFusedBest.area > 0.0f ? (double)(sFusedBest.fine / sFusedBest.area) : 0.0, (double)FUSED_HAZE_FINE_SHARE);
    if (sHazeLowres && find_haze()) say("p3replay: haze group: draws %u to %u at %ux%u%s, %u segments\n", sHazeFirst, sHazeEnd - 1,
                                         sHazeFused ? FUSED_HAZE_W : HAZE_W, sHazeFused ? FUSED_HAZE_H : HAZE_H, sHazeFused ? " fused" : "", sSegmentCount);
    for (unsigned k = 0; k < sSegmentCount; k++)
        if (sSegments[k].depth) say("p3replay: haze segment %u: drawn against the solids' depth\n", k + 1u);
    say_programs("p3replay");
    say_mesh_programs("p3replay");
    say_index_pool("p3replay");

    sNotify = sceGxmGetNotificationRegion();
    sNotify[0] = sNotify[1] = 0;
    const SceUID thread = sceKernelCreateThread("p3replay-notify", watcher, 0x10000100, 0x4000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (thread < 0) fail("sceKernelCreateThread (watcher)", thread);
    sceKernelStartThread(thread, 0, NULL);
    return thread;
}

static void texel_layout(int swizzled);

int p3gxm_replay(const uint8_t *data, size_t size, const char *source)
{
    static Times times;

    const SceUID thread = replay_open(data, size, source);
    if (thread < 0) return 1;
    if (P3GXM_SWIZZLE) texel_layout(1);
    if (sSeedFp == NULL) say("p3replay: the seed shader did not compile: the DATE draws run untested\n");
    const int route = DATE_STENCIL;
    replay_variants(route);
    memset(&times, 0, sizeof times);
    for (int f = 0; f < FRAMES; f++) replay_frame(0, route, &times);
    const double all = report("frame (stencil DATE)", &times);
    save_png("frame");
    probe("frame (stencil DATE) as written");

    static const char *groups[G_COUNT] = {"meshes", "Im2D and Im3D", "the DATE group"};
    static const char *images[G_COUNT] = {"frame-without-meshes", "frame-without-im", "frame-without-date"};
    for (int g = 0; g < G_COUNT; g++) {
        char name[64];
        memset(&times, 0, sizeof times);
        for (int f = 0; f < FRAMES; f++) replay_frame(1u << g, route, &times);
        snprintf(name, sizeof name, "frame without %s", groups[g]);
        const double without = report(name, &times);
        say("p3replay: split: %s cost %.3f ms of %.3f ms\n", groups[g], all - without, all);
        save_png(images[g]);
    }
    if (sDateFp != NULL) {
        memset(&times, 0, sizeof times);
        for (int f = 0; f < FRAMES; f++) replay_frame(0, DATE_NATIVE, &times);
        report("frame (native DATE)", &times);
        save_png("frame-native");
    } else {
        say("p3replay: native DATE skipped: its shader did not compile\n");
    }

    sQuit = 1;
    sceKernelWaitThreadEnd(thread, NULL, NULL);
    say("p3replay: done\n");
    return 0;
}

/* The fusion probe (the replay app's fusion.txt): the frame drawn FRAMES times with each pair as two draws, then with each fused mode
 * (P3GXM_FUSE), every surface word compared with the unfused frame's; a second unfused frame is the control, and its GPU time the
 * unfused one (the first run pays the programs' first use). Captures after the first replace the one before, as the live path's frames
 * do. Returns the modes whose frame equals the unfused one (bit 1 << mode), -1 when the stream holds nothing or the control differs. */
static void frame_reset(void);

static unsigned surface_diff(const uint32_t *a, const uint32_t *b, const char *what)
{
    unsigned count = 0, most = 0, shown = 0;
    char first[4][64];
    for (unsigned i = 0; i < WIDTH * HEIGHT; i++) {
        if (a[i] == b[i]) continue;
        for (int k = 0; k < 32; k += 8) {
            const unsigned x = (a[i] >> k) & 0xffu, y = (b[i] >> k) & 0xffu, diff = x > y ? x - y : y - x;
            if (diff > most) most = diff;
        }
        if (shown < 4) snprintf(first[shown++], sizeof first[0], " (%u,%u) %08x %08x", i % WIDTH, i / WIDTH, (unsigned)a[i], (unsigned)b[i]);
        count++;
    }
    say("p3replay: %s: %u pixels differ (largest channel difference %u)%s%s%s%s%s\n", what, count, most, shown ? "; first (x,y), reference then probed:" : "",
        shown > 0 ? first[0] : "", shown > 1 ? first[1] : "", shown > 2 ? first[2] : "", shown > 3 ? first[3] : "");
    return count;
}

static double fusion_frames(int mode, const char *what)
{
    static Times times;
    sFuse = mode;
    memset(&times, 0, sizeof times);
    for (int f = 0; f < FRAMES; f++) replay_frame(0, DATE_STENCIL, &times);
    sceGxmFinish(sCtx);
    return report(what, &times);
}

int p3gxm_fusion_probe(const uint8_t *data, size_t size, const char *source)
{
    static SceUID thread = -1;
    static uint32_t *unfused;
    static const char *modes[FUSE_MODES] = {"unfused", "raw", "round", "floor"};
    if (thread < 0) {
        thread = replay_open(data, size, source);
        if (thread < 0) return -1;
        unfused = malloc(WIDTH * HEIGHT * 4);
    } else {
        sceGxmFinish(sCtx);
        frame_reset();
        sNextAsset = 0;
        if (!read_capture(data, size)) {
            say("p3replay: nothing to replay in %s (%u bytes)\n", source, (unsigned)size);
            return -1;
        }
        assign_programs();
    }
    unsigned fused = 0;
    for (unsigned i = 0; i < sDrawCount; i++) fused += sDraws[i].fused == FUSED_LAYER;
    double ms[FUSE_MODES];
    fusion_frames(FUSE_OFF, "fusion unfused");
    memcpy(unfused, sColourMem, WIDTH * HEIGHT * 4);
    ms[FUSE_OFF] = fusion_frames(FUSE_OFF, "fusion unfused again (control)");
    const unsigned control = surface_diff(unfused, sColourMem, "fusion control, unfused twice");
    int exact = 0;
    char line[400];
    int at = snprintf(line, sizeof line, "fusion %s: %u pairs fused;", source, fused);
    for (int mode = FUSE_RAW; mode < FUSE_MODES; mode++) {
        build_fused((unsigned)mode);
        char what[48];
        snprintf(what, sizeof what, "fusion %s", modes[mode]);
        ms[mode] = fusion_frames(mode, what);
        const unsigned differ = surface_diff(unfused, sColourMem, what);
        if (differ == 0) exact |= 1 << mode;
        at += snprintf(line + at, sizeof line - (size_t)at, " %s %s (%u pixels differ, GPU %.3f ms);", modes[mode], differ ? "FAIL" : "PASS", differ, ms[mode]);
    }
    sFuse = P3GXM_FUSE;
    say("%s unfused GPU %.3f ms; control %u pixels differ\n", line, ms[FUSE_OFF], control);
    return control != 0 ? -1 : exact;
}

/* ---- Live: the game's packet streams, one per flip, from the render thread (live.c) ---- */

static unsigned sLiveFrames;
static uint32_t sLiveFirstAsset; /* the asset number the last live stream started at */
static int sLiveDate = DATE_STENCIL;

/* The fence: live frames are numbered from 1 as they are submitted, and frame F's main scene, the frame's last,
 * ends with a fragment notification writing F to word 2 + F % 2 of the notification region. One word per context: GXM's wait is for an
 * equal value (Vita3K's, at least), and frame F is the next writer of its word only after the render thread waited for F - 2 on it.
 * Before building frame F the render thread waits for frame F - sInflight to retire: with 2, it builds F while the GPU runs F - 1.
 * P3GXM_INFLIGHT=1 waits for F - 1, the old serial behaviour, for comparing the two on hardware. */
static unsigned sInflight = 2;

/* Live timing (P3VITA_DIAG=gpu): the main scene also ends with a vertex notification on word 0. A watcher thread on another core polls the
 * vertex word and the fence words every 100 us and stamps a word whenever it changed, whatever value it reached: it never waits for one
 * value, so a frame it polled past is counted as unstamped instead of hanging it. The render thread reads frame N's stamps three frames
 * later, after frame N + 1's fence at the latest. Stamps are late by up to one poll. With frames in flight a frame's scenes queue behind the
 * frame before on the GPU, so its GPU times start at the later of its own scene end and the frame before's fragment done:
 * gpu = from the main scene's end (the GPU's busy time), span = from the first scene's end, both to fragment done; gpuperiod =
 * fragment done to fragment done, the GPU's throughput. The render thread's times: wait = blocked on the fence, render = fence to the
 * display queue, queue = adding to it (blocked while two swaps are pending), period = start to start. late: flips that came more than two
 * vblanks after the flip before. stampgap: the watcher's poll gap that ended at the frame's fragment stamp, how late that stamp can be; a
 * watcher held off its core stamps late and inflates gpu, span and gpuperiod by as much. gxmdraws, gxmcalls: the mean sceGxmDraw calls and
 * calls to the context a frame (sGxmCount).
 * P3VITA_DIAG=gpuslow (timing on too): a `p3gxm: gpuslow` line for every frame whose gpu time is GXM_GPU_SLOW_MS or more, with the
 * game's flip and the frame's draws and scenes, written with its window's perf line so the render thread does no file write per frame;
 * at close the partial window's lines and the run's `p3gxm: gpuslow summary` histogram (gpuslow.h). */
#define LIVE_SLOTS 8
#define LIVE_WINDOW 150
#define LIVE_POLL_US 100

typedef struct {
    SceUInt64 firstEnd, mainEnd, vertexDone, fragmentDone, stampGap;
    unsigned serial, vertexSerial, fragmentSerial;
    uint32_t flip;
    unsigned draws, targets;
    int haze;
} LiveStamp;

typedef struct {
    uint32_t flip;
    unsigned draws, targets;
    int haze;
    double gpu, vertex, span, stampGap;
} LiveSlow;

typedef struct {
    double gpu[LIVE_WINDOW], span[LIVE_WINDOW], gpuPeriod[LIVE_WINDOW], vertex[LIVE_WINDOW], stampGap[LIVE_WINDOW], render[LIVE_WINDOW], wait[LIVE_WINDOW], queue[LIVE_WINDOW],
        period[LIVE_WINDOW];
    unsigned frames, stamped, first;
    LiveSlow slow[LIVE_WINDOW];
    unsigned slowCount;
} LiveWindow;

static int sLiveTiming, sLiveSlowOn;
static uint32_t sLiveFlip; /* the game's flip the frame being built draws */
static GxmGpuHist sGpuHist;
static LiveStamp sLiveStamp[LIVE_SLOTS];
static LiveWindow sLiveWindow;
static SceUInt64 sLivePrevStart;

static void stamp_change(unsigned *last, unsigned now, int fragment, SceUInt64 at, SceUInt64 gap)
{
    if (now == *last) return;
    *last = now;
    LiveStamp *s = &sLiveStamp[now % LIVE_SLOTS];
    if (fragment) {
        __atomic_store_n(&s->fragmentDone, at, __ATOMIC_RELAXED);
        __atomic_store_n(&s->stampGap, gap, __ATOMIC_RELAXED);
        __atomic_store_n(&s->fragmentSerial, now, __ATOMIC_RELEASE);
    } else {
        __atomic_store_n(&s->vertexDone, at, __ATOMIC_RELAXED);
        __atomic_store_n(&s->vertexSerial, now, __ATOMIC_RELEASE);
    }
}

static int live_watcher(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    unsigned vertex = 0, fragment[CONTEXTS] = {0};
    SceUInt64 polled = sceKernelGetProcessTimeWide();
    for (;;) {
        sceKernelDelayThread(LIVE_POLL_US);
        const SceUInt64 now = sceKernelGetProcessTimeWide(), gap = now - polled;
        polled = now;
        stamp_change(&vertex, sNotify[0], 0, now, gap);
        for (int c = 0; c < CONTEXTS; c++) stamp_change(&fragment[c], sNotify[2 + c], 1, now, gap);
    }
    return 0;
}

static void live_timing_open(void)
{
    /* Above the default priority, so a busy thread of the default priority on core 2 cannot hold the watcher off and make its stamps late.
     * It sleeps between polls, so it takes little from that thread. */
    const SceUID thread = sceKernelCreateThread("p3gxm-gpu-watch", live_watcher, 0x10000100 - 32, 0x4000, 0, SCE_KERNEL_CPU_MASK_USER_2, NULL);
    if (thread < 0 || sceKernelStartThread(thread, 0, NULL) < 0) {
        say("p3gxm: gpu timing off: watcher thread not started (0x%08x)\n", (unsigned)thread);
        return;
    }
    sLiveTiming = sCounting = 1;
    say("p3gxm: gpu timing on: watcher polls every %d us; a perf line every %d frames\n", LIVE_POLL_US, LIVE_WINDOW);
    if (sLiveSlowOn) say("p3gxm: gpuslow on: a line per frame of gpu %.1f ms or more, with its window's perf line\n", GXM_GPU_SLOW_MS);
}

/* P3VITA_DIAG=gpu: a line naming the haze group a live frame takes, or, when it takes none, its segment of most pixels and the
 * find_im3d_haze tests to hold it against (HAZE_PIXEL_NS, HAZE_FINE_SHARE, HAZE_BEHIND); at most one line every LIVE_HAZE_EVERY flips. */
#define LIVE_HAZE_EVERY 30u
static void live_say_haze(int haze)
{
    static uint32_t lastFlip;
    static int said;
    if (said && sLiveFlip - lastFlip < LIVE_HAZE_EVERY) return;
    if (haze) {
        say("p3gxm: haze flip=%u draws %u to %u at %ux%u%s\n", (unsigned)sLiveFlip, sHazeFirst, sHazeEnd - 1, sHazeFused ? FUSED_HAZE_W : HAZE_W,
            sHazeFused ? FUSED_HAZE_H : HAZE_H, sHazeFused ? " fused" : "");
        said = 1;
        lastFlip = sLiveFlip;
        return;
    }
    const Draw *refused = NULL; /* the largest particle draw haze_draw turns away */
    float refusedArea = 0.0f;
    for (unsigned i = 0; i < sDrawCount; i++) {
        const Draw *d = &sDraws[i];
        if (d->kind != IM3D || d->primitive != SCE_GXM_PRIMITIVE_TRIANGLES || haze_draw(d)) continue;
        float fine = 0.0f;
        const float area = haze_area(d, &fine, P3GXM_HAZE_SCALE);
        if (area > refusedArea) refused = d, refusedArea = area;
    }
    if (refusedArea > (float)(WIDTH * HEIGHT)) {
        say("p3gxm: haze refused flip=%u: draw %u, %.2fM pixels: blend %d, pass %d, test %d, writes depth %d, date %d, mask %x, program %x, runs %u, alpha again %d, "
            "alpha unread %d, sprites %d\n", (unsigned)sLiveFlip, (unsigned)(refused - sDraws), (double)refusedArea / 1e6, refused->blend, refused->pass,
            refused->depthTest, refused->depthWrite, refused->date, (unsigned)refused->mask, (unsigned)refused->variant[0], (unsigned)refused->cellRuns,
            refused->restoreAlpha, refused->alphaUnread, refused->sprites != 0);
        said = 1;
        lastFlip = sLiveFlip;
    }
    if (sIm3dBest.count < 8 && sIm3dBest.pixels < 2.0f * (float)(WIDTH * HEIGHT)) return;
    say("p3gxm: haze none flip=%u: segment from draw %u, %u draws, %.2fM cut pixels, saves %.2f of %.2f ms, fine %.4f of %.4f, runs %u\n",
        (unsigned)sLiveFlip, sIm3dBest.first, sIm3dBest.count, (double)sIm3dBest.pixels / 1e6, (double)segment_saves(&sIm3dBest) / 1e6,
        (double)HAZE_SCENE_NS / 1e6, sIm3dBest.area > 0.0f ? (double)(sIm3dBest.fine / sIm3dBest.area) : 0.0, (double)HAZE_FINE_SHARE,
        sIm3dBest.runs);
    said = 1;
    lastFlip = sLiveFlip;
}

static void live_end_scene(SceUInt64 firstEnd, unsigned targets, int haze)
{
    const unsigned serial = ++sLiveSerial;
    SceGxmNotification v = {&sNotify[0], serial}, f = {&sNotify[2 + serial % CONTEXTS], serial};
    if (!sLiveTiming) {
        const int err = sceGxmEndScene(sCtx, NULL, &f);
        if (err < 0) fail("sceGxmEndScene", err);
        return;
    }
    LiveStamp *s = &sLiveStamp[serial % LIVE_SLOTS];
    s->mainEnd = sceKernelGetProcessTimeWide();
    s->firstEnd = firstEnd != 0 ? firstEnd : s->mainEnd;
    s->flip = sLiveFlip;
    s->draws = sDrawCount;
    s->targets = targets;
    s->haze = haze;
    __atomic_store_n(&s->serial, serial, __ATOMIC_RELEASE);
    const int err = sceGxmEndScene(sCtx, &v, &f);
    if (err < 0) fail("sceGxmEndScene", err);
    if (sHazeLowres) live_say_haze(haze);
}

static double ms_between(SceUInt64 from, SceUInt64 to) { return to > from ? (double)(to - from) / 1000.0 : 0.0; }

static void window_stat(const char *key, double *v, unsigned n, char **at, char *end)
{
    if (n == 0 || *at >= end) return;
    double sum = 0;
    for (unsigned i = 0; i < n; i++) sum += v[i];
    qsort(v, n, sizeof *v, cmp_double);
    const unsigned p95 = (unsigned)((n - 1) * 95 / 100);
    *at += snprintf(*at, (size_t)(end - *at), " %s=%.2f/%.2f/%.2fms", key, sum / n, v[p95], v[n - 1]);
}

static void live_slow_print(LiveWindow *w)
{
    for (unsigned i = 0; i < w->slowCount; i++) {
        const LiveSlow *s = &w->slow[i];
        say("p3gxm: gpuslow flip=%u gpu=%.2fms vertex=%.2fms span=%.2fms stampgap=%.2fms draws=%u targets=%u haze=%d\n", (unsigned)s->flip, s->gpu,
            s->vertex, s->span, s->stampGap, s->draws, s->targets, s->haze);
    }
}

static void live_window_print(void)
{
    LiveWindow *w = &sLiveWindow;
    live_slow_print(w);
    char line[512], *at = line, *end = line + sizeof line;
    at += snprintf(at, sizeof line, "p3gxm: perf frames=%u-%u stamped=%u date=%s (mean/p95/max)", w->first, w->first + w->frames - 1, w->stamped,
                   sLiveDate == DATE_NATIVE ? "native" : "stencil");
    window_stat("gpu", w->gpu, w->stamped, &at, end);
    window_stat("span", w->span, w->stamped, &at, end);
    window_stat("gpuperiod", w->gpuPeriod, w->stamped, &at, end);
    window_stat("vertex", w->vertex, w->stamped, &at, end);
    window_stat("stampgap", w->stampGap, w->stamped, &at, end);
    window_stat("render", w->render, w->frames, &at, end);
    window_stat("wait", w->wait, w->frames, &at, end);
    window_stat("queue", w->queue, w->frames, &at, end);
    window_stat("period", w->period, w->frames, &at, end);
    if (at < end) at += snprintf(at, (size_t)(end - at), " gxmdraws=%.1f gxmcalls=%.1f", (double)sGxmCount.draws / w->frames, (double)sGxmCount.calls / w->frames);
    memset(&sGxmCount, 0, sizeof sGxmCount);
    if (at < end) at += snprintf(at, (size_t)(end - at), " late=%u", __atomic_exchange_n(&sLate, 0u, __ATOMIC_RELAXED));
    say("%s\n", line);
    memset(w, 0, sizeof *w);
}

static int fragment_stamped(const LiveStamp *s, unsigned serial)
{
    return __atomic_load_n(&s->serial, __ATOMIC_ACQUIRE) == serial && __atomic_load_n(&s->fragmentSerial, __ATOMIC_ACQUIRE) == serial;
}

static SceUInt64 later(SceUInt64 a, SceUInt64 b) { return a > b ? a : b; }

/* One presented frame's render-thread times, and the GPU stamps of the frame three serials back and the frame before it. */
static void live_account(SceUInt64 start, SceUInt64 fenced, SceUInt64 queued, SceUInt64 shown)
{
    LiveWindow *w = &sLiveWindow;
    if (w->frames == 0) w->first = sLiveFrames;
    const unsigned i = w->frames++;
    w->wait[i] = ms_between(start, fenced);
    w->render[i] = ms_between(fenced, queued);
    w->queue[i] = ms_between(queued, shown);
    w->period[i] = sLivePrevStart != 0 ? ms_between(sLivePrevStart, start) : 0.0;
    sLivePrevStart = start;
    if (sLiveSerial > 4) {
        const unsigned serial = sLiveSerial - 3;
        LiveStamp *s = &sLiveStamp[serial % LIVE_SLOTS], *before = &sLiveStamp[(serial - 1) % LIVE_SLOTS];
        if (fragment_stamped(s, serial) && fragment_stamped(before, serial - 1)) {
            const SceUInt64 fragmentDone = __atomic_load_n(&s->fragmentDone, __ATOMIC_RELAXED);
            const SceUInt64 beforeDone = __atomic_load_n(&before->fragmentDone, __ATOMIC_RELAXED);
            const unsigned j = w->stamped++;
            w->gpu[j] = ms_between(later(s->mainEnd, beforeDone), fragmentDone);
            w->span[j] = ms_between(later(s->firstEnd, beforeDone), fragmentDone);
            w->gpuPeriod[j] = ms_between(beforeDone, fragmentDone);
            w->stampGap[j] = (double)__atomic_load_n(&s->stampGap, __ATOMIC_RELAXED) / 1000.0;
            w->vertex[j] = __atomic_load_n(&s->vertexSerial, __ATOMIC_ACQUIRE) == serial
                               ? ms_between(s->mainEnd, __atomic_load_n(&s->vertexDone, __ATOMIC_RELAXED)) : 0.0;
            if (sLiveSlowOn && gxm_gpu_hist_add(&sGpuHist, w->gpu[j]))
                w->slow[w->slowCount++] = (LiveSlow){s->flip, s->draws, s->targets, s->haze, w->gpu[j], w->vertex[j], w->span[j], w->stampGap[j]};
        }
    }
    if (w->frames == LIVE_WINDOW) live_window_print();
}

static int env_on(const char *name)
{
    const char *v = getenv(name);
    return v == NULL || strcmp(v, "0") != 0;
}

/* The displayed surfaces and their sync objects, as the live path presents them. */
static void live_surfaces(void)
{
    for (int i = 0; i < LIVE_SURFACES; i++) {
        sLiveMem[i] = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, WIDTH * HEIGHT * 4, SCE_GXM_MEMORY_ATTRIB_RW);
        memset(sLiveMem[i], 0, WIDTH * HEIGHT * 4);
        int err = sceGxmColorSurfaceInit(&sLiveColour[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                         SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, WIDTH, HEIGHT, WIDTH, sLiveMem[i]);
        if (err < 0) fail("sceGxmColorSurfaceInit", err);
        err = sceGxmSyncObjectCreate(&sLiveSync[i]);
        if (err < 0) fail("sceGxmSyncObjectCreate", err);
    }
}

static int sLiveWaits; /* P3VITA_DIAG=waits, as p3gxm_live_open was given it */

int p3gxm_live_open(int gpuTiming, int gpuSlow, int waits)
{
    sLiveWaits = waits;
    sLive = 1;
    gxm_init();
    sCtx = sContext;
    uint32_t *white = arena(8 * 4);
    for (int i = 0; i < 8; i++) white[i] = 0xffffffffu;
    const int whiteErr = sceGxmTextureInitLinear(&sWhite, white, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 1, 1, 0);
    if (whiteErr < 0) fail("sceGxmTextureInitLinear white", whiteErr);
    for (int c = 0; c < CONTEXTS; c++) sRing[c] = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, RING_SIZE, SCE_GXM_MEMORY_ATTRIB_READ);
    live_surfaces();
    if (!pool_grow(&sTexelPool, TEXEL_RESERVE - SPAN_ALIGN)) fail("texture block", sTexelPool.count);
    build_programs();
    sNotify = sceGxmGetNotificationRegion();
    for (int i = 0; i < 2 + CONTEXTS; i++) sNotify[i] = 0;
    say("p3gxm: live back half open, %ux%u, shaders ready\n", WIDTH, HEIGHT);
    float refresh = 0.0f;
    const int refreshErr = sceDisplayGetRefreshRate(&refresh);
    say("p3gxm: display refresh rate %.6f Hz (0x%08x), %d surfaces\n", (double)refresh, (unsigned)refreshErr, LIVE_SURFACES);
    const char *inflight = getenv("P3GXM_INFLIGHT");
    if (inflight != NULL && strcmp(inflight, "1") == 0) sInflight = 1;
    say("p3gxm: inflight %u (P3GXM_INFLIGHT=1 waits for the frame before; any other value or none, 2)\n", sInflight);
#if P3GXM_AUDIT
    const char *skip = getenv("P3GXM_FENCE_TEST_SKIP");
    sFenceSkip = skip != NULL && strcmp(skip, "1") == 0;
    say("p3gxm: audit build: frees poisoned at the fence, unmapped %d frames later%s\n", QUARANTINE_FRAMES, sFenceSkip ? "; fence wait SKIPPED" : "");
#endif
    sDualPass = env_on("P4PC_GXM_DUAL_PASS");
    sDualSampler = env_on("P4PC_GXM_DUAL_SAMPLER");
    sUv2Fallback = env_on("P4PC_GXM_UV2_FALLBACK");
    say("p3gxm: dual pass %d, dual sampler %d, uv2 fallback %d\n", sDualPass, sDualSampler, sUv2Fallback);
    const char *date = getenv("P4PC_GXM_DATE");
    if (date != NULL && strcmp(date, "native") == 0) {
        if (sDateFp != NULL)
            sLiveDate = DATE_NATIVE;
        else
            say("p3gxm: P4PC_GXM_DATE=native asked, but its shader did not compile: stencil route\n");
    }
    say("p3gxm: DATE route %s\n", sLiveDate == DATE_NATIVE ? "native (colour read)" : "stencil");
    sLiveSlowOn = gpuSlow;
    if (gpuTiming || gpuSlow) live_timing_open();
    return 0;
}

/* The draws of the frame before: mesh bones and heap indices are the frame's own, as is the frame memory (frame_alloc). Mesh draws sharing
 * bones (a palette reused, an extra pass) or heap indices (an extra pass) follow each other among the mesh draws. */
static void frame_reset(void)
{
    const float *freedBones = NULL;
    const uint16_t *freedIndices = NULL;
    for (unsigned i = 0; i < sDrawCount; i++) {
        Draw *d = &sDraws[i];
        if (d->kind != MESH) continue;
        if (d->bones != freedBones) {
            freedBones = d->bones;
            free(d->bones);
        }
        if (d->heapIndices && d->indices != freedIndices) {
            freedIndices = d->indices;
            free(d->indices);
        }
    }
    sDrawCount = 0;
    frame_memory_reset();
}

/* Waits until the frame with this serial has retired: its main scene's fragment work is done. */
static void fence_wait(unsigned serial)
{
    if (serial == 0) return;
    const SceGxmNotification retired = {&sNotify[2 + serial % CONTEXTS], serial};
    sceGxmNotificationWait(&retired);
}

/* 1 once the frame with this serial has retired (0: no frame), on any thread. Frames retire in order, and each fence word holds the
 * last retired frame of its context. */
static int frame_retired(unsigned serial) { return serial == 0 || (int)(sNotify[2 + serial % CONTEXTS] - serial) >= 0; }

#if P3GXM_AUDIT
/* The fence audit: freed memory is poisoned when the fence says no frame can read it any more
 * (index spans zeroed, texels magenta, vertices zeroed) and really freed CONTEXTS + 8 frames later, so a wrong fence shows as magenta or a
 * missing mesh in a shot instead of an unmapped read that hangs the Vita. P3GXM_FENCE_TEST_SKIP=1 skips the fence wait: the negative
 * control, which must trip the audit. */

static void audit(unsigned serial, const char *what)
{
    if (frame_retired(serial)) return;
    if (sAuditTrips++ < 20)
        say("p3gxm: audit: %s of frame %u while it is in flight (building %u; fences %u %u)\n", what, serial, sBuildSerial, sNotify[2], sNotify[3]);
}

static void poison(uint32_t *base, uint32_t word)
{
    SceKernelMemBlockInfo info = {.size = sizeof info};
    if (sceKernelGetMemBlockInfoByAddr(base, &info) < 0) return;
    const SceSize bytes = map_row(base) >= 0 ? MAP_BYTES
                          : pool_holds(&sTexelPool, (const uint8_t *)base, 1) ? ((const Span *)((const uint8_t *)base - SPAN_HEADER))->size - SPAN_HEADER
                                                                             : info.mappedSize;
    for (SceSize i = 0; i < bytes / 4; i++) base[i] = word;
}

static void quarantine(const Freed *f)
{
    audit(f->lastUse, "an asset freed");
    if (f->gpu != NULL) poison(f->gpu, 0xffff00ffu);
    if (f->vertices != NULL) memset(f->vertices, 0, ((Span *)((uint8_t *)f->vertices - SPAN_HEADER))->size - SPAN_HEADER);
    if (f->indices != NULL) memset(f->indices, 0, ((Span *)((uint8_t *)f->indices - SPAN_HEADER))->size - SPAN_HEADER);
    sPoisoned++;
    Freed later = *f;
    later.lastUse = sBuildSerial + QUARANTINE_FRAMES;
    freed_add(&sQuarantine, later);
}

static void quarantine_release(void)
{
    unsigned kept = 0;
    for (unsigned i = 0; i < sQuarantine.count; i++) {
        const Freed *f = &sQuarantine.entry[i];
        if (f->lastUse > sBuildSerial) {
            sQuarantine.entry[kept++] = *f;
            continue;
        }
        if (f->gpu != NULL) texels_free(f->gpu);
        pool_free(&sVertexPool, f->vertices);
        pool_free(&sIndexPool, f->indices);
    }
    sQuarantine.count = kept;
}
#endif

/* Before building frame `serial`: its context's ring was last read by frame serial - 2, and its frees, queued while the context built frame
 * serial - 2 (or an attempt at it that read no frame), are of assets no frame after serial - 3 draws. The caller has waited for serial - 2
 * at least. */
static void context_acquire(unsigned serial)
{
    sBuildSerial = serial;
    sFrameContext = serial % CONTEXTS;
#if P3GXM_AUDIT
    if (serial > CONTEXTS) audit(serial - CONTEXTS, "a ring reused");
    memset(sRing[sFrameContext], 0, RING_SIZE);
#endif
    FreedList *l = &sFreed[sFrameContext];
    for (unsigned i = 0; i < l->count; i++) {
#if P3GXM_AUDIT
        quarantine(&l->entry[i]);
#else
        if (l->entry[i].gpu != NULL) texels_free(l->entry[i].gpu);
        pool_free(&sVertexPool, l->entry[i].vertices);
        pool_free(&sIndexPool, l->entry[i].indices);
#endif
    }
    l->count = 0;
#if P3GXM_AUDIT
    quarantine_release();
#endif
}

/* P3VITA_DIAG=waits: a render-thread frame of this long or longer gets a `p3gxm: slow frame` line (the game thread waits for its slot behind it),
 * up to LIVE_SLOW_LINES a run. */
#define LIVE_SLOW_US 34000u
#define LIVE_SLOW_LINES 2000u

static int live_waits(void)
{
    return sLiveWaits;
}

static void live_first_use(uint32_t flip, SceUInt64 start, SceUInt64 fenced, SceUInt64 end)
{
    static unsigned lines;
    if (lines > LIVE_SLOW_LINES) return;
    if (lines++ == LIVE_SLOW_LINES) {
        say("p3gxm: slow frame lines stop here (%u)\n", LIVE_SLOW_LINES);
        return;
    }
    const double ms = 1.0 / 1000.0;
    say("p3gxm: slow frame flip=%u render %.1f ms (fence %.1f ms): memblocks %u %.1f ms, rasters %u %.1f ms %zu KiB, geometry %u %.1f ms %zu KiB, mesh index %u %.1f ms, "
        "fragment programs %u %.1f ms\n",
        (unsigned)flip, (double)(end - start) * ms, (double)(fenced - start) * ms, sFirst.count[FIRST_MEMBLOCK], (double)sFirst.us[FIRST_MEMBLOCK] * ms,
        sFirst.count[FIRST_RASTER], (double)sFirst.us[FIRST_RASTER] * ms, sFirst.rasterBytes / 1024, sFirst.count[FIRST_GEOMETRY],
        (double)sFirst.us[FIRST_GEOMETRY] * ms, sFirst.geometryBytes / 1024, sFirst.count[FIRST_MESH_INDEX], (double)sFirst.us[FIRST_MESH_INDEX] * ms,
        sFirst.count[FIRST_FRAGMENT_PROGRAM], (double)sFirst.us[FIRST_FRAGMENT_PROGRAM] * ms);
}

void p3gxm_live_frame(const uint8_t *data, size_t size, uint32_t flip)
{
    const SceUInt64 start = sceKernelGetProcessTimeWide();
    const unsigned serial = sLiveSerial + 1;
    memset(&sFirst, 0, sizeof sFirst);
#if P3GXM_AUDIT
    if (!sFenceSkip && serial > sInflight) fence_wait(serial - sInflight);
#else
    if (serial > sInflight) fence_wait(serial - sInflight);
#endif
    const SceUInt64 fenced = sceKernelGetProcessTimeWide();
    if (sBuildSerial != serial) context_acquire(serial);
    frame_reset();
    sLiveFlip = flip;
    sLiveFirstAsset = sNextAsset;
    if (!read_capture(data, size)) return;
    assign_programs();
    const unsigned back = (sLiveBuffer + 1u) % LIVE_SURFACES;
    sSceneColour = &sLiveColour[back];
    sSceneSync = sLiveSync[back];
    replay_frame(0, sLiveDate, NULL);
    gxm_reorder(&sReorder, P3GXM_REORDER_TRIANGLES, index_span, write_reordered);
    const DisplayData shown = {sLiveMem[back], p3gxm_live_step};
    const SceUInt64 queued = sceKernelGetProcessTimeWide();
    const int err = sceGxmDisplayQueueAddEntry(sLiveSync[sLiveBuffer], sLiveSync[back], &shown);
    if (err < 0) say("p3gxm: sceGxmDisplayQueueAddEntry 0x%08x\n", (unsigned)err);
    sGxmCount.calls++;
    sLiveBuffer = back;
    if (++sLiveFrames == 1 || sLiveFrames % 300 == 0) {
        say("p3gxm: frame %u presented, %u draws\n", sLiveFrames, sDrawCount);
        say_alpha_tests("p3gxm");
        say_programs("p3gxm");
    }
    const SceUInt64 end = sceKernelGetProcessTimeWide();
    if (sLiveTiming) live_account(start, fenced, queued, end);
    if (end - start >= LIVE_SLOW_US && live_waits()) live_first_use(flip, start, fenced, end);
}

void p3gxm_live_rewind_assets(void) { sNextAsset = sLiveFirstAsset; }

int p3gxm_live_shot(const char *path)
{
    if (sLiveFrames == 0) return -1;
    const SceUInt64 start = sceKernelGetProcessTimeWide();
    sceGxmFinish(sCtx);
    sceGxmDisplayQueueFinish();
    const SceUInt64 idle = sceKernelGetProcessTimeWide();
    const int err = png_write_opaque(path, (const uint8_t *)sLiveMem[sLiveBuffer], WIDTH, HEIGHT, WIDTH * 4);
    const SceUInt64 written = sceKernelGetProcessTimeWide();
    say("p3gxm: shot %s of frame %u (%d): idle in %.1f ms, written in %.1f ms\n", path, sLiveFrames, err, (double)(idle - start) / 1000.0,
        (double)(written - idle) / 1000.0);
    return err;
}

void p3gxm_live_close(void)
{
    sceGxmFinish(sCtx);
    sceGxmDisplayQueueFinish();
    if (sLiveSlowOn && sLiveTiming) {
        live_slow_print(&sLiveWindow);
        char line[256];
        gxm_gpu_hist_line(&sGpuHist, line, sizeof line);
        say("%s\n", line);
    }
#if P3GXM_AUDIT
    say("p3gxm: audit done after frame %u: %u frees poisoned, %u trips\n", sBuildSerial, sPoisoned, sAuditTrips);
#endif
}

/* ---- The GPU cost bench: one capture replayed BENCH_FRAMES times per variant, each variant switching one mechanism off or swapping it ---- */

#define BENCH_FRAMES 30
#define BENCH_WARMUP 2

/* The draw's covered pixels at 960x544, the sum of its triangles' areas (Im draws only; positions are clip space with w 1). */
static float draw_area(const Draw *d)
{
    if (d->kind == MESH || d->indexCount < 3) return 0.0f;
    const ImVertex *v = d->vertices;
    double sum = 0;
    const unsigned triangles = d->primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? d->indexCount / 3 : d->indexCount - 2;
    for (unsigned t = 0; t < triangles; t++) {
        unsigned k[3];
        if (d->primitive == SCE_GXM_PRIMITIVE_TRIANGLES) k[0] = 3 * t, k[1] = 3 * t + 1, k[2] = 3 * t + 2;
        else if (d->primitive == SCE_GXM_PRIMITIVE_TRIANGLE_FAN) k[0] = 0, k[1] = t + 1, k[2] = t + 2;
        else if (d->primitive == SCE_GXM_PRIMITIVE_TRIANGLE_STRIP) k[0] = t, k[1] = t + 1, k[2] = t + 2;
        else return 0.0f;
        float x[3], y[3];
        for (int c = 0; c < 3; c++) {
            const ImVertex *p = &v[d->indices[k[c]]];
            x[c] = gxm_minf(gxm_maxf(p->pos[0], -1.0f), 1.0f) * (WIDTH / 2.0f);
            y[c] = gxm_minf(gxm_maxf(p->pos[1], -1.0f), 1.0f) * (HEIGHT / 2.0f);
        }
        sum += fabs((double)((x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]))) / 2.0;
    }
    return (float)sum;
}

enum { TEX_WHITE, TEX_POINT, TEX_CDRAM, TEX_RGBA, TEX_TABLES };
static SceGxmTexture sBenchTextures[TEX_TABLES][MAX_DRAWS];

static int palettised(const SceGxmTexture *t)
{
    const SceGxmTextureFormat f = sceGxmTextureGetFormat(t);
    return f == SCE_GXM_TEXTURE_FORMAT_P8_ABGR || f == SCE_GXM_TEXTURE_FORMAT_P4_ABGR;
}

/* A palettised texture's texel bytes (rows of whole bytes, as upload_raster packs them) and palette bytes. */
static void palettised_size(const SceGxmTexture *t, size_t *texels, size_t *palette)
{
    const int p8 = sceGxmTextureGetFormat(t) == SCE_GXM_TEXTURE_FORMAT_P8_ABGR;
    const size_t w = sceGxmTextureGetWidth(t), h = sceGxmTextureGetHeight(t);
    *texels = (p8 ? w : w / 2) * h;
    *palette = p8 ? 1024 : 64;
}

/* One memory copy per distinct texel array: draws sharing a raster share its copy. */
typedef struct { const void *from; void *to; } Moved;

static void *moved(Moved *list, unsigned *count, const void *from)
{
    for (unsigned i = 0; i < *count; i++)
        if (list[i].from == from) return list[i].to;
    return NULL;
}

/* texel_layout's rule: a palettised texture (the rasters uploaded from the game's own texels; the 32-bit ones are render targets, linear by
 * need) with power-of-two sides, the swizzled layout's requirement, at least 16 texels wide (a narrower P4 or P8 row's linear stride is not
 * its bytes, upload_raster), whose Im draws in the frame cover at least this many pixels (draw_area; meshes are not measured, so stay
 * linear): the textures that fetch enough for their layout to show in the frame's GPU time, about 1 ms at date94-1370's 4.55 ns a fused
 * fragment. */
#define SWIZZLE_MIN_PIXELS 0.25e6f
#define SWIZZLE_MAX 64

/* A texel's place in GXM's swizzled layout (Vita3K's texture::encode_morton): x and y interleaved over the square of the shorter side, y in
 * the lowest bit, then the longer side's remaining bits above them. */
static uint32_t morton(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    const uint32_t side = w < h ? w : h;
    uint32_t k = 0;
    while ((1u << k) < side) k++;
    uint32_t code = ((x >> k) | (y >> k)) << (2 * k);
    for (uint32_t b = 0; b < k; b++) code |= ((x >> b & 1u) << (2 * b + 1)) | ((y >> b & 1u) << (2 * b));
    return code;
}

/* t over other texels of the same format and size, linear or swizzled, with t's palette, filters and address modes. */
static SceGxmTexture with_texels(const SceGxmTexture *t, const void *texels, int swizzled)
{
    SceGxmTexture r;
    const SceGxmTextureFormat format = sceGxmTextureGetFormat(t);
    const unsigned w = sceGxmTextureGetWidth(t), h = sceGxmTextureGetHeight(t);
    const int err = swizzled ? sceGxmTextureInitSwizzled(&r, texels, format, w, h, 0) : sceGxmTextureInitLinear(&r, texels, format, w, h, 0);
    if (err < 0) fail(swizzled ? "sceGxmTextureInitSwizzled" : "sceGxmTextureInitLinear (texel_layout)", err);
    sceGxmTextureSetPalette(&r, sceGxmTextureGetPalette(t));
    sceGxmTextureSetMinFilter(&r, sceGxmTextureGetMinFilter(t));
    sceGxmTextureSetMagFilter(&r, sceGxmTextureGetMagFilter(t));
    sceGxmTextureSetUAddrMode(&r, sceGxmTextureGetUAddrMode(t));
    sceGxmTextureSetVAddrMode(&r, sceGxmTextureGetVAddrMode(t));
    return r;
}

/* Every draw's texture that the rule above takes, drawn from its swizzled copy (1) or from upload_raster's linear texels again (0). The
 * copies are made on the first call, for the capture loaded then; the linear texels stay, as the load's CPU scans read them. */
static void texel_layout(int swizzled)
{
    static Moved copies[SWIZZLE_MAX];
    static unsigned count;
    static int chosen;
    if (!chosen) {
        chosen = 1;
        const void *found[SWIZZLE_MAX];
        unsigned firstDraw[SWIZZLE_MAX];
        float pixels[SWIZZLE_MAX] = {0};
        unsigned candidates = 0, left = 0;
        for (unsigned i = 0; i < sDrawCount; i++) {
            const SceGxmTexture *t = &sDraws[i].texture;
            const unsigned w = sceGxmTextureGetWidth(t), h = sceGxmTextureGetHeight(t);
            const float area = draw_area(&sDraws[i]);
            if (!palettised(t) || w < 16 || (w & (w - 1)) != 0 || (h & (h - 1)) != 0 || area <= 0.0f) continue;
            const void *texels = sceGxmTextureGetData(t);
            unsigned k = 0;
            while (k < candidates && found[k] != texels) k++;
            if (k == SWIZZLE_MAX) {
                left++;
                continue;
            }
            if (k == candidates) {
                firstDraw[candidates] = i;
                found[candidates++] = texels;
            }
            pixels[k] += area;
        }
        if (left > 0) say("p3replay: swizzle rule: %u draws of textures past the first %d left linear unmeasured\n", left, SWIZZLE_MAX);
        for (unsigned k = 0; k < candidates; k++) {
            const SceGxmTexture *t = &sDraws[firstDraw[k]].texture;
            const unsigned w = sceGxmTextureGetWidth(t), h = sceGxmTextureGetHeight(t);
            const int p8 = sceGxmTextureGetFormat(t) == SCE_GXM_TEXTURE_FORMAT_P8_ABGR;
            say("p3replay: swizzle rule: %ux%u P%d %.2fM pixels: %s\n", w, h, p8 ? 8 : 4, (double)pixels[k] / 1e6,
                pixels[k] >= SWIZZLE_MIN_PIXELS ? "swizzled" : "left linear");
            if (pixels[k] < SWIZZLE_MIN_PIXELS) continue;
            size_t bytes, palette;
            palettised_size(t, &bytes, &palette);
            const uint8_t *from = found[k];
            uint8_t *to = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, (SceSize)((bytes + 4095) & ~(size_t)4095), SCE_GXM_MEMORY_ATTRIB_READ);
            /* Built in a cached buffer: the GPU's copy is uncached, and P4 writes it a nibble at a time. */
            uint8_t *staged = calloc(1, bytes);
            for (unsigned y = 0; y < h; y++)
                for (unsigned x = 0; x < w; x++) {
                    const unsigned at = y * w + x, code = morton(x, y, w, h);
                    const unsigned index = p8 ? from[at] : (from[at / 2] >> (at & 1u ? 4 : 0)) & 15u;
                    if (p8) staged[code] = (uint8_t)index;
                    else staged[code / 2] |= (uint8_t)(index << (code & 1u ? 4 : 0));
                }
            memcpy(to, staged, bytes);
            free(staged);
            copies[count++] = (Moved){from, to};
        }
    }
    for (unsigned i = 0; i < sDrawCount; i++) {
        SceGxmTexture *t = &sDraws[i].texture;
        const void *texels = sceGxmTextureGetData(t);
        for (unsigned k = 0; k < count; k++) {
            const void *current = swizzled ? copies[k].from : copies[k].to;
            if (texels != current) continue;
            *t = with_texels(t, swizzled ? copies[k].to : copies[k].from, swizzled);
            break;
        }
    }
}

/* The texture tables: every draw white; bilinear off (point); the palettised rasters copied into CDRAM (they live in uncached LPDDR); the
 * palettised rasters decoded to U8U8U8U8 in the same uncached LPDDR, so the palette lookup alone goes. P4 reads its low nibble first. */
static void bench_textures(void)
{
    static Moved cdram[MAX_DRAWS], rgba[MAX_DRAWS];
    unsigned cdramCount = 0, rgbaCount = 0;
    size_t cdramBytes = 0; /* every draw's own copy: an upper bound, as draws share rasters */
    for (unsigned i = 0; i < sDrawCount; i++) {
        const SceGxmTexture *t = &sDraws[i].texture;
        if (!palettised(t)) continue;
        size_t texels, palette;
        palettised_size(t, &texels, &palette);
        cdramBytes += 1024 + ((texels + 1023) & ~(size_t)1023);
    }
    uint8_t *cdramBase = cdramBytes ? gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, (SceSize)cdramBytes, SCE_GXM_MEMORY_ATTRIB_READ) : NULL;
    size_t cdramUsed = 0, rgbaBytes = 0;

    for (unsigned i = 0; i < sDrawCount; i++) {
        const SceGxmTexture *t = &sDraws[i].texture;
        sBenchTextures[TEX_WHITE][i] = sWhite;
        sBenchTextures[TEX_POINT][i] = *t;
        sceGxmTextureSetMinFilter(&sBenchTextures[TEX_POINT][i], SCE_GXM_TEXTURE_FILTER_POINT);
        sceGxmTextureSetMagFilter(&sBenchTextures[TEX_POINT][i], SCE_GXM_TEXTURE_FILTER_POINT);
        sBenchTextures[TEX_CDRAM][i] = *t;
        sBenchTextures[TEX_RGBA][i] = *t;
        if (!palettised(t)) continue;

        const uint8_t *from = sceGxmTextureGetData(t), *palette = sceGxmTextureGetPalette(t);
        size_t texelBytes, paletteBytes;
        palettised_size(t, &texelBytes, &paletteBytes);
        uint8_t *to = moved(cdram, &cdramCount, from);
        if (to == NULL) {
            to = cdramBase + cdramUsed;
            memcpy(to, palette, paletteBytes);
            memcpy(to + 1024, from, texelBytes);
            cdramUsed += 1024 + ((texelBytes + 1023) & ~(size_t)1023);
            cdram[cdramCount++] = (Moved){from, to};
        }
        sceGxmTextureSetPalette(&sBenchTextures[TEX_CDRAM][i], to);
        sceGxmTextureSetData(&sBenchTextures[TEX_CDRAM][i], to + 1024);

        const unsigned w = sceGxmTextureGetWidth(t), h = sceGxmTextureGetHeight(t);
        uint32_t *decoded = moved(rgba, &rgbaCount, from);
        if (decoded == NULL) {
            const int p8 = sceGxmTextureGetFormat(t) == SCE_GXM_TEXTURE_FORMAT_P8_ABGR;
            decoded = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, w * h * 4, SCE_GXM_MEMORY_ATTRIB_READ);
            rgbaBytes += (size_t)w * h * 4;
            for (unsigned y = 0; y < h; y++)
                for (unsigned x = 0; x < w; x++) {
                    const unsigned index = p8 ? from[y * w + x] : (from[(y * w + x) / 2] >> (x & 1u ? 4 : 0)) & 15u;
                    memcpy(&decoded[y * w + x], palette + index * 4, 4);
                }
            rgba[rgbaCount++] = (Moved){from, decoded};
        }
        SceGxmTexture *r = &sBenchTextures[TEX_RGBA][i];
        const int err = sceGxmTextureInitLinear(r, decoded, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, w, h, 0);
        if (err < 0) fail("sceGxmTextureInitLinear (bench rgba)", err);
        sceGxmTextureSetMinFilter(r, sceGxmTextureGetMinFilter(t));
        sceGxmTextureSetMagFilter(r, sceGxmTextureGetMagFilter(t));
        sceGxmTextureSetUAddrMode(r, sceGxmTextureGetUAddrMode(t));
        sceGxmTextureSetVAddrMode(r, sceGxmTextureGetVAddrMode(t));
    }
    say("p3replay: bench textures: %u palettised rasters, %u KB copied to CDRAM, %u KB decoded to RGBA\n", cdramCount, (unsigned)(cdramUsed / 1024),
        (unsigned)(rgbaBytes / 1024));
}

typedef struct {
    const char *name;
    unsigned limit, skipKind;
    int texture; /* a TEX_ table plus 1; 0: as recorded */
    int fp;      /* a fragment variant (fragment_source) with no uniforms, plus 1; 0: as recorded */
    int noBlend, oneTestPass, noDepth, noTargetScenes, present;
    int swizzled; /* texel_layout's textures drawn from their swizzled copies */
    unsigned ask; /* the P3GXM_BENCH_ group that asks for it; 0: any of them */
    int queued;   /* behind bench_queue's scene */
    int floats, mapsApart, hazeFull, hazeNoDepth, twin;
} BenchVariant;

#if P3GXM_BENCH
/* The programs of the frame in floats, or the shipped ones again. What build_programs made of half floats is swapped as a whole with the other
 * set, built at the first call, and the draws are given their programs anew. */
static void draw_in_floats(int floats)
{
    static const struct {
        void *at;
        size_t size;
    } made[] = {{sFragment, sizeof sFragment}, {sBlended, sizeof sBlended}, {sFused, sizeof sFused}, {sFusedBlended, sizeof sFusedBlended},
                {sFusedHaze, sizeof sFusedHaze}, {sDual, sizeof sDual}, {sDualFp, sizeof sDualFp}, {&sFlash, sizeof sFlash},
                {&sFlashFp, sizeof sFlashFp}, {&sTwiceProg, sizeof sTwiceProg}, {&sTwiceFp, sizeof sTwiceFp}, {&sHazeFp, sizeof sHazeFp},
                {&sHazeAddFp, sizeof sHazeAddFp}, {&sHazeCompositeFp, sizeof sHazeCompositeFp}, {&sHazeSumFp, sizeof sHazeSumFp},
                {&sHazeSubtractFp, sizeof sHazeSubtractFp}};
    enum { MADE = sizeof made / sizeof *made };
    static void *other[MADE];
    if (floats == sInFloats) return;
    sInFloats = floats;
    const int build = other[0] == NULL;
    for (unsigned k = 0; k < MADE; k++) {
        void *shown = malloc(made[k].size);
        if (shown == NULL) fail("draw_in_floats: no memory", (int)made[k].size);
        memcpy(shown, made[k].at, made[k].size);
        if (build) memset(made[k].at, 0, made[k].size);
        else memcpy(made[k].at, other[k], made[k].size);
        free(other[k]);
        other[k] = shown;
    }
    if (build) {
        build_fragment_variants();
        for (int fog = 0; fog < 2; fog++) {
            build_dual(DUAL_OVER, fog);
            build_dual(DUAL_ADD, fog);
        }
        if (sFuse != FUSE_OFF) build_fused((unsigned)sFuse);
        if (sHazeLowres) build_haze();
    if (sHazeLowres && P3GXM_HAZE_MESHES) build_haze_meshes();
        say_programs("p3replay: bench floats");
    }
    assign_programs();
}

static void build_twin(void)
{
    if (!program("fp-tex-twin", fragment_source(FP_TEXTURE), 1, &sFragment[FP_TWIN].program)) fail("the textured program's twin", 0);
}

/* A scene that keeps the GPU's fragment work busy for longer than the CPU takes to issue a frame, on a surface nothing reads. The bench's `gpu`
 * starts at the end of the frame's last scene, by when the GPU may have drawn the scenes before it; behind this one the frame's scenes follow
 * each other with no gap, so `wall` between two queued variants differs by what the GPU spends more. */
#define QUEUE_LAYERS 40
static void bench_queue(void)
{
    static ImVertex *corner;
    static uint16_t *strip;
    static SceGxmFragmentProgram *layerFp; /* kept from the first call: the same whatever the variant swaps */
    if (corner == NULL) {
        layerFp = blended_with(FP_TEXTURE, &sImProg, 1, SCE_GXM_COLOR_MASK_ALL);
        corner = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, 4096, SCE_GXM_MEMORY_ATTRIB_READ);
        strip = (uint16_t *)(corner + 4);
        for (unsigned k = 0; k < 4; k++) {
            corner[k] = (ImVertex){{k & 1u ? 1.0f : -1.0f, k & 2u ? 1.0f : -1.0f, 0, 1}, {1, 1, 1, 0.5f}, {0}, 1};
            strip[k] = (uint16_t)k;
        }
    }
    begin_scene(sTarget, NULL, &sLiveColour[0], WIDTH, HEIGHT, &sDepth);
    set_depth(0, 0);
    sState.want.vp = sImVp;
    sState.want.stream[0] = corner;
    gxm_want_texture(&sState, sTexUnit, &sWhite);
    sState.want.fp = layerFp;
    for (unsigned layer = 0; layer < QUEUE_LAYERS; layer++) {
        gxm_state_apply(&sState, sCtx);
        sceGxmDraw(sCtx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, strip, 4);
    }
    const int err = sceGxmEndScene(sCtx, NULL, NULL);
    if (err < 0) fail("sceGxmEndScene (the queue)", err);
}
#endif

static double percentile95(double *v, int n)
{
    qsort(v, (size_t)n, sizeof *v, cmp_double);
    return v[(n - 1) * 95 / 100];
}

static void bench_variant(const BenchVariant *v)
{
    static Times times, warmup;
    sLimit = v->limit;
    sSkipKind = v->skipKind;
    memset(&sBench, 0, sizeof sBench);
    sBench.texture = v->texture ? sBenchTextures[v->texture - 1] : NULL;
    sBench.fp = v->fp;
    sBench.noBlend = v->noBlend;
    sBench.oneTestPass = v->oneTestPass;
    sBench.noDepth = v->noDepth;
    sBench.noTargetScenes = v->noTargetScenes;
    sBench.mapsApart = v->mapsApart;
    sBench.hazeFull = v->hazeFull;
    sBench.hazeNoDepth = v->hazeNoDepth;
    sBench.twin = v->twin;
#if P3GXM_BENCH
    draw_in_floats(v->floats);
#endif
    texel_layout(v->swizzled);

    unsigned front = 0, gxmDraws = 0, scenes = 0;
    double fragments = 0;
    memset(&times, 0, sizeof times);
    memset(&warmup, 0, sizeof warmup);
    for (int f = 0; f < BENCH_WARMUP + BENCH_FRAMES; f++) {
        const unsigned back = front ^ 1u;
        sSceneColour = v->present ? &sLiveColour[back] : &sColour;
        sSceneSync = v->present ? sLiveSync[back] : NULL;
#if P3GXM_BENCH
        if (v->queued) bench_queue();
#endif
        sGxmCount.draws = sBench.scenes = sBench.programs = 0;
        sBench.lastProgram = NULL;
        sBench.fragments = 0;
        replay_frame(0, DATE_STENCIL, f < BENCH_WARMUP ? &warmup : &times);
        gxmDraws = sGxmCount.draws;
        scenes = sBench.scenes;
        fragments = sBench.fragments;
        if (v->present) {
            const DisplayData shown = {sLiveMem[back], -1};
            const int err = sceGxmDisplayQueueAddEntry(sLiveSync[front], sLiveSync[back], &shown);
            if (err < 0) fail("sceGxmDisplayQueueAddEntry", err);
            front = back;
        }
    }
    if (v->present) sceGxmDisplayQueueFinish();
    sSceneColour = &sColour;
    sSceneSync = NULL;

    if (times.count == 0) {
        say("bench %s: no stamped frame (%d missed)\n", v->name, times.missed);
        return;
    }
    double gpu = 0, vertex = 0, wall = 0, issued = 0;
    for (int i = 0; i < times.count; i++) {
        gpu += times.gpuMs[i];
        vertex += times.vertexMs[i];
        wall += times.wallMs[i];
        issued += times.issueMs[i];
    }
    const double n = times.count;
    say("bench %s: draws %u scenes %u fragments %.2fM gpu %.3f/%.3f ms vertex %.3f ms issue %.3f/%.3f ms wall %.3f/%.3f ms frames %d missed %d programs %u\n",
        v->name, gxmDraws, scenes, fragments / 1e6, gpu / n, percentile95(times.gpuMs, times.count), vertex / n, issued / n,
        percentile95(times.issueMs, times.count), wall / n, percentile95(times.wallMs, times.count), times.count, times.missed, sBench.programs);
}

/* A sweep stop as the frame can be cut there: a stop inside the haze group moves to its end (the group is one scene and one composite),
 * and one between a fused pair's stamp and layer to the stamp (a fused stamp draws nothing of its own). Needs this frame's haze group. */
static unsigned sweep_stop(unsigned stop)
{
    if (stop > sDrawCount) stop = sDrawCount;
    if (sHazeEnd > sHazeFirst && stop > sHazeFirst && stop < sHazeEnd) return sHazeEnd;
    if (sFuse != FUSE_OFF && stop > 0 && stop < sDrawCount && sDraws[stop - 1].fused == FUSED_STAMP) return stop - 1;
    return stop;
}

#if P3GXM_BENCH
/* The variants bench.txt asks for by group, each behind bench_queue's scene, and what each leaves of the shipped picture. */
static void bench_asked(unsigned asks)
{
    const BenchVariant variants[] = {
        {.name = "queued-empty-scene", .limit = 0, .queued = 1},
        {.name = "queued-full", .limit = ~0u, .queued = 1},
        {.name = "queued-floats", .limit = ~0u, .queued = 1, .ask = P3GXM_BENCH_FLOATS, .floats = 1},
        {.name = "queued-maps-apart", .limit = ~0u, .queued = 1, .ask = P3GXM_BENCH_MAPS, .mapsApart = 1},
        {.name = "queued-maps-out", .limit = ~0u, .queued = 1, .ask = P3GXM_BENCH_MAPS, .noTargetScenes = 1},
        {.name = "queued-haze-no-depth", .limit = ~0u, .queued = 1, .ask = P3GXM_BENCH_HAZE, .hazeNoDepth = 1},
        {.name = "queued-haze-full-size", .limit = ~0u, .queued = 1, .ask = P3GXM_BENCH_HAZE, .hazeFull = 1},
        {.name = "queued-one-program", .limit = ~0u, .queued = 1, .ask = P3GXM_BENCH_PROGRAMS, .fp = FP_TEXTURE + 1, .oneTestPass = 1},
        {.name = "queued-programs-as-recorded", .limit = ~0u, .queued = 1, .ask = P3GXM_BENCH_PROGRAMS, .fp = FP_TEXTURE + 1, .oneTestPass = 1,
         .twin = TWIN_RECORDED},
        {.name = "queued-programs-every-draw", .limit = ~0u, .queued = 1, .ask = P3GXM_BENCH_PROGRAMS, .fp = FP_TEXTURE + 1, .oneTestPass = 1,
         .twin = TWIN_EVERY_DRAW},
        {.name = "queued-full-again", .limit = ~0u, .queued = 1},
    };
    if (asks & P3GXM_BENCH_PROGRAMS) build_twin();
    uint32_t *shipped = malloc(WIDTH * HEIGHT * 4);
    if (shipped == NULL) fail("bench_asked: no memory", 0);
    for (unsigned v = 0; v < sizeof variants / sizeof *variants; v++) {
        if (variants[v].ask != 0 && !(variants[v].ask & asks)) continue;
        bench_variant(&variants[v]);
        if (variants[v].limit == 0) continue;
        if (strcmp(variants[v].name, "queued-full") == 0) memcpy(shipped, sColourMem, WIDTH * HEIGHT * 4);
        else surface_diff(shipped, sColourMem, variants[v].name);
    }
    free(shipped);
    draw_in_floats(0);
}
#endif

int p3gxm_bench(const uint8_t *data, size_t size, const char *source, const unsigned *stops, unsigned stopCount, unsigned asks)
{
    const SceUID thread = replay_open(data, size, source);
    if (thread < 0) return 1;
    live_surfaces();
    bench_textures();
    sCounting = 1;
    double total = 0;
    for (unsigned i = 0; i < sDrawCount; i++) total += sDrawArea[i] = draw_area(&sDraws[i]);
    unsigned testTwice = 0;
    for (unsigned i = 0; i < sDrawCount; i++) testTwice += sDraws[i].testMode == ALPHA_TEST_TWO_PASS;
    say("p3replay: bench %s: %u draws (%u drawn twice for the alpha test's failing half), %u passes, %.2fM pixels of triangles, %d frames a variant\n",
        source, sDrawCount, testTwice, sPassCount, total / 1e6, BENCH_FRAMES);

    /* Name: the mechanism the variant switches off or swaps; "full" is every draw as recorded (the "all" of the draw limits). */
    const BenchVariant variants[] = {
        {.name = "full", .limit = ~0u},
        {.name = "full-swizzled", .limit = ~0u, .swizzled = 1},
        {.name = "full-again", .limit = ~0u},
        {.name = "limit-0-empty-scene", .limit = 0},
        {.name = "limit-1", .limit = 1},
        {.name = "limit-10", .limit = 10},
        {.name = "limit-40", .limit = 40},
        {.name = "no-clears", .limit = ~0u, .skipKind = 1u << CLEAR},
        {.name = "no-blend", .limit = ~0u, .noBlend = 1},
        {.name = "no-depth", .limit = ~0u, .noDepth = 1},
        {.name = "no-alpha-fail-pass", .limit = ~0u, .oneTestPass = 1},
        {.name = "tex-white-1x1", .limit = ~0u, .texture = TEX_WHITE + 1},
        {.name = "tex-point-filter", .limit = ~0u, .texture = TEX_POINT + 1},
        {.name = "tex-palettised-in-cdram", .limit = ~0u, .texture = TEX_CDRAM + 1},
        {.name = "tex-palette-decoded-rgba", .limit = ~0u, .texture = TEX_RGBA + 1},
        {.name = "fp-textured-no-discard-no-uniforms", .limit = ~0u, .fp = FP_TEXTURE + 1},
        {.name = "fp-colour-only", .limit = ~0u, .fp = 1},
        {.name = "one-scene-no-target-scenes", .limit = ~0u, .noTargetScenes = 1},
        {.name = "display-queue-double-buffer", .limit = ~0u, .present = 1},
        {.name = "floor-colour-only-one-pass-no-blend", .limit = ~0u, .fp = 1, .oneTestPass = 1, .noBlend = 1},
    };
    const SceUInt64 start = sceKernelGetProcessTimeWide();
    for (unsigned v = 0; v < sizeof variants / sizeof *variants; v++) bench_variant(&variants[v]);
#if P3GXM_BENCH
    if (asks != 0) bench_asked(asks);
#else
    (void)asks;
#endif
    sLimit = ~0u;
    sSkipKind = 0;
    memset(&sBench, 0, sizeof sBench);
    texel_layout(0);
    replay_frame(0, DATE_STENCIL, NULL);
    save_png("bench-full");
    /* The layouts hold the same texels, so the surfaces must match word for word; this GPU's reading of the swizzled layout decides it. */
    uint32_t *linear = malloc(WIDTH * HEIGHT * 4);
    memcpy(linear, sColourMem, WIDTH * HEIGHT * 4);
    texel_layout(1);
    replay_frame(0, DATE_STENCIL, NULL);
    sceGxmFinish(sCtx);
    surface_diff(linear, sColourMem, "bench swizzled against linear");
    free(linear);
    texel_layout(0);

    if (stopCount > 0) {
        replay_frame(0, DATE_STENCIL, NULL);
        say("p3replay: bench sweep: %u stops of %u draws, haze group %u-%u\n", stopCount, sDrawCount, sHazeFirst, sHazeEnd);
        unsigned last = ~0u;
        for (unsigned k = 0; k < stopCount; k++) {
            const unsigned stop = sweep_stop(stops[k]);
            if (stop == last) continue;
            last = stop;
            char name[24];
            snprintf(name, sizeof name, "upto-%u", stop);
            const BenchVariant upto = {.name = name, .limit = ~0u};
            sStop = stop;
            bench_variant(&upto);
        }
        sStop = ~0u;
    }

    sQuit = 1;
    sceKernelWaitThreadEnd(thread, NULL, NULL);
    say("p3replay: bench done in %.1f s\n", (double)(sceKernelGetProcessTimeWide() - start) / 1e6);
    return 0;
}
