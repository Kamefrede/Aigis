/* See io_worker.h. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* As in src/render/p4gl_rt.c: with NULL SDL creates the thread itself on Windows (the CRT guard reads _beginthreadex as a callback of the wrong shape). */
#define SDL_BeginThreadFunction NULL
#define SDL_EndThreadFunction NULL
#include <SDL3/SDL.h>

#include "io_worker.h"
#include "p4pc/os.h"
#include "p4pc/platform.h"
#include "p4pc/profile_trace.h"

struct P4IoJob {
    FILE *fp;
    long long offset;
    size_t n;
    uint8_t *data;
    int result;
    int done; /* guarded by the mutex */
    struct P4IoJob *next;
};

static SDL_Mutex *sMutex;
static SDL_Condition *sCond;
static SDL_Thread *sThread;
static P4IoJob *sHead, *sTail;
static int sState; /* 0: not started, 1: running, -1: cannot start */
static int sEnabled = -1;
static unsigned long long sQueued, sReady, sWaitNs;

static __attribute__((noinline)) int SDLCALL io_main(void *unused)
{
    uint64_t trace_start;

    (void)unused;
    SDL_LockMutex(sMutex);
    for (;;) {
        P4IoJob *job = sHead;

        if (job == NULL) {
            SDL_WaitCondition(sCond, sMutex);
            continue;
        }
        sHead = job->next;
        if (sHead == NULL) {
            sTail = NULL;
        }
        SDL_UnlockMutex(sMutex);
        trace_start = p4pc_prof_span_begin();
        job->result = p4_os_pread(job->fp, job->data, job->n, job->offset) == 0 ? 0 : -1;
        p4pc_prof_span_end(trace_start, "io.worker.read", job->n, job->result, (uint64_t)job->offset, "disc");
        SDL_LockMutex(sMutex);
        job->done = 1;
        SDL_BroadcastCondition(sCond);
    }
    return 0;
}

static __attribute__((noinline)) int start(void)
{
    if (sState != 0) {
        return sState > 0;
    }
    sMutex = SDL_CreateMutex();
    sCond = SDL_CreateCondition();
    sThread = sMutex != NULL && sCond != NULL ? SDL_CreateThread(io_main, "p4 disc io", NULL) : NULL;
    if (sThread == NULL) {
        sState = -1;
        return 0;
    }
    SDL_DetachThread(sThread); /* it sleeps on the condition for the life of the process */
    sState = 1;
    return 1;
}

__attribute__((noinline)) int p4_io_available(FILE *fp)
{
    if (sEnabled < 0) {
        const char *e = SDL_getenv("P4PC_IO_WORKER");

        sEnabled = !(e != NULL && e[0] == '0');
    }
    return sEnabled && fp != NULL && p4_os_pread(fp, NULL, 0, 0) == 0;
}

__attribute__((noinline)) P4IoJob *p4_io_submit(FILE *fp, long long offset, size_t n)
{
    P4IoJob *job;

    if (n == 0 || !start()) {
        return NULL;
    }
    job = calloc(1, sizeof *job);
    if (job == NULL) {
        return NULL;
    }
    job->data = malloc(n);
    if (job->data == NULL) {
        free(job);
        return NULL;
    }
    job->fp = fp;
    job->offset = offset;
    job->n = n;
    SDL_LockMutex(sMutex);
    if (sTail != NULL) {
        sTail->next = job;
    } else {
        sHead = job;
    }
    sTail = job;
    sQueued++;
    SDL_SignalCondition(sCond);
    SDL_UnlockMutex(sMutex);
    return job;
}

__attribute__((noinline)) unsigned p4_io_look_again(const P4IoJob *job)
{
    int done;

    if (!p4pc_host_paced()) {
        return 0;
    }
    SDL_LockMutex(sMutex);
    done = job->done;
    SDL_UnlockMutex(sMutex);
    return done ? 0 : 1000;
}

static __attribute__((noinline)) int wait_job(P4IoJob *job, int count)
{
    SDL_LockMutex(sMutex);
    if (job->done) {
        sReady += count;
    } else {
        const Uint64 t0 = SDL_GetTicksNS();

        while (!job->done) {
            SDL_WaitCondition(sCond, sMutex);
        }
        sWaitNs += count ? SDL_GetTicksNS() - t0 : 0;
    }
    SDL_UnlockMutex(sMutex);
    return job->result;
}

__attribute__((noinline)) int p4_io_finish(P4IoJob *job, void *dst)
{
    const int result = wait_job(job, 1);

    if (result == 0) {
        memcpy(dst, job->data, job->n);
    }
    free(job->data);
    free(job);
    return result;
}

__attribute__((noinline)) void p4_io_free(P4IoJob *job)
{
    if (job == NULL) {
        return;
    }
    (void)wait_job(job, 0);
    free(job->data);
    free(job);
}

__attribute__((noinline)) void p4_io_counters(unsigned long long *queued, unsigned long long *ready, unsigned long long *waitNs)
{
    *queued = sQueued;
    *ready = sReady;
    *waitNs = sWaitNs;
}
