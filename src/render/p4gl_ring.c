/* The persistent mapped streaming ring of the per-draw uploads: p4gl_ring.h says why and how. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "p4gl_gl.h"
#include "p4gl_ring.h"
#include "p4gl_rt.h"
#include "p4gl_trace.h"
#include "p4gl_win.h"

#define GL_COPY_WRITE_BUFFER_ 0x8F37u
#define GL_MAP_WRITE_BIT_ 0x0002u
#define GL_MAP_UNSYNCHRONIZED_BIT_ 0x0020u
#define GL_MAP_PERSISTENT_BIT_ 0x0040u /* GL_MAP_PERSISTENT_BIT_EXT, the same value in GL 4.4 */
#define GL_MAP_COHERENT_BIT_ 0x0080u   /* GL_MAP_COHERENT_BIT_EXT */
#define GL_EXTENSIONS_ 0x1F03u
#define GL_NUM_EXTENSIONS_ 0x821Du
#define GL_MAJOR_VERSION_ 0x821Bu
#define GL_MINOR_VERSION_ 0x821Cu
#define P4GL_SYNC_GPU_COMMANDS_COMPLETE_ 0x9117u
#define P4GL_SYNC_FLUSH_COMMANDS_BIT_ 0x00000001u
#define P4GL_ALREADY_SIGNALED_ 0x911Au
#define P4GL_TIMEOUT_EXPIRED_ 0x911Bu
#define P4GL_CONDITION_SATISFIED_ 0x911Cu
#define RING_FENCES 512
/* a GPU that has not finished a frame in this long is hung or gone: the ring stops waiting and writes on (the frames in flight are then not protected) */
#define RING_GIVE_UP_MS 10000u

typedef struct P4GlRingSync *RingSync;

/* ---- game thread: the allocation ---- */
static struct {
    int state;       /* 0 = not tried, 1 = working, -1 = off for this context */
    GLuint name;
    size_t cap;
    uint64_t pos;    /* virtual bytes allocated so far: it only grows; the real offset is pos % cap */
    uint64_t frameStart; /* `pos` at the end of the last presented frame (the bytes since belong to a frame the GPU may still read) */
    unsigned long long puts, bytes, fallbacks, frames, tooBig, frameFull;
    uint64_t maxFrame, biggest; /* the most bytes one frame put, the largest single upload */
} G;

/* ---- the context thread: the mapping and the fences ---- */
static struct {
    uint8_t *map;
    size_t cap;
    GLuint name;
    void (P4GL_APIENTRY *bindBuffer)(GLenum, GLuint);
    void (P4GL_APIENTRY *bufferStorage)(GLenum, GLsizeiptr, const void *, GLbitfield);
    void *(P4GL_APIENTRY *mapBufferRange)(GLenum, ptrdiff_t, GLsizeiptr, GLbitfield);
    RingSync (P4GL_APIENTRY *fenceSync)(GLenum, GLbitfield);
    GLenum (P4GL_APIENTRY *clientWait)(RingSync, GLbitfield, uint64_t);
    void (P4GL_APIENTRY *deleteSync)(RingSync);
    GLenum (P4GL_APIENTRY *getError)(void);
    struct { uint64_t start, end; RingSync sync; } q[RING_FENCES]; /* the frames still to be waited for, oldest first: the virtual positions their bytes span */
    unsigned head, count;
    uint64_t high;   /* the highest virtual position written so far */
    uint64_t lastEnd; /* where the newest fenced frame ended (the next one starts there) */
    int broken;
    unsigned long long waits;
    uint64_t waitNs;
} E;

static int env_flag(const char *name, int dflt)
{
    const char *v = getenv(name);

    return v == NULL || *v == '\0' ? dflt : *v != '0';
}

/* The context has buffer storage with the persistent and coherent mapping: OpenGL 4.4, or ES with EXT_buffer_storage (Mesa, NVIDIA, Adreno, Mali all list it). */
static int ring_supported(void)
{
    GLint n = 0, major = 0, minor = 0, i;
    int found = 0;

    if (p4gl_glGetIntegerv == NULL || p4gl_glGetStringi == NULL) {
        return 0;
    }
    p4gl_glGetIntegerv(GL_NUM_EXTENSIONS_, &n);
    for (i = 0; i < n && !found; i++) {
        const char *e = (const char *)p4gl_glGetStringi(GL_EXTENSIONS_, (GLuint)i);

        found = e != NULL && (strcmp(e, "GL_EXT_buffer_storage") == 0 || strcmp(e, "GL_ARB_buffer_storage") == 0);
    }
    if (!found) {
        p4gl_glGetIntegerv(GL_MAJOR_VERSION_, &major);
        p4gl_glGetIntegerv(GL_MINOR_VERSION_, &minor);
        found = major > 4 || (major == 4 && minor >= 4); /* the desktop 4.4 core has it with no extension to list (the context here is ES: this line is for a desktop context) */
    }
    return found;
}

