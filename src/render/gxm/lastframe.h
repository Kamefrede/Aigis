/* An effect that blends the frame presented last back onto itself by its own alpha (the blur at the start of a battle, 45 flips of
 * (Cs - Cd) * 12 >> 7 and Cs * 2 >> 7): the GS truncates each blend and its alpha has 7 bits, where GXM's rounds and has 8. A flip apart that is a
 * level; fed back, the blur ended half as bright again as the PS2's. No GXM here, so a host test reaches it (tools/p3/tests/gxm_lastframe_test.c). */
#ifndef P3_GXM_LASTFRAME_H
#define P3_GXM_LASTFRAME_H

#include <stdint.h>

/* Takes a vertex alpha (1 is the GS's 0x80) to the GS's whole one, and returns what the source colour gives up for a blend by that alpha that
 * rounds to come out as one that truncates: nearly half a level once the alpha has scaled it. Whole levels, since the blend may take the
 * colour as a byte, and under half so that a colour blended onto itself stays. */
static inline float gxm_last_frame_offset(float *alpha)
{
    const int whole = (int)(*alpha * 128.0f + 1.0f / 256.0f);
    *alpha = (float)whole / 128.0f;
    return whole > 0 ? -(float)(int)(0.49f * 128.0f / (float)whole) / 255.0f : 0.0f;
}

#endif
