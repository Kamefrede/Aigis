/* The Vita's libraries as src/render/gxm/ calls them, for the replay app on an x86 host (run.sh): nothing is drawn. It counts the sceGxm
 * calls of a frame by function, and hashes every triangle with all the state its pixels depend on (the programs, the uniforms' and
 * palette's values, the textures' texels, palettes and other fields, the depth, stencil, cull and clip state, the vertices' bytes), in
 * order. Two builds whose traces are equal ask GXM for the same pixels, wherever each keeps its memory: no address is hashed. A surface goes
 * by its turn among the blocks made surfaces, as nothing is drawn into it here. Not seen: a write to memory that a frame in flight still
 * reads, texels past a row's width, and the frames between the traced ones. The pixel hash is the same for the order each pixel gets its triangles in, whatever draws they come in:
 * equal ones ask for the same pixels even when triangles that share no pixel change places. Nothing GXM leaves open is taken for granted: a scene starts with every state unset, and a program
 * set drops the default uniform buffer reserved for the one before. A draw that needs a state then unset is an error, and fails the run. */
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

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "arm_neon.h"

#define FRAME_EVERY 100u /* the live loop's frames 0, 100, 200 and 300 are traced: the last one is the settled frame */

/* ---- Counts ---- */

typedef struct { const char *name; unsigned calls, repeats; } Count;
static Count sCounts[96], sFrameCounts[96];
static unsigned sKinds, sFrames, sTriangles, sErrors;
static uint64_t sTrace = 14695981039346656037ull;
static uint64_t sPixels; /* paint_scene() */
static FILE *sTraceFile;

static Count *counted(const char *name)
{
    unsigned k = 0;
    while (k < sKinds && sCounts[k].name != name) k++;
    if (k == sKinds) sCounts[sKinds++].name = name;
    sCounts[k].calls++;
    return &sCounts[k];
}
#define CALL() Count *const call = counted(__func__); (void)call

static void broken(const char *what)
{
    if (sErrors++ < 20) fprintf(stderr, "gxm-host: frame %u, triangle %u: %s\n", sFrames, sTriangles, what);
}

/* ---- Kernel ---- */

static struct { uint8_t *base; SceSize size; unsigned surface; } sBlocks[4096]; /* size 0: freed; surface: its turn among the surfaces, 0 for none */
static unsigned sBlockCount, sSurfaces;

SceUID sceKernelAllocMemBlock(const char *name, SceKernelMemBlockType type, SceSize size, SceKernelAllocMemBlockOpt *opt)
{
    (void)name; (void)type; (void)opt;
    unsigned b = 0;
    while (b < sBlockCount && sBlocks[b].size != 0) b++;
    if (b == sizeof sBlocks / sizeof *sBlocks) return -1;
    void *base = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) return -1;
    if (b == sBlockCount) sBlockCount++;
    sBlocks[b].base = base;
    sBlocks[b].size = size;
    sBlocks[b].surface = 0;
    return (SceUID)b + 1;
}

int sceKernelGetMemBlockBase(SceUID id, void **base) { *base = sBlocks[id - 1].base; return 0; }

SceUID sceKernelFindMemBlockByAddr(const void *at, SceSize size)
{
    (void)size;
    for (unsigned b = 0; b < sBlockCount; b++)
        if (sBlocks[b].size != 0 && (const uint8_t *)at >= sBlocks[b].base && (const uint8_t *)at < sBlocks[b].base + sBlocks[b].size) return (SceUID)b + 1;
    return -1;
}

int sceKernelGetMemBlockInfoByAddr(void *at, SceKernelMemBlockInfo *info)
{
    const SceUID id = sceKernelFindMemBlockByAddr(at, 0);
    if (id < 0) return -1;
    info->mappedBase = sBlocks[id - 1].base;
    info->mappedSize = sBlocks[id - 1].size;
    return 0;
}

int sceKernelFreeMemBlock(SceUID id)
{
    munmap(sBlocks[id - 1].base, sBlocks[id - 1].size);
    sBlocks[id - 1].size = 0;
    return 0;
}

SceUInt64 sceKernelGetProcessTimeWide(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (SceUInt64)now.tv_sec * 1000000u + (SceUInt64)now.tv_nsec / 1000u;
}

static SceKernelThreadEntry sEntry[8];
static pthread_t sThreads[8];
static unsigned sThreadCount;
static void *thread_main(void *entry) { ((SceKernelThreadEntry)entry)(0, NULL); return NULL; }
SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int priority, SceSize stack, SceUInt attributes, int cpus, const SceKernelThreadOptParam *option)
{
    (void)name; (void)priority; (void)stack; (void)attributes; (void)cpus; (void)option;
    sEntry[sThreadCount] = entry;
    return (SceUID)++sThreadCount;
}
int sceKernelStartThread(SceUID id, SceSize size, void *arguments)
{
    (void)size; (void)arguments;
    return pthread_create(&sThreads[id - 1], NULL, thread_main, (void *)sEntry[id - 1]);
}
int sceKernelWaitThreadEnd(SceUID id, int *status, SceUInt *timeout) { (void)status; (void)timeout; return pthread_join(sThreads[id - 1], NULL); }
int sceKernelDelayThread(SceUInt us) { return usleep(us); }

