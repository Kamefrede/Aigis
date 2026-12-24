/* The render thread (design-ingame-driver.md section 3): the game thread records each flip's packet stream straight into one of two
 * slots and hands it over at present; the render thread walks it through gxm.c and presents it. The game thread waits, at its flip's
 * first record, only while the render thread is still on the flip two before (a third buffer, the recorder's own, let it wait only at
 * present, at the cost of a multi-MB copy per flip). GXM is touched on the render thread only. */
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../platform/diag/p4diag.h"
#include "../../platform/vita/diag_vita.h"
#include "../../platform/vita/message_vita.h"
#include "../../platform/vita/pmu_diag_vita.h"
#include "gxm.h"

typedef struct {
    P4PktBuffer stream;
    size_t size;
    int picture;   /* the movie picture the flip draws (p3gxm_movie_latest at submit) */
    uint32_t flip; /* the game's flip number at submit */
    int64_t step;  /* p3gxm_live_step */
} Slot;

static Slot sSlot[2];
extern uint32_t p4pc_flip_count(void);
extern int p4pc_vsync_step(uint32_t *step);
extern unsigned p4pc_kt_host_per_mille;
static int sFollow; /* the screen follows the game's steps; P3VITA_PACE=0 shows each frame as soon as it is ready, on a 60 Hz clock */
static unsigned sWrite;
static int sWaits; /* P3VITA_DIAG=waits */
static int sHeld; /* the game thread records into slot sWrite */
static SceUID sFree = -1, sFull = -1, sThread = -1;
static volatile int sQuit;
static char sShotPath[256];
static volatile int sShotAsked, sShotDone;
static uint32_t sShotFlip; /* the flip the shot was asked on: the shot is that flip, as Linux captures the next present */

static void no_compiler(void)
{
    p3vita_message("The shader compiler libshacccg.suprx is missing or can't be loaded. The game needs it to prepare its graphics on the first start.\n\n"
                   "The file goes here:\nur0:data/libshacccg.suprx\n\nThe homebrew ShaRKBR33D installs it.");
    sceKernelExitProcess(1);
}

static void compiling(void)
{
    p3vita_notice("Preparing the graphics.\n\nThis takes about half a minute, on the first start and after an update.");
}

static void failed(const char *what, int code)
{
    char text[256];
    snprintf(text, sizeof text, "The graphics can't go on: %s, error 0x%08x.\n\nThe game has to close. The file orpheus.log has more about it:\n"
                                "ux0:data/Orpheus/Persona3FES", what, (unsigned)code);
    p3vita_message(text);
}

static int render_thread(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    unsigned read = 0;
    p3gxm_no_compiler = no_compiler;
    p3gxm_compiling = compiling;
    p3gxm_failed = failed;
    p3gxm_shader_dir = "ux0:data/Orpheus/Persona3FES/shaders";
    p3gxm_live_open(p3vita_diag("gpu"), p3vita_diag("gpuslow"), p3vita_diag("waits"));
    for (;;) {
        sceKernelWaitSema(sFull, 1, NULL);
        if (__atomic_load_n(&sQuit, __ATOMIC_ACQUIRE)) {
            p3gxm_live_close();
            return 0;
        }
        /* The pmu counts the render thread between these points, so its idle wait for the game thread stays out of the span. */
        p3vita_pmu_mark_render();
        p3gxm_movie_use(sSlot[read].picture, sSlot[read].flip);
        p3gxm_live_step = sSlot[read].step;
        p3gxm_live_frame(sSlot[read].stream.data, sSlot[read].size, sSlot[read].flip);
        p3vita_notice_release();
        p3vita_pmu_mark_render();
        /* The render thread is still on an earlier flip when the game asks: shooting it showed a movie picture two flips early. */
        if (__atomic_load_n(&sShotAsked, __ATOMIC_ACQUIRE) && (int32_t)(sSlot[read].flip - sShotFlip) >= 0) {
            p3gxm_live_shot(sShotPath);
            p3gxm_say("p3gxm: shot %s is flip %u\n", sShotPath, (unsigned)sSlot[read].flip);
            __atomic_store_n(&sShotAsked, 0, __ATOMIC_RELAXED);
            __atomic_store_n(&sShotDone, 1, __ATOMIC_RELEASE);
        }
        read ^= 1u;
        sceKernelSignalSema(sFree, 1);
    }
    return 0;
}

