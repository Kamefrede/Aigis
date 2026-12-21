/* P3VITA_DIAG=pmu (pmu_diag_vita.h). */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include <psp2/kernel/threadmgr.h>

#include "diag_vita.h"
#include "../diag/p4diag.h"
#include "pmu_diag_vita.h"
#include "pmu_vita.h"


typedef struct Counted {
    atomic_int id;
    const char *name;
    int haveLast;
    P3PmuPoint last;
    P3PmuTotals totals;
    P3PmuTotals flip; /* since the game thread's last flip */
} Counted;

static const char GAME[] = "game";
static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int sOn;
static Counted sThreads[2];
static P3PmuTotals sLastFlip; /* the game thread's flip that just ended; game thread only */

static Counted *find(SceUID id)
{
    for (int i = 0; i < 2; i++) {
        if (atomic_load(&sThreads[i].id) == id) {
            return &sThreads[i];
        }
    }
    return NULL;
}

/* With sLock held. */
static Counted *find_or_add(SceUID id, const char *name)
{
    Counted *c = find(id);

    for (int i = 0; c == NULL && i < 2; i++) {
        if (atomic_load(&sThreads[i].id) == 0) {
            c = &sThreads[i];
            c->name = name;
            atomic_store(&c->id, id);
        }
    }
    return c;
}

/* `name` NULL: only a thread already counted. A counted thread keeps its name, except that the game thread's flips name it. */
static void point(const char *name)
{
    const SceUID id = sceKernelGetThreadId();
    P3PmuPoint p;
    Counted *c;

    if (!atomic_load(&sOn) || (name == NULL && find(id) == NULL) || p3vita_pmu_point(&p) < 0) {
        return;
    }
    pthread_mutex_lock(&sLock);
    c = name != NULL ? find_or_add(id, name) : find(id);
    if (c != NULL) {
        if (name == GAME) {
            c->name = GAME; /* the render calls ran on the game thread before its first flip */
        }
        if (c->haveLast) {
            p3pmu_span_add(&c->totals, &c->last, &p);
            p3pmu_span_add(&c->flip, &c->last, &p);
        }
        c->last = p;
        c->haveLast = 1;
        if (name == GAME) {
            sLastFlip = c->flip;
            memset(&c->flip, 0, sizeof c->flip);
        }
    }
    pthread_mutex_unlock(&sLock);
}

void p3vita_pmu_mark(void)
{
    point(NULL);
}

void p3vita_pmu_mark_render(void)
{
    point("render");
}

static void on_flip(void)
{
    point(GAME);
}

static void on_hitch(unsigned flip)
{
    char counts[512];

    p3pmu_format(counts, sizeof counts, &sLastFlip, p3vita_pmu_events());
    fprintf(stderr, "p3vita: pmu hitch flip=%u thread=game %s\n", flip, counts);
}

static void on_window(const char *keys)
{
    char lines[2][640];
    int count = 0;

    pthread_mutex_lock(&sLock);
    for (int i = 0; i < 2; i++) {
        Counted *c = &sThreads[i];
        int n;

        if (atomic_load(&c->id) == 0) {
            continue;
        }
        if (keys != NULL) {
            n = snprintf(lines[count], sizeof lines[count], "p3vita: pmu %s thread=%s ", keys, c->name);
            if (n > 0 && (size_t)n < sizeof lines[count]) {
                p3pmu_format(lines[count] + n, sizeof lines[count] - (size_t)n, &c->totals, p3vita_pmu_events());
                count++;
            }
        }
        memset(&c->totals, 0, sizeof c->totals);
    }
    pthread_mutex_unlock(&sLock);
    for (int i = 0; i < count; i++) {
        fprintf(stderr, "%s\n", lines[i]);
    }
}

static void say(const char *line)
{
    fprintf(stderr, "p3vita: %s\n", line);
}

void p3vita_pmu_start(void)
{
    char why[256];

    if (!p3vita_diag("pmu")) {
        return;
    }
    if (!p3vita_pmu_open(why, sizeof why)) {
        fprintf(stderr, "p3vita: pmu: off: %s\n", why);
        return;
    }
    p3vita_pmu_self_test(say);
    p4diag_pmu_flip_hook = on_flip;
    p4diag_window_hook = on_window;
    p4diag_hitch_hook = on_hitch;
    atomic_store(&sOn, 1);
}
