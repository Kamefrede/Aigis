/* Where an untextured Im2D rectangle's columns start on a target wider than the 640-pixel canvas (p4gl_im2d.c im2d_canvas), as pure functions so a
 * host test reaches them (tools/p3/tests/im2d_solid_test.c). */
#ifndef P4GL_IM2D_SOLID_H
#define P4GL_IM2D_SOLID_H

#include <stdint.h>

/* Whether a draw belongs to a picture put together through the frame's alpha: it writes that alpha alone, blends by it (ALPHA_1 C = Ad) or tests it. */
static inline int p4gl_im2d_uses_frame_alpha(uint32_t frameMask, int blended, uint32_t alphaRaw, int date)
{
    return frameMask == 0x00FFFFFFu || (blended && ((alphaRaw >> 4) & 3u) == 1u) || date;
}

/* The clip-space shift that puts canvas x = 0 of a clear, fade or bar on native cell 0: the scaled half cell of the GS pixel centre would leave cell 0
 * out. A rectangle that uses the frame's alpha shares its corners with textured ones, which have no shift: with one, it began a column before its mask
 * at one edge in six at 853 columns, and filled that column by the alpha that was there before. Over the full width it has no edge inside the picture
 * and keeps the shift. */
static inline float p4gl_im2d_solid_shift(uint32_t nativeWidth, int usesFrameAlpha, int fullWidth)
{
    return usesFrameAlpha && !fullWidth ? 0.0f : 1.0f / (float)nativeWidth - 1.0f / 640.0f;
}

#endif
