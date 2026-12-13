/* Bounded GPU frames in flight (a ring of fences) and glFinish: p4gl_fence.h says why. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "p4gl_fence.h"
#include "p4gl_gl.h"
#include "p4gl_trace.h"
#include "p4gl_win.h"

typedef struct P4GlSyncObject *P4GlSync;
#define P4GL_SYNC_GPU_COMMANDS_COMPLETE 0x9117
#define P4GL_SYNC_FLUSH_COMMANDS_BIT 0x00000001
#define P4GL_ALREADY_SIGNALED 0x911A
#define P4GL_TIMEOUT_EXPIRED 0x911B
#define P4GL_CONDITION_SATISFIED 0x911C
#define P4GL_WAIT_FAILED 0x911D
#define FENCE_MAX_DEPTH 4
/* a GPU that has not finished one frame in this long is hung or gone: the ring gives up rather than stall the game behind it */
#define FENCE_GIVE_UP_MS 10000u

static struct {
    void (P4GL_APIENTRY *finish)(void);
    P4GlSync (P4GL_APIENTRY *fenceSync)(GLenum condition, GLbitfield flags);
    GLenum (P4GL_APIENTRY *clientWait)(P4GlSync sync, GLbitfield flags, uint64_t timeoutNs);
    void (P4GL_APIENTRY *deleteSync)(P4GlSync sync);
    int want;                        /* the depth the last p4gl_fence_set_depth asked for (any thread) */
    int depth;                       /* frames the GPU may hold, 0 = off; the owning thread's copy of `want` */
    int broken;                      /* the sync calls are missing or failed: the ring stays off for this context */
    P4GlSync ring[FENCE_MAX_DEPTH];  /* the fences of the last `depth` frames, ring[frames % depth] the oldest */
    unsigned frames;                 /* frames fenced since the last bind */
    unsigned long long totalFrames, waits, stalls; /* waits = fences waited for (after the first `depth` frames), stalls = those the GPU had not passed yet when asked */
    uint64_t waitNs, maxWaitNs;
} F;

void p4gl_fence_bind(void)
{
    p4gl_fence_reset();
    F.finish = (void (P4GL_APIENTRY *)(void))p4gl_win_proc("glFinish");
    F.fenceSync = (P4GlSync (P4GL_APIENTRY *)(GLenum, GLbitfield))p4gl_win_proc("glFenceSync");
    F.clientWait = (GLenum (P4GL_APIENTRY *)(P4GlSync, GLbitfield, uint64_t))p4gl_win_proc("glClientWaitSync");
    F.deleteSync = (void (P4GL_APIENTRY *)(P4GlSync))p4gl_win_proc("glDeleteSync");
    F.broken = F.fenceSync == NULL || F.clientWait == NULL || F.deleteSync == NULL;
}

void p4gl_fence_set_depth(int frames)
{
    if (frames < 0) frames = 0;
    if (frames > FENCE_MAX_DEPTH) frames = FENCE_MAX_DEPTH;
    __atomic_store_n(&F.want, frames, __ATOMIC_RELAXED); /* taken over by the thread that owns the context, at its next frame end */
}

int p4gl_fence_depth(void)
{
    return __atomic_load_n(&F.want, __ATOMIC_RELAXED);
}

void p4gl_fence_reset(void)
{
    memset(F.ring, 0, sizeof F.ring);
    F.frames = 0;
    F.broken = 0;
}

void p4gl_fence_finish(void)
{
    if (F.finish != NULL) P4GL_SYNC(P4GL_FINISH, F.finish());
}

/* 1 when the GPU got past the fence. *stalled is set when it had not yet when asked (a poll with no timeout first: the common answer costs one call, and the count is this
 * process's own measure of its GPU queue, whatever the system-wide kernel counters say, p4gl_fence.h). */
static int waitFor(P4GlSync sync, int *stalled)
{
    unsigned waitedMs = 0;
    GLenum r = P4GL_SYNC(P4GL_WAIT, F.clientWait(sync, P4GL_SYNC_FLUSH_COMMANDS_BIT, 0));

    *stalled = 0;
    if (r == P4GL_ALREADY_SIGNALED || r == P4GL_CONDITION_SATISFIED) return 1;
    if (r != P4GL_TIMEOUT_EXPIRED) return 0; /* P4GL_WAIT_FAILED */
    *stalled = 1;
    for (;;) {
        r = P4GL_SYNC(P4GL_WAIT, F.clientWait(sync, P4GL_SYNC_FLUSH_COMMANDS_BIT, 100ull * 1000000ull));
        if (r == P4GL_ALREADY_SIGNALED || r == P4GL_CONDITION_SATISFIED) return 1;
        if (r != P4GL_TIMEOUT_EXPIRED) return 0;
        waitedMs += 100;
        if (waitedMs >= FENCE_GIVE_UP_MS) return 0;
    }
}

void p4gl_fence_frame_end(void)
{
    P4GlSync fresh, oldest;
    unsigned slot;

    if (F.want != F.depth) {
        /* the ring is indexed by the depth: start it over, deleting the fences left in it (this thread owns the context) */
        for (int i = 0; i < FENCE_MAX_DEPTH; i++) {
            if (F.ring[i] != NULL && !F.broken) P4GL_SYNC(P4GL_DELETE_SYNC, F.deleteSync(F.ring[i]));
            F.ring[i] = NULL;
        }
        F.frames = 0;
        F.depth = F.want;
    }
    if (F.depth <= 0 || F.broken) return;
    slot = F.frames % (unsigned)F.depth;
    fresh = P4GL_SYNC(P4GL_FENCE, F.fenceSync(P4GL_SYNC_GPU_COMMANDS_COMPLETE, 0));
    if (fresh == NULL) {
        F.broken = 1;
        fprintf(stderr, "p4gl: glFenceSync failed: the GPU frames in flight are not bounded\n");
        return;
    }
    oldest = F.ring[slot];
    F.ring[slot] = fresh;
    F.frames++;
    F.totalFrames++;
    if (oldest != NULL) {
        const uint64_t t0 = SDL_GetTicksNS();
        int stalled;

        if (!waitFor(oldest, &stalled)) {
            F.broken = 1;
            fprintf(stderr, "p4gl: the GPU did not finish a frame within %u s (or the wait failed): the frames in flight are no longer bounded\n", FENCE_GIVE_UP_MS / 1000u);
        }
        P4GL_SYNC(P4GL_DELETE_SYNC, F.deleteSync(oldest));
        {
            const uint64_t ns = SDL_GetTicksNS() - t0;

            F.waitNs += ns;
            F.waits++;
            if (stalled) {
                F.stalls++;
                if (ns > F.maxWaitNs) F.maxWaitNs = ns;
            }
        }
    }
}

void p4gl_fence_report(void)
{
    if (F.totalFrames == 0) return;
    fprintf(stderr,
            "p4gl: GPU frames in flight bounded to %d: %llu frames fenced, the CPU waited %.1f ms for the GPU in all (%.3f ms a frame); the GPU still held the frame %d back at %llu of them, "
            "the longest wait %.1f ms (this process's own queue: with 0 it never was more than %d frames deep, whatever the system-wide Via5 count is)\n",
            F.depth, F.totalFrames, (double)F.waitNs * 1e-6, (double)F.waitNs * 1e-6 / (double)F.totalFrames, F.depth, F.stalls, (double)F.maxWaitNs * 1e-6, F.depth);
}