static void report(void)
{
    static const struct { const char *kind; const char *names[8]; } kinds[] = {
        {"draws", {"sceGxmDraw"}},
        {"depth", {"sceGxmSetFrontDepthFunc", "sceGxmSetFrontDepthWriteEnable"}},
        {"cull", {"sceGxmSetCullMode"}},
        {"stencil", {"sceGxmSetFrontStencilFunc", "sceGxmSetFrontStencilRef"}},
        {"vertex program", {"sceGxmSetVertexProgram"}},
        {"fragment program", {"sceGxmSetFragmentProgram", "sceGxmSetFrontFragmentProgramEnable"}},
        {"textures", {"sceGxmSetFragmentTexture"}},
        {"streams", {"sceGxmSetVertexStream"}},
        {"uniform reserves", {"sceGxmReserveVertexDefaultUniformBuffer", "sceGxmReserveFragmentDefaultUniformBuffer"}},
        {"uniform sets", {"sceGxmSetUniformDataF"}},
        {"palettes", {"sceGxmSetVertexUniformBuffer"}},
        {"clip, viewport", {"sceGxmSetRegionClip", "sceGxmSetViewport"}},
        {"scenes", {"sceGxmBeginScene", "sceGxmEndScene", "sceGxmDisplayQueueAddEntry"}},
        {"resource index", {"sceGxmProgramParameterGetResourceIndex"}},
    };
    unsigned context = 0, all = 0;
    const unsigned counted = sFrames != 0 ? sKinds : 0; /* the replay flips no frame: no table */
    for (unsigned k = 0; k < counted; k++) all += sFrameCounts[k].calls;
    if (counted != 0) printf("%-18s %6s %8s\n", "kind", "calls", "repeats");
    for (unsigned g = 0; counted != 0 && g < sizeof kinds / sizeof *kinds; g++) {
        unsigned calls = 0, repeats = 0;
        for (unsigned n = 0; n < 8 && kinds[g].names[n] != NULL; n++)
            for (unsigned k = 0; k < sKinds; k++)
                if (strcmp(sFrameCounts[k].name, kinds[g].names[n]) == 0) calls += sFrameCounts[k].calls, repeats += sFrameCounts[k].repeats;
        printf("%-18s %6u %8u\n", kinds[g].kind, calls, repeats);
        context += calls;
    }
    if (counted != 0) printf("%-18s %6u\n%-18s %6u\n%-18s %6u\n", "sum", context, "texture words", all - context, "all sceGxm", all);
    if (getenv("GXM_HOST_CALLS") != NULL)
        for (unsigned k = 0; k < counted; k++) printf("  %s %u (%u repeats)\n", sFrameCounts[k].name, sFrameCounts[k].calls, sFrameCounts[k].repeats);
    printf("trace %016llx over %u triangles, pixels %016llx, %u errors\n", (unsigned long long)sTrace, sTriangles, (unsigned long long)sPixels, sErrors);
}

int sceKernelExitProcess(int status)
{
    report();
    fflush(stdout);
    if (sTraceFile != NULL) fclose(sTraceFile);
    _exit(status != 0 ? status : sErrors != 0);
}

SceUID sceKernelGetStdout(void) { return 2; }
SceUID sceKernelLoadStartModule(const char *path, SceSize args, void *argp, int flags, SceKernelLMOption *option, int *status)
{
    (void)path; (void)args; (void)argp; (void)flags; (void)option; (void)status;
    return 1;
}
SceUID sceIoOpen(const char *file, int flags, SceMode mode) { (void)file; (void)flags; (void)mode; return -1; }
SceSSize sceIoWrite(SceUID fd, const void *data, SceSize size) { return write(fd, data, size); }
int sceIoGetstat(const char *file, SceIoStat *stat) { (void)file; (void)stat; return -1; }
int sceIoMkdir(const char *dir, SceMode mode) { (void)dir; (void)mode; return 0; }

int sceDisplaySetFrameBuf(const SceDisplayFrameBuf *p, SceDisplaySetBufSync sync) { (void)p; (void)sync; return 0; }
int sceDisplayGetRefreshRate(float *hz) { *hz = 59.94f; return 0; }
int sceDisplayGetVcount(void) { return 0; }
int sceDisplayWaitVblankStart(void) { return 0; }

/* ---- Shaders: a program is its source; it has the parameters whose names are words of the source ---- */

static const SceShaccCgCallbackList *sCallbacks;
int sceShaccCgExtEnableExtensions() { return 0; }
int sceShaccCgSetDefaultAllocator(void *(*take)(unsigned int), void (*give)(void *)) { (void)take; (void)give; return 0; }
const char *sceShaccCgGetVersionString(void) { return "none"; }
int sceShaccCgInitializeCompileOptions(SceShaccCgCompileOptions *o) { memset(o, 0, sizeof *o); return 0; }
void sceShaccCgInitializeCallbackList(SceShaccCgCallbackList *c, SceShaccCgCallbackDefaults d) { (void)d; memset(c, 0, sizeof *c); }
const SceShaccCgCompileOutput *sceShaccCgCompileProgram(const SceShaccCgCompileOptions *options, const SceShaccCgCallbackList *callbacks, int unk)
{
    (void)unk;
    sCallbacks = callbacks;
    static SceShaccCgCompileOutput out;
    const SceShaccCgSourceFile *source = callbacks->openFile(options->mainSourceFile, NULL, options, NULL);
    out.programData = (const uint8_t *)source->text;
    out.programSize = source->size + 1;
    return &out;
}
void sceShaccCgDestroyCompileOutput(const SceShaccCgCompileOutput *out) { (void)out; }

