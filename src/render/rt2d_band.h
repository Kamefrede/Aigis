/* The bands of the cut-ins in the 16:9 layout. The canvas of Rt2d is then narrower than the screen (p4gl_rt2d.c), so a band that crosses the whole canvas, such
 * as the one with the eyes in a persona cut-in, would end inside the picture. It grows evenly about its own middle until it is as wide as the canvas was, so it
 * reaches both edges and the picture on it keeps its shape. The community patch that the layout follows leaves the hard ends: this departs from it on purpose. */
#ifndef RT2D_BAND_H
#define RT2D_BAND_H

#include <math.h>

#include "p4gl.h"

/* Puts the four corners of a fill on the 640x448 canvas, whose x is to be scaled by `scale` about the middle of the screen, on the screen as a band. Returns 0,
 * with nothing changed, for a fill that is not one. A fill that also touches the top or the bottom is no band: the plates of the All-Out Attack cross the whole
 * canvas for a frame or two while they zoom, and would jump. */
static inline int rt2d_band(P4Sky2Vertex v[4], float scale)
{
    const float top = fminf(fminf(v[0].y, v[1].y), fminf(v[2].y, v[3].y));
    const float bottom = fmaxf(fmaxf(v[0].y, v[1].y), fmaxf(v[2].y, v[3].y));
    const float middle = 0.5f * (top + bottom);
    int left = 0, i;

    if (!(scale > 0.0f) || scale >= 1.0f || top <= 0.0f || bottom >= 448.0f) {
        return 0;
    }
    for (i = 0; i < 4; i++) {
        if (v[i].x > 0.0f && v[i].x < 640.0f) {
            return 0;
        }
        left += v[i].x <= 0.0f;
    }
    if (left != 2) {
        return 0;
    }
    for (i = 0; i < 4; i++) {
        v[i].y = middle + (v[i].y - middle) / scale;
    }
    return 1;
}

#endif
