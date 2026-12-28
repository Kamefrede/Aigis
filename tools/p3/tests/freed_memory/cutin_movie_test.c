/* See cutin_movie_test.py. The game's task lists, fades, cut-in task and movie player are real; Rt2d is here: open or closed, with the animations that were read. */
#include "Kernel/Kwln/kwlnTask.h"
#include "Kernel/Kwln/kwln.h"
#include "h_fade.h"
#include "h_maestro.h"
#include "h_sfdply.h"

int printf(const char *, ...);
void *calloc(unsigned, unsigned);
void *memset(void *, int, unsigned);
void free(void *);
void exit(int);

enum { LENGTH = 6, IDS = 4096 };
typedef struct Animation { float time; int number; void *list; } Animation;   /* the list at 0x08, as in Rt2dMaestro */
static int sOpen = 1, sRead, sAlive, sClosed, sKeep;
static char sLives[IDS];
static const char *sCase;
static void fail(const char *what) { printf("FAIL: %s: %s\n", sCase, what); exit(1); }

void *H_Malloc(u32 n) { return calloc(1, n); }
void H_Free(void *p) { free(p); }
static void *rwCalloc(RwUInt32 count, RwUInt32 size, RwUInt32 hint) { (void)hint; return calloc(count, size); }
static void *rwMalloc(RwUInt32 size, RwUInt32 hint) { (void)size; (void)hint; return NULL; }   /* no memory for the decoder: the movie ends on its tenth tick */
void K_Assert(const char *f, s32 l) { printf("assert %s:%d\n", f, l); exit(3); }
RwGlobals rwGlobals;
unsigned char gPads[4096], gWorkPads[4096];
int p4_dt_ticks = 1;
u32 kwlnGetFlags(void) { return 0; }
static RwCamera sCamera;
RwCamera *kwlnGetMainCamera(void) { return &sCamera; }

/* Rt2d */
void *t_read(void) __asm__("func_004b45b0");
void *t_read(void)
{
    Animation *a = calloc(1, sizeof *a);
    if (!sOpen) fail("an animation was read while Rt2d is closed");
    a->number = sRead++; a->list = a; sLives[a->number] = 1; ++sAlive;
    return a;
}
int t_destroy(Animation *a) __asm__("Rt2dMaestroDestroy");
int t_destroy(Animation *a)
{
    if (!sOpen) fail("a cut-in was destroyed while Rt2d is closed");
    if (!sLives[a->number]) fail("a cut-in was destroyed twice");
    sLives[a->number] = 0; --sAlive;
    return 1;
}
int t_kept(void *a) __asm__("p3_maestro_kept_release");
int t_kept(void *a) { (void)a; if (!sKeep) return 0; --sAlive; sLives[((Animation *)a)->number] = 0; return 1; }   /* the port keeps the files of the fades */
void t_close(void) __asm__("func_004aa5c0");
void t_close(void) { if (!sOpen) fail("Rt2d was closed twice"); sOpen = 0; ++sClosed; if (sAlive) fail("Rt2d closed with a cut-in alive"); }
void t_open(void) __asm__("func_004aa550");
void t_open(void) { if (sOpen) fail("Rt2d was opened twice"); sOpen = 1; }
void *t_array(void *list) __asm__("_rwSListGetArray");
void *t_array(void *list) { return list; }
void t_step(Animation *a, f32 t) __asm__("func_004b5000");
void t_step(Animation *a, f32 t) { if (!sOpen) fail("a cut-in was drawn while Rt2d is closed"); a->time += t; }
static Animation *of(void *p) { return (Animation *)p; }
f32 t_final(void *p) __asm__("Rt2dAnimGetFinalKeyFrameListTime");
f32 t_final(void *p) { (void)p; return LENGTH / 30.0f; }
f32 t_now(void *p) __asm__("Rt2dAnimGetCurrentTime");
f32 t_now(void *p) { return of((char *)p - 4)->time; }   /* the record holds a word first */
void *t_stream(void) __asm__("RwStreamOpen");
void *t_stream(void) { return &sCamera; }
int t_chunk(void) __asm__("func_004c1600");
int t_chunk(void) { return 1; }

static int device(void) { return 1; }
static void *fadeRun(KwlnTask *t) { (void)t; H_Fade_Main(); return (void *)KWLNTASK_CONTINUE; }
static void ticks(int n) { while (n-- > 0) kwlnTaskMain(); }

/* `in`: the movie waits for the end of the fade-in (E106_001), else for the fade-out. `after`: ticks from the start of the fade to the movie task. */
static void part(int type, int in, int after, int keep)
{
    KwlnTask *movie;
    const int closed = sClosed;
    sKeep = keep;
    if (H_Fade_FadeOut() != 1) fail("a fade was still on");
    H_Fade_SetType(type);
    if (in) {
        ticks(40);
        if (!H_Fade_IsHolding()) fail("the fade-out did not end");
        H_Fade_FadeIn();
    }
    ticks(after);
    movie = H_SfdPlay_CreateTask(NULL, 4);
    ticks(80);
    if (sClosed != closed + 1 || !sOpen) fail("the movie did not run");
    if (kwlnTaskExists(movie)) fail("the movie did not end");
    if (!in) { H_Fade_FadeIn(); ticks(40); }
    if (!H_Fade_IsIdleOrHolding() || H_Fade_IsHolding()) fail("the fade-in did not end");
    if (sAlive) fail("an animation was never given back");
}

int main(void)
{
    static const int types[] = { HFADE_ANMLR, HFADE_ANMTIME, HFADE_ANMAREA, HFADE_ANMMOVE, HFADE_TRANSITION2 };
    static char text[80];
    int i, in, after, keep, n = 0;
    int sprintf(char *, const char *, ...);
    rwGlobals.memFuncs.RwFree = free;
    rwGlobals.memFuncs.RwCalloc = rwCalloc;
    rwGlobals.memFuncs.RwMalloc = rwMalloc;
    rwGlobals.device.setRenderState = (void *)device;
    rwGlobals.device.fpIm2DRenderPrimitive = (void *)device;
    sCamera.nearPlane = 1.0f;
    kwlnTaskInit("etc Draw", KWLN_PRIO_ETC_DRAW, fadeRun, NULL, NULL);
    ticks(2);
    for (keep = 0; keep < 2; keep++)
        for (in = 0; in < 2; in++)
            for (i = 0; i < 5; i++)
                for (after = 0; after < 24; after++, n++) {
                    sCase = text;
                    sprintf(text, "fade type %d, %s, movie %d ticks after its start, %s", types[i], in ? "in" : "out", after, keep ? "kept" : "not kept");
                    part(types[i], in, after, keep);
                }
    printf("a movie starts around a fade with a cut-in: %d cases, every cut-in destroyed once and before Rt2d closes\n", n);
    return 0;
}