struct SceGxmProgramParameter { const char *name; unsigned index; };
static int in_source(const SceGxmProgram *p, const char *name)
{
    static const char word[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
    const char *source = (const char *)p;
    const size_t length = strlen(name);
    for (const char *at = source; (at = strstr(at, name)) != NULL; at += length)
        if ((at == source || strchr(word, at[-1]) == NULL) && (at[length] == '\0' || strchr(word, at[length]) == NULL)) return 1;
    return 0;
}
/* The resource index: a sampler's texture unit, a uniform's first word in the default buffer. */
static SceGxmProgramParameter kParameters[] = {{"tex", 0}, {"stampTex", 1}, {"dualTex", 1}, {"fogColour", 0}, {"flash", 0}, {"test", 4}, {"fix", 5}, {"u", 0}, {"position", 0},
    {"normal", 1}, {"uv", 2}, {"prelit", 3}, {"boneIndex", 4}, {"boneWeight", 5}, {"uv2", 6}, {"colour", 7}, {"fog", 8}, {"stampColour", 9}, {"stampUv", 10}};
const SceGxmProgramParameter *sceGxmProgramFindParameterByName(const SceGxmProgram *program, const char *name)
{
    for (unsigned k = 0; k < sizeof kParameters / sizeof *kParameters; k++)
        if (strcmp(kParameters[k].name, name) == 0) return in_source(program, name) ? &kParameters[k] : NULL;
    fprintf(stderr, "gxm-host: no parameter %s in fake.c\n", name);
    exit(1);
}
unsigned int sceGxmProgramParameterGetResourceIndex(const SceGxmProgramParameter *p) { CALL(); return p->index; }
unsigned int sceGxmProgramGetSize(const SceGxmProgram *p) { return (unsigned)strlen((const char *)p); }

static uint64_t hash(uint64_t h, const void *data, size_t bytes)
{
    const uint8_t *at = data;
    for (; bytes >= 4; at += 4, bytes -= 4) {
        uint32_t w;
        memcpy(&w, at, 4);
        h = (h ^ w) * 0x9e3779b97f4a7c15ull;
        h ^= h >> 32;
    }
    for (; bytes > 0; at++, bytes--) h = (h ^ *at) * 1099511628211ull;
    return h;
}

struct SceGxmVertexProgram { uint64_t id; unsigned streams, stride[2]; int uniforms, palette, skinned; };
struct SceGxmFragmentProgram { uint64_t id; int uniforms, texture[2]; };

int sceGxmShaderPatcherCreate(const SceGxmShaderPatcherParams *p, SceGxmShaderPatcher **out) { (void)p; *out = (SceGxmShaderPatcher *)1; return 0; }
int sceGxmShaderPatcherRegisterProgram(SceGxmShaderPatcher *s, const SceGxmProgram *p, SceGxmShaderPatcherId *id) { (void)s; *id = (SceGxmShaderPatcherId)p; return 0; }
int sceGxmShaderPatcherCreateVertexProgram(SceGxmShaderPatcher *s, SceGxmShaderPatcherId id, const SceGxmVertexAttribute *attributes, unsigned int count,
                                           const SceGxmVertexStream *streams, unsigned int streamCount, SceGxmVertexProgram **out)
{
    (void)s;
    const SceGxmProgram *source = (const SceGxmProgram *)id;
    SceGxmVertexProgram *p = calloc(1, sizeof *p);
    p->id = hash(hash(1, source, strlen((const char *)source)), attributes, count * sizeof *attributes);
    p->streams = streamCount;
    for (unsigned k = 0; k < streamCount; k++) p->stride[k] = streams[k].stride;
    p->uniforms = in_source(source, "u");
    p->palette = in_source(source, "palette");
    p->skinned = in_source(source, "boneIndex");
    *out = p;
    return 0;
}
int sceGxmShaderPatcherCreateFragmentProgram(SceGxmShaderPatcher *s, SceGxmShaderPatcherId id, SceGxmOutputRegisterFormat format, SceGxmMultisampleMode samples,
                                             const SceGxmBlendInfo *blend, const SceGxmProgram *vertex, SceGxmFragmentProgram **out)
{
    (void)s; (void)format; (void)samples; (void)vertex;
    const SceGxmProgram *source = (const SceGxmProgram *)id;
    SceGxmFragmentProgram *p = calloc(1, sizeof *p);
    p->id = hash(2, source, strlen((const char *)source));
    if (blend != NULL) p->id = hash(p->id, blend, sizeof *blend);
    p->uniforms = in_source(source, "fogColour") || in_source(source, "flash") || in_source(source, "test") || in_source(source, "fix");
    p->texture[0] = in_source(source, "tex");
    p->texture[1] = in_source(source, "stampTex") || in_source(source, "dualTex");
    *out = p;
    return 0;
}
unsigned int sceGxmShaderPatcherGetBufferMemAllocated(const SceGxmShaderPatcher *s) { (void)s; return 0; }
unsigned int sceGxmShaderPatcherGetVertexUsseMemAllocated(const SceGxmShaderPatcher *s) { (void)s; return 0; }
unsigned int sceGxmShaderPatcherGetFragmentUsseMemAllocated(const SceGxmShaderPatcher *s) { (void)s; return 0; }
unsigned int sceGxmShaderPatcherGetHostMemAllocated(const SceGxmShaderPatcher *s) { (void)s; return 0; }

/* ---- Textures and surfaces, by the control words' fields in psp2/gxm.h ---- */

static int texture_init(SceGxmTexture *t, const void *data, SceGxmTextureFormat format, unsigned w, unsigned h, SceGxmTextureType type)
{
    memset(t, 0, sizeof *t);
    t->generic.vaddr_mode = t->generic.uaddr_mode = SCE_GXM_TEXTURE_ADDR_CLAMP;
    t->generic.format0 = format >> 31;
    t->generic2.height = h - 1u;
    t->generic2.width = w - 1u;
    t->generic2.base_format = format >> 24 & 31u;
    t->generic2.type = type >> 29;
    t->data_addr = (uintptr_t)data >> 2;
    t->swizzle_format = format >> 12 & 7u;
    t->normalize_mode = 1;
    return 0;
}
int sceGxmTextureInitLinear(SceGxmTexture *t, const void *data, SceGxmTextureFormat f, unsigned int w, unsigned int h, unsigned int mips)
{
    CALL();
    (void)mips;
    return texture_init(t, data, f, w, h, SCE_GXM_TEXTURE_LINEAR);
}
int sceGxmTextureInitSwizzled(SceGxmTexture *t, const void *data, SceGxmTextureFormat f, unsigned int w, unsigned int h, unsigned int mips)
{
    CALL();
    (void)mips;
    texture_init(t, data, f, w, h, SCE_GXM_TEXTURE_SWIZZLED);
    t->swizzled_cube.reserved0 = t->swizzled_cube.reserved1 = 0;
    t->swizzled_cube.height_pot = 31u - (unsigned)__builtin_clz(h);
    t->swizzled_cube.width_pot = 31u - (unsigned)__builtin_clz(w);
    return 0;
}
int sceGxmTextureInitLinearStrided(SceGxmTexture *t, const void *data, SceGxmTextureFormat f, unsigned int w, unsigned int h, unsigned int stride)
{
    CALL();
    texture_init(t, data, f, w, h, SCE_GXM_TEXTURE_LINEAR_STRIDED);
    const unsigned words = stride / 4u - 1u;
    t->linear_strided.stride_ext = words & 3u;
    t->linear_strided.stride_low = words >> 2 & 7u;
    t->linear_strided.stride = words >> 5;
    return 0;
}
static int swizzled(const SceGxmTexture *t) { return t->generic2.type == SCE_GXM_TEXTURE_SWIZZLED >> 29; }
static int strided(const SceGxmTexture *t) { return t->generic2.type == SCE_GXM_TEXTURE_LINEAR_STRIDED >> 29; }
int sceGxmTextureSetMinFilter(SceGxmTexture *t, SceGxmTextureFilter f) { CALL(); if (strided(t)) return -1; t->generic.min_filter = f; return 0; }
int sceGxmTextureSetMagFilter(SceGxmTexture *t, SceGxmTextureFilter f) { CALL(); t->generic.mag_filter = f; return 0; }
int sceGxmTextureSetUAddrMode(SceGxmTexture *t, SceGxmTextureAddrMode m) { CALL(); t->generic.uaddr_mode = m; return 0; }
int sceGxmTextureSetVAddrMode(SceGxmTexture *t, SceGxmTextureAddrMode m) { CALL(); t->generic.vaddr_mode = m; return 0; }
int sceGxmTextureSetData(SceGxmTexture *t, const void *data) { CALL(); t->data_addr = (uintptr_t)data >> 2; return 0; }
int sceGxmTextureSetPalette(SceGxmTexture *t, const void *palette)
{
    CALL();
    if ((uintptr_t)palette % 64u != 0) broken("a palette not at a multiple of 64 bytes");
    t->palette_addr = (uintptr_t)palette >> 6;
    return 0;
}
static unsigned texture_width(const SceGxmTexture *t) { return swizzled(t) ? 1u << t->swizzled_cube.width_pot : t->generic2.width + 1u; }
static unsigned texture_height(const SceGxmTexture *t) { return swizzled(t) ? 1u << t->swizzled_cube.height_pot : t->generic2.height + 1u; }
SceGxmTextureFilter sceGxmTextureGetMinFilter(const SceGxmTexture *t) { CALL(); return strided(t) ? t->generic.mag_filter : t->generic.min_filter; }
SceGxmTextureFilter sceGxmTextureGetMagFilter(const SceGxmTexture *t) { CALL(); return t->generic.mag_filter; }
SceGxmTextureAddrMode sceGxmTextureGetUAddrMode(const SceGxmTexture *t) { CALL(); return t->generic.uaddr_mode; }
SceGxmTextureAddrMode sceGxmTextureGetVAddrMode(const SceGxmTexture *t) { CALL(); return t->generic.vaddr_mode; }
unsigned int sceGxmTextureGetWidth(const SceGxmTexture *t) { CALL(); return texture_width(t); }
unsigned int sceGxmTextureGetHeight(const SceGxmTexture *t) { CALL(); return texture_height(t); }
void *sceGxmTextureGetData(const SceGxmTexture *t) { CALL(); return (void *)(uintptr_t)(t->data_addr << 2); }
void *sceGxmTextureGetPalette(const SceGxmTexture *t) { CALL(); return (void *)(uintptr_t)(t->palette_addr << 6); }
SceGxmTextureFormat sceGxmTextureGetFormat(const SceGxmTexture *t)
{
    CALL();
    return (SceGxmTextureFormat)((unsigned)t->generic2.base_format << 24 | (unsigned)t->generic.format0 << 31 | (unsigned)t->swizzle_format << 12);
}

/* Where a surface is, or a texture over one: its block's turn among the surfaces and the bytes into it; 0 and 0 for any other memory. */
static uint64_t surface_hash(uint64_t h, const uint8_t *at)
{
    const SceUID id = sceKernelFindMemBlockByAddr(at, 0);
    uint32_t place[2] = {0, 0};
    if (id > 0 && sBlocks[id - 1].surface != 0) place[0] = sBlocks[id - 1].surface, place[1] = (uint32_t)(at - sBlocks[id - 1].base);
    return hash(h, place, sizeof place);
}

static uint64_t memory_hash(uint64_t h, const uint8_t *at, size_t row, size_t stride, unsigned rows, const char *outside)
{
    const SceUID id = sceKernelFindMemBlockByAddr(at, 0);
    if (id < 0 || stride * (rows - 1u) + row > (size_t)(sBlocks[id - 1].base + sBlocks[id - 1].size - at)) {
        broken(outside);
        return h;
    }
    for (unsigned y = 0; y < rows; y++) h = hash(h, at + y * stride, row);
    return h;
}

/* What a texture gives its samples: its fields but the two addresses, the texels of each row, and the palette's entries. A linear texture's
 * rows start at multiples of 8 texels. */
static uint64_t texture_hash(const SceGxmTexture *t)
{
    SceGxmTexture fields = *t;
    fields.data_addr = fields.palette_addr = 0;
    const uint8_t *texels = (const uint8_t *)(uintptr_t)(t->data_addr << 2), *palette = (const uint8_t *)(uintptr_t)(t->palette_addr << 6);
    uint64_t h = surface_hash(hash(4, &fields, sizeof fields), texels);
    unsigned bits, entries = 0;
    switch ((unsigned)t->generic.format0 << 31 | (unsigned)t->generic2.base_format << 24) {
    case SCE_GXM_TEXTURE_BASE_FORMAT_P4: bits = 4, entries = 16; break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_P8: bits = 8, entries = 256; break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U1U5U5U5: bits = 16; break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8: bits = 32; break;
    default: broken("a texture format whose texels are not hashed"); return h;
    }
    const unsigned width = texture_width(t);
    const size_t row = (width * bits + 7u) / 8u;
    size_t stride = swizzled(t) ? row : ((width + 7u) & ~7u) * bits / 8u;
    if (strided(t)) stride = ((unsigned)t->linear_strided.stride << 5 | (unsigned)t->linear_strided.stride_low << 2 | t->linear_strided.stride_ext) * 4u + 4u;
    h = memory_hash(h, texels, row, stride, texture_height(t), "texels outside their memory block");
    if (entries != 0) h = memory_hash(h, palette, entries * 4u, 0, 1, "a palette outside its memory block");
    return h;
}

int sceGxmColorSurfaceInit(SceGxmColorSurface *s, SceGxmColorFormat f, SceGxmColorSurfaceType t, SceGxmColorSurfaceScaleMode m, SceGxmOutputRegisterSize r,
                           unsigned int w, unsigned int h, unsigned int stride, void *data)
{
    (void)f; (void)t; (void)m; (void)r; (void)stride;
    memset(s, 0, sizeof *s);
    s->pbeEmitWords[0] = w, s->pbeEmitWords[1] = h, s->pbeEmitWords[2] = (unsigned)(uintptr_t)data;
    const SceUID id = sceKernelFindMemBlockByAddr(data, 0);
    if (id > 0 && sBlocks[id - 1].surface == 0) sBlocks[id - 1].surface = ++sSurfaces;
    return 0;
}
int sceGxmDepthStencilSurfaceInit(SceGxmDepthStencilSurface *s, SceGxmDepthStencilFormat f, SceGxmDepthStencilSurfaceType t, unsigned int stride, void *d, void *st)
{
    (void)s; (void)f; (void)t; (void)stride; (void)d; (void)st;
    return 0;
}
void sceGxmDepthStencilSurfaceSetBackgroundDepth(SceGxmDepthStencilSurface *s, float d) { (void)s; (void)d; }
void sceGxmDepthStencilSurfaceSetBackgroundStencil(SceGxmDepthStencilSurface *s, unsigned char v) { (void)s; (void)v; }

/* ---- The context ---- */

enum { DEPTH_FUNC, DEPTH_WRITE, CULL, STENCIL_FUNC, STENCIL_REF, FRAGMENT_ENABLE, CLIP, VIEWPORT, FIXED };
static const char *const kFixedNames[FIXED] = {"the depth function", "the depth write", "the cull mode", "the stencil function", "the stencil reference",
                                               "the fragment program's switch", "the region clip", "the viewport"};
static struct {
    int scene, known[FIXED];
    uint32_t fixed[FIXED][6];
    uint64_t surface;
    const SceGxmVertexProgram *vp;
    const SceGxmFragmentProgram *fp;
    const uint8_t *stream[2];
    const float *palette;
    SceGxmTexture texture[2];
    int textured[2], reserved[2];
    float uniforms[2][64], lastUniforms[2][64];
    int lastReserved[2];
} sGxm;
static struct { SceGxmTexture texture; uint64_t hash; } sSampled[1024]; /* the scene's textures so far */
static unsigned sSampledCount;
static volatile unsigned int sNotifications[512];
static SceGxmDisplayQueueCallback *sDisplayed;

static void fixed(Count *call, int which, const uint32_t v[6])
{
    if (sGxm.known[which] && memcmp(sGxm.fixed[which], v, 24) == 0) call->repeats++;
    sGxm.known[which] = 1;
    memcpy(sGxm.fixed[which], v, 24);
}
#define FIXED_STATE(which, ...) do { CALL(); (void)c; fixed(call, which, (const uint32_t[6]){__VA_ARGS__}); } while (0)
void sceGxmSetFrontDepthFunc(SceGxmContext *c, SceGxmDepthFunc f) { FIXED_STATE(DEPTH_FUNC, f); }
void sceGxmSetFrontDepthWriteEnable(SceGxmContext *c, SceGxmDepthWriteMode m) { FIXED_STATE(DEPTH_WRITE, m); }
void sceGxmSetCullMode(SceGxmContext *c, SceGxmCullMode m) { FIXED_STATE(CULL, m); }
void sceGxmSetFrontStencilRef(SceGxmContext *c, unsigned int ref) { FIXED_STATE(STENCIL_REF, ref); }
void sceGxmSetFrontStencilFunc(SceGxmContext *c, SceGxmStencilFunc f, SceGxmStencilOp fail, SceGxmStencilOp zfail, SceGxmStencilOp pass, unsigned char compare, unsigned char write)
{
    FIXED_STATE(STENCIL_FUNC, f, fail, zfail, pass, compare, write);
}
void sceGxmSetFrontFragmentProgramEnable(SceGxmContext *c, SceGxmFragmentProgramMode m) { FIXED_STATE(FRAGMENT_ENABLE, m); }
void sceGxmSetRegionClip(SceGxmContext *c, SceGxmRegionClipMode m, unsigned int x0, unsigned int y0, unsigned int x1, unsigned int y1) { FIXED_STATE(CLIP, m, x0, y0, x1, y1); }
void sceGxmSetViewport(SceGxmContext *c, float xo, float xs, float yo, float ys, float zo, float zs)
{
    const float v[6] = {xo, xs, yo, ys, zo, zs};
    uint32_t bits[6];
    memcpy(bits, v, sizeof bits);
    FIXED_STATE(VIEWPORT, bits[0], bits[1], bits[2], bits[3], bits[4], bits[5]);
}
void sceGxmSetVertexProgram(SceGxmContext *c, const SceGxmVertexProgram *p)
{
    CALL();
    (void)c;
    call->repeats += sGxm.vp == p;
    sGxm.vp = p;
    sGxm.reserved[0] = 0;
}
void sceGxmSetFragmentProgram(SceGxmContext *c, const SceGxmFragmentProgram *p)
{
    CALL();
    (void)c;
    call->repeats += sGxm.fp == p;
    sGxm.fp = p;
    sGxm.reserved[1] = 0;
}
int sceGxmSetVertexStream(SceGxmContext *c, unsigned int k, const void *data) { CALL(); (void)c; call->repeats += sGxm.stream[k] == data; sGxm.stream[k] = data; return 0; }
int sceGxmSetVertexUniformBuffer(SceGxmContext *c, unsigned int k, const void *data) { CALL(); (void)c; (void)k; call->repeats += sGxm.palette == data; sGxm.palette = data; return 0; }
int sceGxmSetFragmentTexture(SceGxmContext *c, unsigned int unit, const SceGxmTexture *t)
{
    CALL();
    (void)c;
    call->repeats += sGxm.textured[unit] && memcmp(&sGxm.texture[unit], t, sizeof *t) == 0;
    sGxm.texture[unit] = *t;
    sGxm.textured[unit] = 1;
    return 0;
}
static int reserve(int stage, void **out)
{
    if (stage == 0 ? sGxm.vp == NULL : sGxm.fp == NULL) broken("a uniform buffer reserved with no program set");
    else if (stage == 0 ? !sGxm.vp->uniforms : !sGxm.fp->uniforms) broken("a uniform buffer reserved for a program with no uniforms");
    memset(sGxm.uniforms[stage], 0, sizeof sGxm.uniforms[stage]);
    sGxm.reserved[stage] = 1;
    *out = sGxm.uniforms[stage];
    return 0;
}
int sceGxmReserveVertexDefaultUniformBuffer(SceGxmContext *c, void **out) { CALL(); (void)c; return reserve(0, out); }
int sceGxmReserveFragmentDefaultUniformBuffer(SceGxmContext *c, void **out) { CALL(); (void)c; return reserve(1, out); }
int sceGxmSetUniformDataF(void *buffer, const SceGxmProgramParameter *p, unsigned int offset, unsigned int count, const float *data)
{
    CALL();
    if (p == NULL) {
        broken("a uniform set with no parameter");
        return -1;
    }
    memcpy((float *)buffer + p->index + offset, data, count * sizeof *data);
    return 0;
}

int sceGxmBeginScene(SceGxmContext *c, unsigned int flags, const SceGxmRenderTarget *rt, const SceGxmValidRegion *region, SceGxmSyncObject *vs, SceGxmSyncObject *fs,
                     const SceGxmColorSurface *colour, const SceGxmDepthStencilSurface *depth)
{
    CALL();
    (void)c; (void)flags; (void)rt; (void)region; (void)vs; (void)fs; (void)depth;
    if (sGxm.scene) broken("a scene begun within a scene");
    memset(&sGxm, 0, sizeof sGxm);
    sGxm.scene = 1;
    sGxm.surface = surface_hash(hash(3, colour->pbeEmitWords, 8), (const uint8_t *)(uintptr_t)colour->pbeEmitWords[2]);
    sSampledCount = 0;
    return 0;
}
static void paint_scene(void);
int sceGxmEndScene(SceGxmContext *c, const SceGxmNotification *v, const SceGxmNotification *f)
{
    CALL();
    (void)c;
    paint_scene();
    sGxm.scene = 0;
    if (v != NULL) *v->address = v->value;
    if (f != NULL) *f->address = f->value;
    return 0;
}

/* Each pixel's triangles, in order. An Im triangle reaches the pixel centres within REACH of it, more than the GPU's rounding moves an edge;
 * a mesh's, which a shader places, may reach every pixel, so it goes into a barrier that every later Im triangle carries. A scene is painted
 * when it ends, once: the replay and the bench draw the same one a hundred times. */
#define REACH 0.25f
typedef struct { uint64_t hash; float x[3], y[3]; int everywhere; } Triangle;
static Triangle *sScene;
static unsigned sSceneCount, sSceneRoom;
static struct { uint64_t scene, pixels; } sPainted[4096];
static unsigned sPaintedCount;

static void scene_triangle(uint64_t h, const unsigned corner[3])
{
    if (sSceneCount == sSceneRoom && (sScene = realloc(sScene, (sSceneRoom = sSceneRoom * 2 + 4096) * sizeof *sScene)) == NULL) abort();
    Triangle *t = &sScene[sSceneCount++];
    memset(t, 0, sizeof *t);
    t->hash = h;
    t->everywhere = sGxm.vp->uniforms;
    float viewport[4];
    memcpy(viewport, sGxm.fixed[VIEWPORT], sizeof viewport);
    for (int k = 0; k < 3 && !t->everywhere; k++) {
        const float *at = (const float *)(sGxm.stream[0] + corner[k] * sGxm.vp->stride[0]);
        t->everywhere = !(at[3] > 0.0f);
        t->x[k] = viewport[0] + viewport[1] * at[0] / at[3], t->y[k] = viewport[2] + viewport[3] * at[1] / at[3];
    }
}

static void paint(uint64_t pixels[544][960], const Triangle *t, uint64_t h)
{
    const float *x = t->x, *y = t->y;
    const float side = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]) < 0.0f ? -1.0f : 1.0f;
    float edge[3][3];
    for (int k = 0; k < 3; k++) {
        const int n = (k + 1) % 3;
        const float a = side * (y[k] - y[n]), b = side * (x[n] - x[k]);
        edge[k][0] = a, edge[k][1] = b, edge[k][2] = REACH * sqrtf(a * a + b * b) - a * x[k] - b * y[k];
    }
    const int left = (int)fmaxf(0.0f, ceilf(fminf(x[0], fminf(x[1], x[2])) - REACH - 0.5f)), right = (int)fminf(959.0f, floorf(fmaxf(x[0], fmaxf(x[1], x[2])) + REACH - 0.5f));
    const int top = (int)fmaxf(0.0f, ceilf(fminf(y[0], fminf(y[1], y[2])) - REACH - 0.5f)), bottom = (int)fminf(543.0f, floorf(fmaxf(y[0], fmaxf(y[1], y[2])) + REACH - 0.5f));
    for (int py = top; py <= bottom; py++)
        for (int px = left; px <= right; px++) {
            int in = 1;
            for (int k = 0; k < 3; k++) in &= edge[k][0] * ((float)px + 0.5f) + edge[k][1] * ((float)py + 0.5f) + edge[k][2] >= 0.0f;
            if (!in) continue;
            const uint64_t mixed = (pixels[py][px] ^ h) * 0x9e3779b97f4a7c15ull;
            pixels[py][px] = mixed ^ mixed >> 32;
        }
}