int p4gl_ring_usable(void)
{
    if (G.state != 0) {
        return G.state > 0;
    }
    G.state = -1;
    if (!env_flag("P4PC_STREAM_RING", 1)) {
        return 0;
    }
    if (!ring_supported()) {
        fprintf(stderr, "p4gl: streaming ring: no buffer storage (GL_EXT_buffer_storage / GL 4.4) in this context: the uploads use glBufferData\n");
        return 0;
    }
    {
        const char *mb = getenv("P4PC_STREAM_RING_MB");
        const long m = mb != NULL ? strtol(mb, NULL, 10) : 16;

        G.cap = (size_t)(m >= 1 && m <= 256 ? m : 16) << 20;
    }
    p4gl_glGenBuffers(1, &G.name);
    if (G.name == 0 || !p4gl_rt_ring_init(G.name, G.cap)) {
        fprintf(stderr, "p4gl: streaming ring: the %zu MB persistent mapping was refused: the uploads use glBufferData\n", G.cap >> 20);
        return 0;
    }
    G.pos = G.frameStart = 0;
    G.state = 1;
    fprintf(stderr, "p4gl: streaming ring: %zu MB persistent mapped buffer (buffer %u)\n", G.cap >> 20, G.name);
    return 1;
}

GLuint p4gl_ring_buffer(void)
{
    return G.name;
}

size_t p4gl_ring_put_aligned(const void *data, size_t size, size_t align)
{
    uint64_t pos;

    if (G.state <= 0 || size == 0) {
        return P4GL_RING_NONE;
    }
    if (size > G.cap / 4u) {
        G.fallbacks++;
        G.tooBig++;
        return P4GL_RING_NONE;
    }
    /* the REAL offset is what has to be aligned (a draw reads vertex `offset / stride`; a uniform range wants 256), and the ring's size is not a multiple of every stride */
    pos = G.pos + (align - (uint64_t)(G.pos % G.cap) % align) % align;
    if (pos % G.cap + size > G.cap) {
        pos = (pos / G.cap + 1u) * G.cap; /* an upload is contiguous: start it at the beginning of the next lap (real offset 0: aligned to anything) */
    }
    if (pos + size - G.frameStart > G.cap) {
        G.fallbacks++; /* this frame has used the whole ring: its first bytes may still be read by the GPU */
        G.frameFull++;
        return P4GL_RING_NONE;
    }
    p4gl_rt_ring_put(pos, data, size);
    G.pos = pos + size;
    G.puts++;
    G.bytes += size;
    if (size > G.biggest) G.biggest = size;
    if (G.pos - G.frameStart > G.maxFrame) G.maxFrame = G.pos - G.frameStart;
    return (size_t)(pos % G.cap);
}

size_t p4gl_ring_put(const void *data, size_t size)
{
    return p4gl_ring_put_aligned(data, size, 16u);
}

unsigned long long p4gl_ring_generation(void)
{
    return G.frames;
}

void p4gl_ring_note_frame(void)
{
    G.frameStart = G.pos;
    G.frames++;
}

void p4gl_ring_reset(void)
{
    /* the buffer, the mapping and the fences died with the old context; the next use makes them again */
    memset(&E, 0, sizeof E);
    G.state = 0;
    G.name = 0;
    G.pos = G.frameStart = 0;
}

void p4gl_ring_report(void)
{
    if (G.puts == 0 && G.fallbacks == 0) {
        return;
    }
    fprintf(stderr,
            "p4gl: streaming ring: %llu uploads (%.1f MB) in %llu frames (at most %.2f MB in a frame, the largest upload %.2f MB); %llu did not fit and went through glBufferData (%llu larger than a fourth of the ring, %llu with the frame's share used up); the context thread waited %llu times, %.1f ms in all\n",
            G.puts, (double)G.bytes / 1048576.0, G.frames, (double)G.maxFrame / 1048576.0, (double)G.biggest / 1048576.0, G.fallbacks, G.tooBig, G.frameFull, E.waits,
            (double)E.waitNs * 1e-6);
}

/* ---- the thread that owns the context ---- */