/* Runs at exit: the render thread finishes the flips handed to it, waits for the GPU and returns. A process that exits with the thread inside
 * GXM tears its memory down under it (2026-12-18 hardware session: every clean exit left a data abort in sceGxmFinish). A thread stuck for
 * two seconds is left to the exit. */
static void stop_at_exit(void)
{
    SceUInt timeout = 2 * 1000 * 1000;
    if (sceKernelWaitSema(sFree, 2, &timeout) < 0) {
        p3gxm_say("p3gxm: render thread still busy at exit\n");
        return;
    }
    __atomic_store_n(&sQuit, 1, __ATOMIC_RELEASE);
    sceKernelSignalSema(sFull, 1);
    timeout = 2 * 1000 * 1000;
    if (sceKernelWaitThreadEnd(sThread, NULL, &timeout) < 0) p3gxm_say("p3gxm: render thread did not stop at exit\n");
}

static void start(void)
{
    sWaits = p3vita_diag("waits");
    const char *pace = getenv("P3VITA_PACE");
    sFollow = pace == NULL || pace[0] != '0';
    if (sFollow) p4pc_kt_host_per_mille = 1001u;
    sFree = sceKernelCreateSema("p3gxm-free", 0, 2, 2, NULL);
    sFull = sceKernelCreateSema("p3gxm-full", 0, 0, 2, NULL);
    const SceUID thread = sceKernelCreateThread("p3gxm-render", render_thread, 0x10000100, 256 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (sFree < 0 || sFull < 0 || thread < 0) {
        p3gxm_say("p3gxm: render thread not started (sema %08x %08x, thread %08x)\n", (unsigned)sFree, (unsigned)sFull, (unsigned)thread);
        sFree = sFull = -1;
        return;
    }
    sceKernelStartThread(thread, 0, NULL);
    sThread = thread;
    atexit(stop_at_exit);
}

/* A stream dropped for want of memory never reaches p3gxm_submit: its slot stays held for the next flip's stream. Without a render
 * thread the slot is only recorded into. */
P4PktBuffer *p3gxm_stream_slot(void)
{
    static int started;
    if (!started) {
        started = 1;
        start();
    }
    if (sFree >= 0 && !sHeld) {
        /* The wait gets a pmu span of its own, so the thread waking on another core drops the wait and not the whole flip. Only with
         * waits: the runs that judge a scene do not pay for the points. */
        if (sWaits) p3vita_pmu_mark();
        const SceUInt64 start = sceKernelGetProcessTimeWide();
        sceKernelWaitSema(sFree, 1, NULL);
        p4diag_render_wait((sceKernelGetProcessTimeWide() - start) * 1000u);
        if (sWaits) p3vita_pmu_mark();
        sHeld = 1;
    }
    return &sSlot[sWrite].stream;
}

void p3gxm_submit(size_t size)
{
    if (!sHeld) return;
    Slot *s = &sSlot[sWrite];
    s->size = size;
    s->picture = p3gxm_movie_latest();
    s->flip = p4pc_flip_count();
    uint32_t step;
    s->step = sFollow && p4pc_vsync_step(&step) ? (int64_t)step : -1;
    sWrite ^= 1u;
    sHeld = 0;
    sceKernelSignalSema(sFull, 1);
}

void p3gxm_shot_request(const char *path)
{
    p3gxm_say("p3gxm: shot %s asked on flip %u\n", path, (unsigned)p4pc_flip_count());
    strncpy(sShotPath, path, sizeof sShotPath - 1);
    sShotFlip = p4pc_flip_count();
    __atomic_store_n(&sShotDone, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&sShotAsked, 1, __ATOMIC_RELEASE);
}

int p3gxm_shot_written(void)
{
    return __atomic_load_n(&sShotDone, __ATOMIC_ACQUIRE);
}