static void paint_scene(void)
{
    static uint64_t pixels[544][960];
    uint64_t scene = sGxm.surface;
    for (unsigned i = 0; i < sSceneCount; i++) scene = hash(scene, &sScene[i], sizeof sScene[i]);
    unsigned k = 0;
    while (k < sPaintedCount && sPainted[k].scene != scene) k++;
    if (k == sPaintedCount) {
        if (k == sizeof sPainted / sizeof *sPainted) abort();
        uint64_t barrier = sGxm.surface;
        memset(pixels, 0, sizeof pixels);
        for (unsigned i = 0; i < sSceneCount; i++) {
            if (sScene[i].everywhere) barrier = hash(barrier, &sScene[i].hash, sizeof sScene[i].hash);
            else paint(pixels, &sScene[i], sScene[i].hash ^ barrier);
        }
        sPainted[sPaintedCount].scene = scene;
        sPainted[sPaintedCount++].pixels = hash(barrier, pixels, sizeof pixels);
    }
    sPixels = hash(sPixels, &sPainted[k].pixels, sizeof sPainted[k].pixels);
    sSceneCount = 0;
}

static uint64_t sampled_hash(const SceGxmTexture *t)
{
    unsigned k = 0;
    while (k < sSampledCount && memcmp(&sSampled[k].texture, t, sizeof *t) != 0) k++;
    if (k < sSampledCount) return sSampled[k].hash;
    const uint64_t h = texture_hash(t);
    if (k < sizeof sSampled / sizeof *sSampled) sSampled[k].texture = *t, sSampled[k].hash = h, sSampledCount++;
    return h;
}

