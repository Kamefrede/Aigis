/* Which draws one sum of a haze segment takes, in the frame's order. The sum is drawn at its first layer's place, so a later layer moves before
 * the draws between them: right only when those do to the frame what the layer does, all adding or all subtracting. Each such draw changes a
 * channel by an amount of its own and the clamp is at one end alone, so their order never shows. Apart from gxm.c so that a host test
 * reaches it (tools/p3/tests/gxm_hazejoin_test.c). */
#ifndef P3_GXM_HAZEJOIN_H
#define P3_GXM_HAZEJOIN_H

#include <stdint.h>

/* Draw.blend's (Cs - Cd) * As + Cd, Cs * As + Cd and Cd - Cs * As. */
enum { GXM_HAZE_OVER = 1, GXM_HAZE_ADD = 2, GXM_HAZE_SUBTRACT = 4 };

typedef struct {
    uint8_t blend;
    uint8_t layer;    /* the haze target can draw it */
    uint8_t fullSize; /* it writes colour alone and stays at full size: a mesh, or a layer finer than the target */
    uint8_t apart;    /* gxm_haze_apart of the open segment and it */
} GxmHazeStep;

typedef struct {
    uint8_t open;
    uint8_t subtracts;
    uint8_t gap; /* a draw at full size lies between its layers */
    uint8_t added; /* its last layer only adds: the frame clamps that sum before a layer drawn over it covers it, which the target does not */
} GxmHazeRun;

/* A segment stays at full size whole when more than `share` of its triangles' area is finer than the target, and an over-blended layer finer than
 * the target counts there, as it cannot be passed over. So one coarse enough starts a segment of its own after layers mostly too fine: Strega's fight
 * draws 20 small sprites and then 22 large ones of smoke, and the small ones kept all at full size. */
static inline int gxm_haze_apart(float segmentArea, float segmentFine, float area, float fine, float share)
{
    return segmentFine * 2.0f > segmentArea && fine <= area * share;
}

/* What a draw does to the segment before it: ends it (GXM_HAZE_ENDS), and is itself a layer of the one now open (GXM_HAZE_JOINS) or not. */
enum { GXM_HAZE_ENDS = 1, GXM_HAZE_JOINS = 2 };

static inline int gxm_haze_step(GxmHazeRun *run, const GxmHazeStep *d)
{
    const int wasOpen = run->open;
    const int commutes = wasOpen && d->blend == (run->subtracts ? GXM_HAZE_SUBTRACT : GXM_HAZE_ADD);
    if (d->fullSize && commutes) {
        run->gap = 1;
        return 0;
    }
    if (d->fullSize || !d->layer) {
        run->open = 0;
        return wasOpen ? GXM_HAZE_ENDS : 0;
    }
    const int subtracts = d->blend == GXM_HAZE_SUBTRACT;
    const int covers = run->added && d->blend == GXM_HAZE_OVER;
    run->added = d->blend == GXM_HAZE_ADD;
    if (wasOpen && !d->apart && subtracts == run->subtracts && (!run->gap || commutes) && !covers) return GXM_HAZE_JOINS;
    *run = (GxmHazeRun){1, (uint8_t)subtracts, 0, run->added};
    return GXM_HAZE_JOINS | (wasOpen ? GXM_HAZE_ENDS : 0);
}

/* What becomes of a run once it has ended. One with meshes among its layers is drawn against the solids' depth or not at all; not worth that, it is
 * walked AGAIN from its first draw with its meshes at full size, for its other layers to be judged as if no mesh had asked. The runs before it
 * stand: the draw it started with ends them as a mesh at full size too, for one that did what they do would have joined them. */
enum { GXM_HAZE_LEFT, GXM_HAZE_TAKEN, GXM_HAZE_AGAIN };

static inline int gxm_haze_ended(int meshes, int passes, int worthSolids)
{
    if (meshes == 0) return passes ? GXM_HAZE_TAKEN : GXM_HAZE_LEFT;
    return passes && worthSolids ? GXM_HAZE_TAKEN : GXM_HAZE_AGAIN;
}

#endif
