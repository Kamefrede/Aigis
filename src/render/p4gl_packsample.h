/* Where a 2D (Im2D) rectangle reads its texture above 1x.
 *
 * The game's own pictures are read once per PS2 pixel: every screen pixel of that cell shows the PS2's sample. A texture pack image holds several texels
 * per PS2 pixel, so read that way it is cut down to the 640x448 grid by picking single texels (blocks, black speckles and broken lines on the HD
 * portraits). It is read at every screen pixel instead, as PCSX2 reads it at a higher internal resolution, but never outside the span between the PS2's
 * own first and last sample of the rectangle: a picture cut out of a bigger sheet (the glyphs, the window pieces) takes nothing from its neighbour, and
 * the edge is half an original texel inside a 1:1 cut-out whatever offset the game gives its coordinates. Frame and camera copies are read at every
 * screen pixel without that limit, as before.
 *
 * No GL calls here, so tools/p3/tests/pack_sample_test.c can walk the rule. */
#ifndef P4GL_PACKSAMPLE_H
#define P4GL_PACKSAMPLE_H

/* uCellContinuousUV */
#define P4GL_UV_PS2_PIXEL 0    /* one sample per PS2 pixel */
#define P4GL_UV_SCREEN_PIXEL 1 /* frame and camera copies */
#define P4GL_UV_PACK_IMAGE 2   /* texture pack images: per screen pixel, inside the PS2's samples */

static inline int p4gl_uv_sampling(int frameOrCamera, int packImage)
{
    return frameOrCamera ? P4GL_UV_SCREEN_PIXEL : packImage ? P4GL_UV_PACK_IMAGE : P4GL_UV_PS2_PIXEL;
}

/* GLSL for both rect-cell shaders: the position (RenderWare's 2D coordinates) of the PS2's sample of a cell. It needs the uniforms uCanvas, uCellNative
 * and uViewport. The limit in P4GL_UV_PACK_IMAGE is clamp(position, p4CellSample(first cell), p4CellSample(last cell)). */
#define P4GL_CELL_SAMPLE_GLSL                                                                                                  \
    "vec2 p4CellSample(vec2 cell) {\n"                                                                                         \
    "    bool identity=uCanvas==vec4(1.0,1.0,0.0,0.0);\n"                                                                      \
    "    if(identity && uCellNative==uViewport) return cell;\n"                                                                \
    "    vec2 p=(cell+vec2(0.5))*uViewport/uCellNative;\n"                                                                     \
    "    if(!identity) p=(p-uViewport*0.5-uCanvas.zw*vec2(1.0,-1.0)*uViewport*0.5)/uCanvas.xy+uViewport*0.5;\n"                \
    "    return p-vec2(0.5);\n"                                                                                                \
    "}\n"

#endif