int p4gl_ring_exec_init(GLuint name, size_t capacity)
{
    GLenum err;
    void *m;

    memset(&E, 0, sizeof E);
    E.bindBuffer = (void (P4GL_APIENTRY *)(GLenum, GLuint))p4gl_win_proc("glBindBuffer");
    E.bufferStorage = (void (P4GL_APIENTRY *)(GLenum, GLsizeiptr, const void *, GLbitfield))p4gl_win_proc("glBufferStorageEXT");
    if (E.bufferStorage == NULL) {
        E.bufferStorage = (void (P4GL_APIENTRY *)(GLenum, GLsizeiptr, const void *, GLbitfield))p4gl_win_proc("glBufferStorage");
    }
    E.mapBufferRange = (void *(P4GL_APIENTRY *)(GLenum, ptrdiff_t, GLsizeiptr, GLbitfield))p4gl_win_proc("glMapBufferRange");
    E.fenceSync = (RingSync (P4GL_APIENTRY *)(GLenum, GLbitfield))p4gl_win_proc("glFenceSync");
    E.clientWait = (GLenum (P4GL_APIENTRY *)(RingSync, GLbitfield, uint64_t))p4gl_win_proc("glClientWaitSync");
    E.deleteSync = (void (P4GL_APIENTRY *)(RingSync))p4gl_win_proc("glDeleteSync");
    E.getError = (GLenum (P4GL_APIENTRY *)(void))p4gl_win_proc("glGetError");
    if (E.bindBuffer == NULL || E.bufferStorage == NULL || E.mapBufferRange == NULL || E.fenceSync == NULL || E.clientWait == NULL || E.deleteSync == NULL || E.getError == NULL) {
        return 0;
    }
    (void)E.getError(); /* anything left over is not ours */
    E.bindBuffer(GL_COPY_WRITE_BUFFER_, name);
    E.bufferStorage(GL_COPY_WRITE_BUFFER_, (GLsizeiptr)capacity, NULL, GL_MAP_WRITE_BIT_ | GL_MAP_PERSISTENT_BIT_ | GL_MAP_COHERENT_BIT_);
    err = E.getError();
    if (err != 0) {
        E.bindBuffer(GL_COPY_WRITE_BUFFER_, 0);
        return 0;
    }
    m = E.mapBufferRange(GL_COPY_WRITE_BUFFER_, 0, (GLsizeiptr)capacity, GL_MAP_WRITE_BIT_ | GL_MAP_PERSISTENT_BIT_ | GL_MAP_COHERENT_BIT_ | GL_MAP_UNSYNCHRONIZED_BIT_);
    err = E.getError();
    E.bindBuffer(GL_COPY_WRITE_BUFFER_, 0);
    if (m == NULL || err != 0) {
        return 0;
    }
    E.map = (uint8_t *)m;
    E.cap = capacity;
    E.name = name;
    return 1;
}

/* Waits for the oldest frame's fence. 0 when the GPU did not finish it in RING_GIVE_UP_MS (the ring then stops protecting anything). */
static int ring_wait_oldest(void)
{
    const uint64_t t0 = SDL_GetTicksNS();
    unsigned waitedMs = 0;
    RingSync s = E.q[E.head].sync;
    int ok = 0;

    for (;;) {
        const GLenum r = P4GL_SYNC(P4GL_WAIT, E.clientWait(s, P4GL_SYNC_FLUSH_COMMANDS_BIT_, 100ull * 1000000ull));

        if (r == P4GL_ALREADY_SIGNALED_ || r == P4GL_CONDITION_SATISFIED_) {
            ok = 1;
            break;
        }
        if (r != P4GL_TIMEOUT_EXPIRED_) {
            break;
        }
        waitedMs += 100;
        if (waitedMs >= RING_GIVE_UP_MS) {
            break;
        }
    }
    P4GL_SYNC(P4GL_DELETE_SYNC, E.deleteSync(s));
    E.head = (E.head + 1u) % RING_FENCES;
    E.count--;
    E.waits++;
    E.waitNs += SDL_GetTicksNS() - t0;
    return ok;
}

void p4gl_ring_exec_put(uint64_t virtualPos, const void *data, size_t size)
{
    if (E.map == NULL) {
        return;
    }
    /* this write covers the bytes `cap` before it, [virtualPos - cap, virtualPos + size - cap): every frame that starts before the end of that range has to be done with them */
    while (E.count > 0 && E.q[E.head].start + E.cap < virtualPos + size) {
        if (!ring_wait_oldest() && !E.broken) {
            E.broken = 1;
            fprintf(stderr, "p4gl: streaming ring: the GPU did not finish a frame within %u s (or the wait failed): the ring no longer protects frames in flight\n", RING_GIVE_UP_MS / 1000u);
        }
    }
    memcpy(E.map + (size_t)(virtualPos % E.cap), data, size);
    if (virtualPos + size > E.high) {
        E.high = virtualPos + size;
    }
}

void p4gl_ring_exec_frame_end(void)
{
    RingSync s;
    unsigned tail;

    if (E.map == NULL || E.broken) {
        return;
    }
    /* drop the fences of frames the GPU has finished (it usually has, many frames ago) without waiting */
    while (E.count > 0) {
        const GLenum r = P4GL_SYNC(P4GL_WAIT, E.clientWait(E.q[E.head].sync, 0, 0));

        if (r != P4GL_ALREADY_SIGNALED_ && r != P4GL_CONDITION_SATISFIED_) {
            break;
        }
        P4GL_SYNC(P4GL_DELETE_SYNC, E.deleteSync(E.q[E.head].sync));
        E.head = (E.head + 1u) % RING_FENCES;
        E.count--;
    }
    if (E.count == RING_FENCES) {
        ring_wait_oldest();
    }
    s = P4GL_SYNC(P4GL_FENCE, E.fenceSync(P4GL_SYNC_GPU_COMMANDS_COMPLETE_, 0));
    if (s == NULL) {
        E.broken = 1;
        fprintf(stderr, "p4gl: streaming ring: glFenceSync failed: the ring no longer protects frames in flight\n");
        return;
    }
    tail = (E.head + E.count) % RING_FENCES;
    E.q[tail].start = E.lastEnd;
    E.q[tail].end = E.high;
    E.lastEnd = E.high;
    E.q[tail].sync = s;
    E.count++;
}
