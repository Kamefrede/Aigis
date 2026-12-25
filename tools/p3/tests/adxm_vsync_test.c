/* The CRI server's vsync handshake against the port's kernel: the retail ADXM threads (src/cri/adxm.c), ADXM_WaitVsync (src/cri/cri_glue.c), the port's thread
 * kernel (src/platform/kernel_thread.c) with its frame flip, and an async loader shaped like h_sfdply.c's: priority 0x1C, resumed only around the game thread's
 * ADXM_WaitVsync (kwlnRootUpdateShowRasterTask, frame_end of kwlnUpdate). Late frames are injected with P4PC_LATE_FRAME_TEST on the virtual clock, so every run is
 * the same run. tools/p3/tests/adxm_vsync_host_test.sh runs one case per process.
 *
 *   kernel  the EE return values the game's code compares with a thread id (ps2autotests kernel/ee/thread, ps2tek)
 *   late    every case of late frames (LATE=<every>,<ms>): the loader finishes the job it is given in the same frame, every frame (without the fix it misses its frames)
 *   stray   a WakeupThread on the game thread while it is not sleeping: ADXM_WaitVsync still waits for the server pass, so the loader still gets its slot
 *   io      the game thread waits on a semaphore for a read that takes over two VBLANKs, every frame (a load in progress): without the fix the queued wakeups pile
 *           up and the loader is never scheduled again
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/gmem.h"
#include "p4pc/guest.h"
#include "p4pc/os.h"
#include "p4pc/platform.h"

#define M32(a) (*(volatile int32_t *)P4_G2H(a))

/* the port's kernel at its retail addresses */
extern int32_t func_00502f60(void *param);                 /* CreateThread */
extern int32_t func_005042a0(int32_t id, uint32_t arg);    /* StartThread */
extern int32_t func_00502ff0(int32_t id, int32_t prio);    /* ChangeThreadPriority */
extern int32_t func_00503010(int32_t prio);                /* RotateThreadReadyQueue */
extern int32_t func_00503050(void);                        /* GetThreadId */
extern int32_t func_00503060(int32_t id, void *info);      /* ReferThreadStatus */
extern int32_t func_00503080(void);                        /* SleepThread */
extern int32_t func_00503090(int32_t id);                  /* WakeupThread */
extern int32_t func_005030a0(int32_t id);                  /* iWakeupThread */
extern int32_t func_005030d0(int32_t id);                  /* SuspendThread */
extern int32_t func_005030f0(int32_t id);                  /* ResumeThread */
extern int32_t func_00503160(void *param);                 /* CreateSema */
extern int32_t func_005031a0(int32_t id);                  /* WaitSema */
extern int32_t func_00503180(int32_t id);                  /* SignalSema */
extern void p4pc_poll_devices(void);
extern int32_t func_00502e40(int32_t cause, int32_t (*handler)(int32_t), int32_t next); /* AddIntcHandler */
extern int32_t func_00503ca8(int32_t cause);               /* EnableIntc */
extern uint64_t p4pc_gs_csr_read(void);

/* the retail ADXM (src/cri/adxm.c) */
extern void func_00540588(int32_t *prm);   /* ADXM_Setup */
extern int32_t func_00540d80(int32_t arg); /* the ADXM vsync interrupt */
extern void func_00541008(void);           /* the game's per-frame ADXM call: resumes the server threads, ADXM_WaitVsync */
extern void p3dup_func_00540098(void);

/* what the decomp's C defines in the game (adx_rnap.c and friends) */
void func_00540098(void) { p3dup_func_00540098(); }
void func_00541510(void) {}
void func_005414e0(void) {}
void func_00540570(void (*f)(void *, const char *), void *o) { (void)f; (void)o; }
int32_t func_00540550(void) { return 0; }

/* the SVM (re4/svm.c): no servers registered here, the handshake is what is under test */
void func_00565550(void) {}
void func_00565230(void *f, void *o) { (void)f; (void)o; }
void func_00565248(void *f, void *o) { (void)f; (void)o; }
void func_00565158(int32_t type, uint32_t f, uint32_t o) { (void)type; (void)f; (void)o; }
void func_00564b50(const char *m) { fprintf(stderr, "svm error: %s\n", m); }
void func_005651f0(void (*f)(void *, const char *), void *o) { (void)f; (void)o; }
void func_005656c0(void) {}
void func_005656f0(void) {}
int32_t func_005653c0(void) { return 0; }
int32_t func_005653d8(void) { return 0; }
int32_t func_005653f0(void) { return 0; }
int32_t func_00565408(void) { return 0; }
int32_t func_00565420(void) { return 0; }
int32_t func_00565438(void) { return 0; }
int32_t func_00565450(void) { return 0; }
int32_t func_00565468(void) { return 0; }

