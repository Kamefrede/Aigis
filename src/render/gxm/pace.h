/* At which refresh of the screen a frame is shown. The game runs a step every one or two refreshes of its own clock, on the CPU's timer; the
 * screen has a clock of its own, and a frame's work ends sooner or later in its refresh. Shown at the first refresh after it is ready, a frame
 * that takes a millisecond more than the last one waits a whole refresh longer and the next comes a refresh early: at 30 a second, 9 to 20 of 150
 * steady frames of a fight with the GPU a third busy (hw-session-finish, battle). So each frame gets the refresh its own step asks for, a
 * constant number after the step, with about one refresh to spare; a frame that misses its refresh moves the later ones back, and frames early
 * for long enough bring them forward again. Apart from gxm.c so that a host test reaches it (tools/p3/tests/gxm_pace_test.c). */
#ifndef P3_GXM_PACE_H
#define P3_GXM_PACE_H

#include <stdint.h>

/* The frames in a row that must all have been ready GXM_PACE_SPARE refreshes early for the later ones to come a refresh sooner. */
#define GXM_PACE_CALM 300
#define GXM_PACE_SPARE 2
/* A frame that would be shown further than this from when it is ready is no jitter: a load, or a clock that was set again. */
#define GXM_PACE_REACH 3

typedef struct {
    int offset; /* the refresh a frame is shown at, less its step */
    int least;  /* the fewest refreshes a frame has been early by since the last change */
    int calm;   /* the frames since then */
    int known;
} GxmPace;

/* The refresh to show the frame of game step `step` at, `ready` being the first one it can be. */
static inline int gxm_pace_show(GxmPace *p, uint32_t step, int ready)
{
    const int early = p->known ? (int)step + p->offset - ready : GXM_PACE_REACH + 1;
    if (early > GXM_PACE_REACH || early < -GXM_PACE_REACH) {
        *p = (GxmPace){.offset = ready + 1 - (int)step, .least = GXM_PACE_REACH, .known = 1};
        return ready + 1;
    }
    if (early < 0) {
        p->offset -= early;
        p->calm = 0;
        p->least = GXM_PACE_REACH;
        return ready;
    }
    if (early < p->least) p->least = early;
    if (++p->calm < GXM_PACE_CALM) return ready + early;
    p->calm = 0;
    if (p->least >= GXM_PACE_SPARE) p->offset--;
    p->least = GXM_PACE_REACH;
    return ready + early;
}

#endif