/* What the draw's pixels depend on besides its vertices. */
static uint64_t state_hash(int shaded)
{
    uint64_t h = sGxm.surface;
    for (int k = 0; k < FIXED; k++) {
        const uint32_t *stencil = sGxm.fixed[STENCIL_FUNC];
        const int always = stencil[0] == SCE_GXM_STENCIL_FUNC_ALWAYS;
        const int refUnread = always && stencil[2] != SCE_GXM_STENCIL_OP_REPLACE && stencil[3] != SCE_GXM_STENCIL_OP_REPLACE;
        if (k == STENCIL_REF && refUnread) continue;
        if (!sGxm.known[k] && k != FRAGMENT_ENABLE) broken(kFixedNames[k]);
        h = hash(h, sGxm.fixed[k], 24);
    }
    h = hash(h, &sGxm.vp->id, 8);
    if (sGxm.vp->uniforms) {
        if (!sGxm.reserved[0]) broken("no vertex uniforms for the program");
        h = hash(h, sGxm.uniforms[0], 60 * sizeof(float));
    }
    if (sGxm.vp->palette && sGxm.palette == NULL) broken("no palette");
    if (sGxm.vp->palette && !sGxm.vp->skinned) h = hash(h, sGxm.palette, 12 * sizeof(float));
    if (!shaded) return h;
    h = hash(h, &sGxm.fp->id, 8);
    if (sGxm.fp->uniforms) {
        if (!sGxm.reserved[1]) broken("no fragment uniforms for the program");
        h = hash(h, sGxm.uniforms[1], 6 * sizeof(float));
    }
    for (int unit = 0; unit < 2; unit++) {
        if (!sGxm.fp->texture[unit]) continue;
        if (!sGxm.textured[unit]) { broken("no texture"); continue; }
        const uint64_t texture = sampled_hash(&sGxm.texture[unit]);
        h = hash(h, &texture, sizeof texture);
    }
    return h;
}