/* what the port's kernel and cri_glue call elsewhere in the game */
int32_t p4_dt_active;
void p4dt_work_note(void) {}
int p4dt_sub_update(void) { return 0; }
int p4cfg_player_run(void) { return 0; }
float p4c_retail_cosf(float x) __asm__("func_0052e6d8");
float p4c_retail_cosf(float x) { return x; }

static int failures, checks;
#define CHECK(c, ...)                                               \
    do {                                                            \
        checks++;                                                   \
        if (!(c)) {                                                 \
            if (failures++ < 8) {                                   \
                printf("FAIL line %d: %s: ", __LINE__, #c);         \
                printf(__VA_ARGS__);                                \
                printf("\n");                                       \
            }                                                       \
        }                                                           \
    } while (0)

typedef struct {
    int32_t status;
    uint32_t function;
    uint32_t stack;
    int32_t stackSize;
    uint32_t gpReg;
    int32_t initialPriority;
    int32_t currentPriority;
    uint32_t attributes;
    uint32_t option;
} Thread;

static int32_t spawn(void (*entry)(int32_t), int32_t prio)
{
    Thread p;
    int32_t id;

    memset(&p, 0, sizeof p);
    p.function = p4_fn_h2g_sig((const void *)entry, "vi");
    p.initialPriority = prio;
    id = func_00502f60(&p);
    CHECK(id > 0, "CreateThread %d", (int)id);
    CHECK(func_005042a0(id, 0) == id, "StartThread returns the thread id");
    return id;
}

/* ---- kernel ---- */

static int32_t sSleeper, sSema, sSlept[3], sWaiter;

static void sleeper_main(int32_t arg)
{
    int i;

    (void)arg;
    for (i = 0; i < 3; i++) {
        sSlept[i] = func_00503080();
    }
    func_00503080(); /* the last sleep is never woken */
}

static void waiter_main(int32_t arg)
{
    (void)arg;
    func_005031a0(sSema);
    func_00503080();
}

static void kernel_case(void)
{
    int32_t main_id = func_00503050();
    Thread st;
    struct {
        uint32_t attr, option;
        int32_t init, max;
    } sp = {0, 0, 0, 1};

    func_00502ff0(main_id, 24);
    CHECK(func_00503090(main_id) == -1, "WakeupThread on the running thread fails");
    CHECK(func_005030a0(main_id) == -1, "iWakeupThread on the running thread fails");
    CHECK(func_00503090(99) == -1, "WakeupThread on a bad id fails");

    sSleeper = spawn(sleeper_main, 30);
    CHECK(func_00503060(sSleeper, &st) == 0x02, "ReferThreadStatus returns THS_READY, got %d", (int)st.status);
    CHECK(func_00503060(sSleeper, NULL) == 0x02, "ReferThreadStatus(NULL) returns the status");
    CHECK(func_005030d0(sSleeper) == sSleeper, "SuspendThread returns the thread id");
    CHECK(func_00503060(sSleeper, &st) == 0x08, "suspended");
    CHECK(func_005030f0(sSleeper) == sSleeper, "ResumeThread returns the thread id");
    CHECK(func_00503090(sSleeper) == sSleeper, "WakeupThread (not yet asleep, queued) returns the thread id");
    func_00502ff0(main_id, 40); /* let the sleeper run: its first SleepThread consumes the queued wakeup, its second sleeps */
    CHECK(sSlept[0] == sSleeper, "SleepThread that consumes a wakeup returns the caller's id, got %d", (int)sSlept[0]);
    func_00502ff0(main_id, 24);
    CHECK(func_00503060(sSleeper, &st) == 0x04, "asleep: THS_WAIT, got %d", (int)st.status);
    CHECK(func_00503090(sSleeper) == sSleeper, "WakeupThread on a sleeper returns its id");
    CHECK(func_005030a0(sSleeper) == sSleeper, "iWakeupThread returns its id");
    func_00502ff0(main_id, 40);
    CHECK(sSlept[1] == sSleeper, "SleepThread woken returns the caller's id, got %d", (int)sSlept[1]);
    CHECK(sSlept[2] == sSleeper, "the queued iWakeupThread, got %d", (int)sSlept[2]);
    func_00502ff0(main_id, 24);

    sSema = func_00503160(&sp);
    sWaiter = spawn(waiter_main, 20);
    func_00502ff0(main_id, 40); /* it blocks on the semaphore */
    func_00502ff0(main_id, 24);
    CHECK(func_00503060(sWaiter, &st) == 0x04, "semaphore wait is THS_WAIT");
    CHECK(func_00503090(sWaiter) == sWaiter, "WakeupThread on a semaphore waiter returns its id (the wakeup is counted)");
    CHECK(func_00503060(sWaiter, &st) == 0x04, "and it still waits");

    CHECK(func_00503010(30) == 30, "RotateThreadReadyQueue returns the priority");
}

/* ---- the loader and the frame ---- */

static int32_t sLoader;
static int sJobPending;
static unsigned sJobsGiven, sJobsDone;

static void loader_main(int32_t arg)
{
    (void)arg;
    for (;;) {
        func_00503080();
        if (sJobPending) {
            sJobPending = 0;
            sJobsDone++;
        }
    }
}

/* FldShadow_PollIntcBit13 stands in front of ADXM_ExecVint on VBLANK_START: negative on one field, so the CRI server passes run on every second VBLANK. */
static int32_t field_gate(int32_t cause)
{
    (void)cause;
    return (p4pc_gs_csr_read() & (1u << 13)) ? 0 : -1;
}

static int32_t adxm_vint(int32_t cause)
{
    func_00540d80(cause);
    return 0;
}

static void boot(void)
{
    func_00540588(NULL); /* ADXM_Setup: the server threads, the game thread at priority 24 */
    CHECK(func_00502e40(2, field_gate, -1) >= 0 && func_00502e40(2, adxm_vint, -1) >= 0 && func_00503ca8(2) >= 0, "VBLANK_START handlers");
    sLoader = spawn(loader_main, 0x1C);
    CHECK(func_005030d0(sLoader) == sLoader, "the loader starts suspended (frame_end)");
}

/* One frame; `stray` makes another thread's wakeup reach the game thread while it works (not sleeping). Returns whether the loader did the frame's job. */
static int frame(int32_t stray_from)
{
    unsigned done = sJobsDone;

    p4pc_vsync_wait(); /* the raster flip (func_004d9460) */
    if (stray_from != 0) {
        func_00503090(stray_from);
    }
    func_005030f0(sLoader); /* hsfdAsyncResumeWorker */
    sJobPending = 1;
    sJobsGiven++;
    func_00503090(sLoader); /* hsfdAsyncStepQueue */
    func_00541008();        /* ADXM_WaitVsync */
    func_005030d0(sLoader); /* frame_end: hsfdAsyncSuspendWorker */
    return sJobsDone != done;
}

static int32_t sStrayWaker;
static int32_t sGame;

static void stray_main(int32_t arg)
{
    (void)arg;
    for (;;) {
        func_00503080();
        func_00503090(sGame);
    }
}

static int32_t sIoDone, sIoStart;

/* a read the game thread waits for: the worker polls its device for 40 ms (virtual time moves, the VBLANKs pass), then signals */
static void io_main(int32_t arg)
{
    int i;

    (void)arg;
    for (;;) {
        func_005031a0(sIoStart);
        for (i = 0; i < 40000; i++) {
            p4pc_poll_devices();
        }
        func_00503180(sIoDone);
    }
}

static void loader_case(int stray, int io)
{
    unsigned i, starved = 0, longest = 0, run = 0;

    boot();
    sGame = func_00503050();
    if (stray) {
        sStrayWaker = spawn(stray_main, 4);
    }
    if (io) {
        struct {
            uint32_t attr, option;
            int32_t init, max;
        } sp = {0, 0, 0, 1};

        sIoStart = func_00503160(&sp);
        sIoDone = func_00503160(&sp);
        spawn(io_main, 0x40);
    }
    for (i = 0; i < 600; i++) {
        /* a stray wakeup every 7th frame: the waker (priority 4) preempts the game thread, which is running, so its wakeup is queued */
        int ran;

        if (io) {
            func_00503180(sIoStart);
            func_005031a0(sIoDone);
        }
        ran = frame(stray && i % 7 == 3 ? sStrayWaker : 0);

        if (i < 4) {
            continue; /* the ADXM threads settle */
        }
        if (ran) {
            run = 0;
        } else {
            starved++;
            if (++run > longest) {
                longest = run;
            }
        }
    }
    printf("frames 600, jobs given %u, done %u, frames without the job %u (longest run %u), flips %u\n", sJobsGiven, sJobsDone, starved, longest, (unsigned)p4pc_flip_count());
    CHECK(starved == 0, "the loader missed %u of 596 frames (longest run %u)", starved, longest);
    CHECK(M32(0x0078869C) == 0, "the handshake word is clear after the server pass, got %d", (int)M32(0x0078869C));
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "";

    setvbuf(stdout, NULL, _IOLBF, 0);
    setenv("P4PC_VIRTUAL_CLOCK", "1", 1);
    if (p4_guest_init() != 0) {
        fprintf(stderr, "no guest block\n");
        return 2;
    }
    if (strcmp(mode, "kernel") == 0) {
        kernel_case();
    } else if (strcmp(mode, "late") == 0) {
        loader_case(0, 0);
    } else if (strcmp(mode, "stray") == 0) {
        loader_case(1, 0);
    } else if (strcmp(mode, "io") == 0) {
        loader_case(0, 1);
    } else {
        fprintf(stderr, "usage: adxm_vsync_test kernel|late|stray|io\n");
        return 2;
    }
    printf("adxm_vsync_test %s: %d checks, %d failures\n", mode, checks, failures);
    return failures != 0;
}

/* kernel_thread.c asks for a task dump that only the game has */
void p3_no_counterpart_soft(void) {}