static uint64_t vertex_hash(uint64_t h, unsigned index, int shaded)
{
    if (!sGxm.vp->palette && !shaded) return hash(h, sGxm.stream[0] + index * sGxm.vp->stride[0], 16); /* the position: a mark writes no more (stencil_cells) */
    for (unsigned k = 0; k < sGxm.vp->streams; k++) h = hash(h, sGxm.stream[k] + index * sGxm.vp->stride[k], sGxm.vp->stride[k]);
    if (!sGxm.vp->skinned) return h;
    const uint8_t *bones = sGxm.stream[0] + index * sGxm.vp->stride[0] + 36;
    float weights[4];
    memcpy(weights, bones + 4, sizeof weights);
    for (int b = 0; b < 4; b++)
        if (weights[b] != 0.0f) h = hash(h, sGxm.palette + bones[b] * 12, 12 * sizeof(float));
    return h;
}

int sceGxmDraw(SceGxmContext *c, SceGxmPrimitiveType primitive, SceGxmIndexFormat format, const void *indices, unsigned int count)
{
    CALL();
    (void)c; (void)format;
    if (!sGxm.scene) broken("a draw outside a scene");
    if (sGxm.vp == NULL || sGxm.fp == NULL) { broken("a draw with no program"); return -1; }
    for (unsigned k = 0; k < sGxm.vp->streams; k++)
        if (sGxm.stream[k] == NULL) { broken("a draw with no vertex stream"); return -1; }
    static int all = -1;
    if (all < 0) all = getenv("GXM_HOST_ALL") != NULL;
    if (sFrames % FRAME_EVERY != 0 && !all) return 0;
    const int shaded = sGxm.fixed[FRAGMENT_ENABLE][0] != SCE_GXM_FRAGMENT_PROGRAM_DISABLED;
    const uint64_t state = state_hash(shaded);
    const uint16_t *index = indices;
    const int list = primitive == SCE_GXM_PRIMITIVE_TRIANGLES, fan = primitive == SCE_GXM_PRIMITIVE_TRIANGLE_FAN;
    if (!list && !fan && primitive != SCE_GXM_PRIMITIVE_TRIANGLE_STRIP) broken("a primitive that is not triangles");
    for (unsigned t = 0; list ? t * 3u + 2u < count : t + 2u < count; t++) {
        /* a strip's odd triangle has its first two corners the other way round */
        const unsigned first = list ? t * 3u : t, odd = !list && !fan && (t & 1u);
        const unsigned corner[3] = {fan ? index[0] : index[first + odd], index[first + 1u - odd], index[first + 2u]};
        if (corner[0] == corner[1] || corner[1] == corner[2] || corner[0] == corner[2]) continue;
        uint64_t h = state;
        for (int k = 0; k < 3; k++) h = vertex_hash(h, corner[k], shaded);
        sTrace = hash(sTrace, &h, sizeof h);
        scene_triangle(h, corner);
        sTriangles++;
        if (sTraceFile != NULL) fwrite(&h, sizeof h, 1, sTraceFile);
    }
    return 0;
}

int sceGxmInitialize(const SceGxmInitializeParams *p)
{
    sDisplayed = p->displayQueueCallback;
    if (getenv("GXM_HOST_TRACE") != NULL) sTraceFile = fopen(getenv("GXM_HOST_TRACE"), "wb");
    return 0;
}
int sceGxmMapMemory(void *base, SceSize size, SceGxmMemoryAttribFlags a) { (void)base; (void)size; (void)a; return 0; }
int sceGxmUnmapMemory(void *base) { (void)base; return 0; }
int sceGxmMapVertexUsseMemory(void *base, SceSize size, unsigned int *offset) { (void)base; (void)size; *offset = 0; return 0; }
int sceGxmMapFragmentUsseMemory(void *base, SceSize size, unsigned int *offset) { (void)base; (void)size; *offset = 0; return 0; }
int sceGxmCreateContext(const SceGxmContextParams *p, SceGxmContext **c) { (void)p; *c = (SceGxmContext *)1; return 0; }
int sceGxmCreateRenderTarget(const SceGxmRenderTargetParams *p, SceGxmRenderTarget **rt) { (void)p; *rt = (SceGxmRenderTarget *)1; return 0; }
int sceGxmSyncObjectCreate(SceGxmSyncObject **s) { *s = (SceGxmSyncObject *)1; return 0; }
volatile unsigned int *sceGxmGetNotificationRegion(void) { return sNotifications; }
int sceGxmNotificationWait(const SceGxmNotification *n) { (void)n; return 0; }
void sceGxmFinish(SceGxmContext *c) { (void)c; }
int sceGxmDisplayQueueFinish(void) { return 0; }
int sceGxmDisplayQueueAddEntry(SceGxmSyncObject *from, SceGxmSyncObject *to, const void *data)
{
    CALL();
    (void)from; (void)to;
    sDisplayed(data);
    memcpy(sFrameCounts, sCounts, sizeof sCounts);
    for (unsigned k = 0; k < sKinds; k++) sCounts[k].calls = sCounts[k].repeats = 0;
    sFrames++;
    return 0;
}
