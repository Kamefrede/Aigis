/* Im2D on OpenGL 3.3 core and OpenGL ES 3.0: the RenderWare immediate-mode 2D draws that the device block
 * exposes at +0x18..+0x24. The retail emitters are SkyIm2DRender* in decomp/src/rw/skyinst.c
 * (FUN_004ECA60, FUN_004ECCE0, FUN_004EDBA0, FUN_004EEB50); the port keeps their addresses
 * as the names of the functions below.
 *
 * Vertices are RwSky2DVertex, 64 bytes: screen-space x/y in pixels, depth, texture coordinates,
 * recipZ, and colour as four floats. A draw samples the raster that RwRenderState TEXTURERASTER
 * names (addressing and filter from the render state); vertex colour modulates the texel.
 * With no raster the draw is untextured. Depth test is off. Blending and the alpha test follow
 * the RpSky ALPHA_1 and TEST_1 state (src/render/p4gl_state.c). */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <limits.h>
#include <math.h>

#include <SDL3/SDL.h>

#include "../platform/pad/pad_sdl.h"
#include "../platform/config/p4cfg.h"
#include "p4gl.h"
#include "p4gl_im2d_solid.h"
#include "packet/p4pkt.h"
#include "p4rw_im.h"
#include "p4gl_ring.h"
#include "p4gl_gl.h"
#include "p4gl_gsblend.h"
#include "p4gl_packsample.h"
#include "p4gl_passcull.h"
#include "p4gl_profile.h"
#include "p4gl_readback.h"
#include "p4gl_texpack.h"
#include "p4gl_startfail.h"
#include "p4pc/gmem.h"
#include "p4pc/ps2_libc.h"
#include "p4pc/tables.h"
#include "p4pc/battle_sim.h"
#include "p4pc/p3_addr.h"
#include "p4pc/p3_widescreen.h"

static const char kImVertexSource[] =
    "layout(location = 0) in vec3 aPos;\n"
    "layout(location = 1) in vec4 aColor;\n"
    "layout(location = 2) in vec2 aUV;\n"
    "layout(location = 3) in float aRecipZ;\n"
    "#ifdef P4_AA_LINE\n"
    "layout(location = 4) in vec3 aNextPos;\n"
    "layout(location = 5) in vec4 aNextColor;\n"
    "layout(location = 6) in vec2 aNextUV;\n"
    "layout(location = 7) in float aNextRecipZ;\n"
    "flat out vec4 vLine;\n"
    "flat out ivec4 vLine16;\n"
    "flat out vec2 vLineBounds;\n"
    "/* The diamond |dx| + |dy| = 1/2 is an exact tie in the GS's 12.4 coordinates, so the rule is decided in integer sixteenths: NVIDIA 621.40's\n"
    " * compiler evaluated the float form (distance >= 0.5 with distance exactly 0.5) as false, which swapped a line's first and last pixel. */\n"
    "bool endpointExited(vec2 d, bool sx, bool positive) {\n"
    "    ivec2 n = ivec2(floor(d * 16.0 + 0.5));\n"
    "    int dist = abs(n.x) + abs(n.y);\n"
    "    int major = sx ? n.x : n.y, minor = sx ? n.y : n.x;\n"
    "    return dist >= 8 && (positive ? major > 0 : major < 0)\n"
    "        && (dist > 8 || minor >= 0);\n"
    "}\n"
    "bool majorIsX(vec2 d) {\n"
    "    ivec2 n = ivec2(floor(abs(d) * 16.0 + 0.5));\n"
    "    return n.x >= n.y;\n"
    "}\n"
    "#endif\n"
    "uniform vec2 uViewport;\n"
    "uniform vec4 uCanvas;\n"
    "out vec4 vColor;\n"
    "out vec3 vUVQ;\n"
    "#ifdef P4_CANVAS_CLIP\n"
    "out vec2 vCanvasPos;\n"
    "#endif\n"
    "void main() {\n"
    "    vec3 pos = aPos;\n"
    "    vec4 colour = aColor;\n"
    "    float q = aRecipZ > 0.0 ? aRecipZ : 1.0;\n"
    "    vec3 uvq = vec3(aUV * q, q);\n"
    "#ifdef P4_AA_LINE\n"
    "    vec2 p0 = floor(aPos.xy * 16.0) / 16.0;\n"
    "    vec2 p1 = floor(aNextPos.xy * 16.0) / 16.0;\n"
    "    vec2 d = p1 - p0;\n"
    "    bool sx = majorIsX(d);\n"
    "    float majorDelta = sx ? d.x : d.y;\n"
    "    float start = sx ? p0.x : p0.y, dependent = sx ? p0.y : p0.x;\n"
    "    float slope = majorDelta != 0.0 ? (sx ? d.y : d.x) / majorDelta : 0.0;\n"
    "    vec2 r0 = floor(p0 + 0.5), r1 = floor(p1 + 0.5);\n"
    "    float first = sx ? r0.x : r0.y, last = sx ? r1.x : r1.y;\n"
    "    float direction = majorDelta >= 0.0 ? 1.0 : -1.0;\n"
    "    if (endpointExited(p0 - r0, sx, majorDelta >= 0.0)) first += direction;\n"
    "    if (!endpointExited(p1 - r1, sx, majorDelta >= 0.0)) last -= direction;\n"
    "    float lo = min(first, last), hi = max(first, last);\n"
    "    vLineBounds = majorDelta == 0.0 || direction * (last - first) < 0.0 ? vec2(1.0, 0.0) : vec2(lo, hi);\n"
    "    vLine = vec4(start, dependent, slope, sx ? 1.0 : 0.0);\n"
    "    /* the same line in whole GS sixteenths (start and dependent coordinate of the first end, major and minor delta), taken from the floored endpoints as integers: p0 above is floor(x) / 16, whose float round trip (x16 again) was a sixteenth short on an ES driver */\n"
    "    ivec2 q0 = ivec2(floor(aPos.xy * 16.0)), q1 = ivec2(floor(aNextPos.xy * 16.0)), dq = q1 - q0;\n"
    "    vLine16 = ivec4(sx ? q0.x : q0.y, sx ? q0.y : q0.x, sx ? dq.x : dq.y, sx ? dq.y : dq.x);\n"
    "    float dep0 = dependent + slope * (lo - start), dep1 = dependent + slope * (hi - start);\n"
    "    vec2 lower = vec2(lo - 0.5, floor(min(dep0, dep1)) - 0.5);\n"
    "    vec2 upper = vec2(hi + 0.5, ceil(max(dep0, dep1)) + 0.5);\n"
    "    vec2 corner = mix(lower, upper, vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)));\n"
    "    pos.xy = sx ? corner : corner.yx;\n"
    "    float t = majorDelta != 0.0 ? (corner.x - start) / majorDelta : 0.0;\n"
    "    pos.z = mix(aPos.z, aNextPos.z, t);\n"
    "    colour = mix(aColor, aNextColor, t);\n"
    "    float nextQ = aNextRecipZ > 0.0 ? aNextRecipZ : 1.0;\n"
    "    uvq = mix(uvq, vec3(aNextUV * nextQ, nextQ), t);\n"
    "#endif\n"
    "    /* A GS vertex at an integer coordinate is on a pixel centre (+ 0.5 here), so the edges of a sprite or a letterbox bar run through the\n"
    "     * centres of their boundary pixels. The GS includes a centre on a top or left edge and leaves out one on a bottom or right edge; GL leaves\n"
    "     * the choice to the GPU, and llvmpipe and an Adreno 650 include the bottom edge of the picture instead of the top one (the title's letterbox\n"
    "     * bars came out one row low). p4gl_gl.c probes the rule: P4_TIE_BIAS moves the vertices 1/128 pixel up and left (a few of the subpixel steps GPUs\n"
    "     * snap them to), which puts such a centre on the GS's side. */\n"
    "#ifdef P4_TIE_BIAS\n"
    "    const float kTie = 1.0 / 128.0;\n"
    "#else\n"
    "    const float kTie = 0.0;\n"
    "#endif\n"
    "    /* Sky converts to GS 12.4 after adding XYOFFSET. Within its positive guardband this floors\n"
    "     * screen coordinates, including negative/offscreen ones, before the pixel-centre rule. */\n"
    "    vec2 gsPos = floor(pos.xy * 16.0) / 16.0;\n"
    "    vec2 ndc = vec2((gsPos.x + 0.5 - kTie) / uViewport.x * 2.0 - 1.0, 1.0 - (gsPos.y + 0.5 - kTie) / uViewport.y * 2.0);\n"
    "    if (uCanvas != vec4(1.0, 1.0, 0.0, 0.0)) ndc = ndc * uCanvas.xy + uCanvas.zw;\n"
    "#ifdef P4_CANVAS_CLIP\n"
    "    vCanvasPos = ndc;\n"
    "#endif\n"
    "    /* The vertex z is a GS Z in 0..65535 (larger is nearer); GL depth 0 is near; kept off the far plane. */\n"
    "    float depth = (1.0 - clamp(pos.z, 0.0, 65535.0) / 65535.0) * 0.999;\n"
    "    gl_Position = vec4(ndc, depth * 2.0 - 1.0, 1.0);\n"
    "    /* RwIm2DVertex colour is 0..255 per channel (RenderWare convention, as the game supplies it). */\n"
    "    vColor = colour / 255.0;\n"
    "    /* textureProj divides by q, which gives perspective-correct UVs. recipZ 0 means none. */\n"
    "    vUVQ = uvq;\n"
    "}\n";

/* Rectangle transport is conservative; the fragment shader owns GS coverage.
 * This does not move the GS +.5 sample grid or any continuous 3D geometry. */
static const char kCellVertexSource[] =
    "layout(location=0) in vec4 aRect;\n"
    "layout(location=1) in vec4 aColor0;\n"
    "layout(location=2) in vec4 aColor1;\n"
    "layout(location=3) in vec4 aColor2;\n"
    "layout(location=4) in vec4 aColor3;\n"
    "layout(location=5) in vec3 aUVQ0;\n"
    "layout(location=6) in vec3 aUVQ1;\n"
    "layout(location=7) in vec3 aUVQ2;\n"
    "layout(location=8) in vec3 aUVQ3;\n"
    "layout(location=9) in vec4 aDepth;\n"
    "layout(location=10) in float aCellFlags;\n"
    "uniform vec2 uViewport;\n"
    "uniform vec2 uCellPhysical;\n"
    "uniform vec2 uCellNative;\n"
    "uniform vec4 uCanvas;\n"
    "flat out vec4 vRect;\n"
    "flat out vec4 vCells;\n"
    "flat out vec4 vColor0, vColor1, vColor2, vColor3;\n"
    "flat out vec3 vUVQ0, vUVQ1, vUVQ2, vUVQ3;\n"
    "flat out vec4 vDepth;\n"
    "flat out int vCellFlags;\n"
    "#ifdef P4_CANVAS_CLIP\n"
    "out vec2 vCanvasPos;\n"
    "#endif\n"
    "void main() {\n"
    "    vRect=aRect;\n"
    "    if(uCellNative==uViewport && uCanvas==vec4(1.0,1.0,0.0,0.0)) vCells=ceil(aRect);\n"
    "    else {\n"
    "        vec4 edges=aRect+vec4(0.5);\n"
    "#ifdef P4_TIE_BIAS\n"
    "        edges-=vec4(1.0/128.0);\n"
    "#endif\n"
    "        edges=(edges/uViewport.xyxy-vec4(0.5))*uCanvas.xyxy+vec4(0.5)+uCanvas.zwzw*vec4(0.5,-0.5,0.5,-0.5);\n"
    "        edges=edges*uCellNative.xyxy-vec4(0.5);\n"
    "        vCells=ceil(edges);\n"
    "    }\n"
    "    vColor0=aColor0/255.0; vColor1=aColor1/255.0; vColor2=aColor2/255.0; vColor3=aColor3/255.0;\n"
    "    vUVQ0=vec3(aUVQ0.xy*aUVQ0.z,aUVQ0.z); vUVQ1=vec3(aUVQ1.xy*aUVQ1.z,aUVQ1.z);\n"
    "    vUVQ2=vec3(aUVQ2.xy*aUVQ2.z,aUVQ2.z); vUVQ3=vec3(aUVQ3.xy*aUVQ3.z,aUVQ3.z);\n"
    "    vDepth=(1.0-clamp(aDepth,vec4(0.0),vec4(65535.0))/65535.0)*0.999;\n"
    "    vCellFlags=int(aCellFlags);\n"
    "    vec2 corner=vec2(float(gl_VertexID&1), float(gl_VertexID>>1));\n"
    "    vec2 p=mix(vCells.xy, vCells.zw, corner);\n"
    "    vec2 ndc=vec2(p.x/uCellNative.x*2.0-1.0, 1.0-p.y/uCellNative.y*2.0);\n"
    "    ndc+=(corner*2.0-1.0)*vec2(2.0,-2.0)/uCellPhysical;\n"
    "#ifdef P4_CANVAS_CLIP\n"
    "    vCanvasPos=ndc;\n"
    "#endif\n"
    "    gl_Position=vec4(ndc,vDepth.x*2.0-1.0,1.0);\n"
    "}\n";

static const char kImFragmentSource[] =
    "#ifndef P4_RECT_CELLS\n"
    "in vec4 vColor;\n"
    "in vec3 vUVQ;\n"
    "#else\n"
    "flat in vec4 vRect, vCells;\n"
    "flat in vec4 vColor0, vColor1, vColor2, vColor3;\n"
    "flat in vec3 vUVQ0, vUVQ1, vUVQ2, vUVQ3;\n"
    "flat in vec4 vDepth;\n"
    "flat in int vCellFlags;\n"
    "uniform vec2 uCellPhysical;\n"
    "uniform vec2 uCellNative;\n"
    "uniform int uCellContinuousUV;\n"
    "vec4 cellWeights(vec2 p) {\n"
    "    vec2 t=(p-vRect.xy)/(vRect.zw-vRect.xy);\n"
    "    if((vCellFlags&1)!=0) {\n"
    "        if(t.y<=t.x) return vec4(1.0-t.x,t.x-t.y,0.0,t.y);\n"
    "        return vec4(1.0-t.y,0.0,t.y-t.x,t.x);\n"
    "    }\n"
    "    if(t.x+t.y<=1.0) return vec4(1.0-t.x-t.y,t.x,t.y,0.0);\n"
    "    return vec4(0.0,1.0-t.y,1.0-t.x,t.x+t.y-1.0);\n"
    "}\n"
    "#endif\n"
    "#ifdef P4_CANVAS_CLIP\n"
    "in vec2 vCanvasPos;\n"
    "uniform vec4 uCanvasClip;\n"
    "#endif\n"
    "uniform vec4 uCanvas;\n"
    "uniform vec2 uPixelDensity;\n"
    "uniform vec2 uVirtualTextureSize;\n"
    "#if defined(P4_AA_LINE) || defined(P4_RECT_CELLS)\n"
    "uniform vec2 uViewport;\n"
    "#endif\n"
    "#ifdef P4_RECT_CELLS\n"
    P4GL_CELL_SAMPLE_GLSL
    "#endif\n"
    "#ifdef P4_AA_LINE\n"
    "flat in vec4 vLine;\n"
    "flat in ivec4 vLine16;\n"
    "flat in vec2 vLineBounds;\n"
    "uniform vec2 uLinePixelScale;\n"
    "uniform int uLineABE;\n"
    "#endif\n"
    "uniform sampler2D uTexture;\n"
    "uniform int uTextured;\n"
    "uniform int uBorder;\n"
    "uniform int uAlphaFunc;\n"
    "uniform float uAlphaRef;\n"
    "uniform int uAlphaInvert;\n"
    "bool alphaPasses(float a) {\n"
    "    float t = p4GsAlpha(a);\n"
    "    if (uAlphaFunc == 8) return false;\n"
    "    if (uAlphaFunc == 2) return t < uAlphaRef;\n"
    "    if (uAlphaFunc == 3) return t <= uAlphaRef;\n"
    "    if (uAlphaFunc == 4) return t == uAlphaRef;\n"
    "    if (uAlphaFunc == 5) return t >= uAlphaRef;\n"
    "    if (uAlphaFunc == 6) return t > uAlphaRef;\n"
    "    if (uAlphaFunc == 7) return t != uAlphaRef;\n"
    "    return true;\n"
    "}\n"
    "out vec4 fragColor;\n"
    "void main() {\n"
    "#if defined(P4_CANVAS_CLIP) && !defined(P4_RECT_CELLS)\n"
    "    if (any(lessThan(vCanvasPos, uCanvasClip.xy)) || any(greaterThanEqual(vCanvasPos, uCanvasClip.zw))) discard;\n"
    "#endif\n"
    "#ifdef P4_RECT_CELLS\n"
    "    vec2 physical=vec2(gl_FragCoord.x,uCellPhysical.y-gl_FragCoord.y);\n"
    "    vec2 cell=floor(physical*uCellNative/uCellPhysical);\n"
    "    if(all(lessThanEqual(uCellNative,vec2(32768.0))) && all(lessThanEqual(uCellPhysical,vec2(32768.0)))) {\n"
    "        ivec2 size=ivec2(uCellPhysical), pixel=ivec2(gl_FragCoord.xy);\n"
    "        pixel.y=size.y-1-pixel.y;\n"
    "        /* floor((2*pixel+1)*native/(2*size)): an integer division per fragment is a long instruction sequence on a mobile GPU, so while the\n"
    "         * numerator is exact in a float (below 2^24) the quotient is a float division corrected by its remainder (exact for these values) */\n"
    "        vec2 numerator=vec2((pixel*2+ivec2(1))*ivec2(uCellNative)), denominator=vec2(size*2);\n"
    "        if(all(lessThan(numerator,vec2(16000000.0)))) {\n"
    "            vec2 quotient=floor(numerator/denominator);\n"
    "            vec2 remainder=numerator-quotient*denominator;\n"
    "            quotient-=vec2(lessThan(remainder,vec2(0.0)));\n"
    "            quotient+=vec2(greaterThanEqual(remainder,denominator));\n"
    "            cell=quotient;\n"
    "        } else cell=vec2(((pixel*2+ivec2(1))*ivec2(uCellNative))/(size*2));\n"
    "    }\n"
    "    if(any(lessThan(cell,vCells.xy)) || any(greaterThanEqual(cell,vCells.zw))) discard;\n"
    "#ifdef P4_CANVAS_CLIP\n"
    "    vec2 nativeNdc=(cell+vec2(0.5))/uCellNative*vec2(2.0,-2.0)+vec2(-1.0,1.0);\n"
    "    if(any(lessThan(nativeNdc,uCanvasClip.xy)) || any(greaterThanEqual(nativeNdc,uCanvasClip.zw))) discard;\n"
    "#endif\n"
    "    bool identity=uCanvas==vec4(1.0,1.0,0.0,0.0);\n"
    "    vec4 weights=vec4(0.0);\n"
    "    if((vCellFlags&6)!=6 || (uTextured!=0 && uCellContinuousUV==0)) {\n"
    "        vec2 samplePoint=cell;\n"
    "        if(!identity || uCellNative!=uViewport) {\n"
    "            samplePoint=(cell+vec2(0.5))*uViewport/uCellNative;\n"
    "            if(!identity) samplePoint=(samplePoint-uViewport*0.5-uCanvas.zw*vec2(1.0,-1.0)*uViewport*0.5)/uCanvas.xy+uViewport*0.5;\n"
    "            samplePoint-=vec2(0.5);\n"
    "        }\n"
    "        weights=cellWeights(samplePoint);\n"
    "    }\n"
    "    vec4 c=(vCellFlags&4)!=0 ? vColor0 : vColor0*weights.x+vColor1*weights.y+vColor2*weights.z+vColor3*weights.w;\n"
    "#ifdef P4_CELL_FRAGDEPTH\n"
    "    gl_FragDepth=(vCellFlags&2)!=0 ? gl_FragCoord.z : dot(vDepth,weights);\n"
    "#endif\n"
    "#else\n"
    "    vec4 c = vColor;\n"
    "#endif\n"
    "    if (uTextured != 0) {\n"
    "        /* The half-pixel shift puts a nearest sample exactly on a texel boundary, where float error picks\n"
    "         * either side: a 1/64 texel bias picks the GS's (the later) texel. */\n"
    "#ifdef P4_RECT_CELLS\n"
    "        /* Frame and camera copies and texture pack images are read at the screen pixel (virtual-centre interpolation phase). */\n"
    "        vec4 uvWeights=weights;\n"
    "        if(uCellContinuousUV!=0) {\n"
    "            vec2 p=physical*uViewport/uCellPhysical;\n"
    "            if(!identity) p=(p-uViewport*0.5-uCanvas.zw*vec2(1.0,-1.0)*uViewport*0.5)/uCanvas.xy+uViewport*0.5;\n"
    "            p-=vec2(0.5);\n"
    "            if(uCellContinuousUV==2) p=clamp(p, p4CellSample(vCells.xy), p4CellSample(vCells.zw-vec2(1.0)));\n" /* p4gl_packsample.h */
    "            uvWeights=cellWeights(p);\n"
    "        }\n"
    "        vec3 uvq=vUVQ0*uvWeights.x+vUVQ1*uvWeights.y+vUVQ2*uvWeights.z+vUVQ3*uvWeights.w;\n"
    "#else\n"
    "        vec3 uvq = vUVQ;\n"
    "#ifdef P4_TIE_BIAS\n"
    "        /* the vertex shader moved the quad 1/128 pixel up and left (x - 1/128, GS y - 1/128, which is GL y + 1/128): the interpolants are affine in the\n"
    "         * screen, so the unmoved value at this pixel is the moved one less that much of their slopes */\n"
    "        uvq -= (1.0 / 128.0) * (dFdx(uvq) * uPixelDensity.x - dFdy(uvq) * uPixelDensity.y);\n"
    "#endif\n"
    "#endif\n"
    "        vec2 texels = uVirtualTextureSize.x > 0.0 ? uVirtualTextureSize : vec2(textureSize(uTexture, 0));\n"
    "        uvq.xy += uvq.z / (texels * 64.0);\n"
    "        vec4 tx;\n"
    "        if (uBorder != 0) {\n"
    "            tx = p4SampleBorder(uTexture, uvq.xy / uvq.z, uBorder);\n"
    "        } else {\n"
    "            tx = textureProj(uTexture, uvq);\n"
    "        }\n"
    "        /* A frame-buffer feedback draw (TEX0.TCC = 0 in the GS) reads colour only: the frame's alpha channel holds blend\n"
    "         * state, not a picture. */\n"
    "        if (uTextured == 2) {\n"
    "            tx.a = 1.0;\n"
    "        }\n"
    "        c *= tx;\n"
    "    }\n"
    "#ifdef P4_AA_LINE\n"
    "    vec2 pixel = vec2(gl_FragCoord.x * uLinePixelScale.x, uViewport.y - gl_FragCoord.y * uLinePixelScale.y);\n"
    "    if (uCanvas != vec4(1.0, 1.0, 0.0, 0.0)) pixel = (pixel - uViewport * 0.5 - uCanvas.zw * vec2(1.0, -1.0) * uViewport * 0.5) / uCanvas.xy + uViewport * 0.5;\n"
    "    pixel = floor(pixel);\n"
    "    float major = vLine.w != 0.0 ? pixel.x : pixel.y;\n"
    "    float minor = vLine.w != 0.0 ? pixel.y : pixel.x;\n"
    "    if (major < vLineBounds.x || major > vLineBounds.y) discard;\n"
    "    /* The coverage is the exact rational 1 - |minor - line| in whole integers (no float slope, whose multiply-add a GPU may or may not fuse: that flipped the 7-bit alpha of 12 in 50,000\n"
    "     * random lines): rem / denom with denom = 16 |major delta| and rem = denom - |cross product| of the pixel and the line in sixteenths, and the 7-bit alpha floor(65535 rem / (512 denom)),\n"
    "     * which is q = (128 rem) / denom less one when the remainder r has 512 r < rem (65535 = 128 * 512 - 1). The products stay below 2^31 for lines up to 640 pixels (the major delta is at most\n"
    "     * 10240 sixteenths, and so is the minor one); longer lines keep the float form. The quotient is a float division corrected by its remainder: an integer divide is not exact everywhere. */\n"
    "    int aa7;\n"
    "    if (abs(vLine16.z) <= 10240) {\n"
    "        int denom = abs(vLine16.z) * 16;\n"
    "        int err = abs((int(minor) * 16 - vLine16.y) * vLine16.z - vLine16.w * (int(major) * 16 - vLine16.x));\n"
    "        if (err >= denom) discard;\n"
    "        int rem = denom - err;\n"
    "        int num = rem * 128;\n"
    "        int q = int(float(num) / float(denom));\n"
    "        q -= (q * denom > num) ? 1 : 0;\n"
    "        q += ((q + 1) * denom <= num) ? 1 : 0;\n"
    "        aa7 = q - (((num - q * denom) * 512 < rem) ? 1 : 0);\n"
    "    } else {\n"
    "        float coverage = 1.0 - abs(minor - (vLine.y + vLine.z * (major - vLine.x)));\n"
    "        if (coverage <= 0.0) discard;\n"
    "        aa7 = int(floor(min(coverage, 1.0) * 65535.0 / 512.0));\n"
    "    }\n"
    "    /* GS AA1 substitutes coverage only for full source alpha when ABE is set.\n"
    "     * The software-GS edge coverage is 16 bits, converted to the GS 7-bit factor. */\n"
    "    if (uLineABE == 0 || p4GsAlpha(c.a) >= 128.0) c.a = float(aa7) / 128.0;\n"
    "#endif\n"
    "    if (uAlphaFunc != 0 && alphaPasses(c.a) == (uAlphaInvert != 0)) {\n"
    "        discard;\n"
    "    }\n"
    "    c.a = p4GsAlphaOut(c.a);\n"
    "#ifdef P4_ROUND_BIAS\n"
    "    c.rgb = p4GsTruncate(c.rgb);\n"
    "#endif\n"
    "    fragColor = c;\n"
    "}\n";

/* Rect cells with the coverage in the geometry. The cell shader above tests, for every fragment, whether the cell of its pixel (floor((2p+1)*native/(2*size))) lies in
 * the rectangle's cell range [c0, c1). That set of pixels is exactly the block [e(c0), e(c1)) with e(c) = ceil((2*c*size - native)/(2*native)) (a pixel centre p+0.5 is at
 * or past the cell edge c*size/native), whatever the ratio of the target to the native cells, so the quad is drawn on those pixel edges (no tie, no bias) and no fragment
 * has a coverage test or a cell index to compute to be accepted. The numerator is below 2^24 (the CPU checks), so e() is exact in a float: the quotient is corrected by
 * its remainder as in the cell shader. The shader is cut to what a draw needs: P4_X_CONSTC (one colour for the rectangle: no colour weights), P4_X_TEX (textured),
 * P4_X_CONT (frame and camera copies sample at the pixel, not the cell), P4_X_NOALPHA (no alpha test: nothing discards, so the GPU can reject by depth before it shades),
 * P4_X_INT (the target is a whole multiple of the native cells: the cell of a pixel is floor(p/k)).
 * Only rectangles of one depth are drawn this way (the depth is the vertex's, exact in hardware). */
static const char kExactVertexSource[] =
    "layout(location=0) in vec4 aRect;\n"
    "layout(location=1) in vec4 aColor0;\n"
    "#ifndef P4_X_CONSTC\n"
    "layout(location=2) in vec4 aColor1;\n"
    "layout(location=3) in vec4 aColor2;\n"
    "layout(location=4) in vec4 aColor3;\n"
    "#endif\n"
    "#ifdef P4_X_TEX\n"
    "layout(location=5) in vec3 aUVQ0;\n"
    "layout(location=6) in vec3 aUVQ1;\n"
    "layout(location=7) in vec3 aUVQ2;\n"
    "layout(location=8) in vec3 aUVQ3;\n"
    "#endif\n"
    "layout(location=9) in vec4 aDepth;\n"
    "layout(location=10) in float aCellFlags;\n"
    "uniform vec2 uViewport;\n"
    "uniform vec2 uCellPhysical;\n"
    "uniform vec2 uCellNative;\n"
    "uniform vec4 uCanvas;\n"
    "flat out vec4 vColor0;\n"
    "#ifndef P4_X_CONSTC\n"
    "flat out vec4 vColor1, vColor2, vColor3;\n"
    "#endif\n"
    "#ifdef P4_X_TEX\n"
    "flat out vec3 vUVQ0, vUVQ1, vUVQ2, vUVQ3;\n"
    "#endif\n"
    "#ifdef P4_X_CONT\n"
    "flat out vec4 vCells;\n"
    "#endif\n"
    "#if !defined(P4_X_CONSTC) || defined(P4_X_TEX)\n"
    "flat out vec4 vRect;\n"
    "flat out vec2 vSize;\n"
    "flat out float vDiag;\n"
    "#endif\n"
    "/* the physical pixel edge of cell edge c: ceil((2*c*size - native)/(2*native)), exact (numerator and products below 2^24) */\n"
    "vec2 pixelEdge(vec2 c) {\n"
    "    vec2 numerator=2.0*c*uCellPhysical-uCellNative, denominator=2.0*uCellNative;\n"
    "    vec2 q=floor(numerator/denominator);\n"
    "    vec2 r=numerator-q*denominator;\n"
    "    q-=vec2(lessThan(r,vec2(0.0)));\n"
    "    q+=vec2(greaterThanEqual(r,denominator));\n"
    "    r=numerator-q*denominator;\n"
    "    return q+vec2(greaterThan(r,vec2(0.0)));\n"
    "}\n"
    "void main() {\n"
    "    vec4 cells;\n"
    "    if(uCellNative==uViewport && uCanvas==vec4(1.0,1.0,0.0,0.0)) cells=ceil(aRect);\n"
    "    else {\n"
    "        vec4 edges=aRect+vec4(0.5);\n"
    "#ifdef P4_TIE_BIAS\n"
    "        edges-=vec4(1.0/128.0);\n"
    "#endif\n"
    "        edges=(edges/uViewport.xyxy-vec4(0.5))*uCanvas.xyxy+vec4(0.5)+uCanvas.zwzw*vec4(0.5,-0.5,0.5,-0.5);\n"
    "        edges=edges*uCellNative.xyxy-vec4(0.5);\n"
    "        cells=ceil(edges);\n"
    "    }\n"
    "    /* an edge far outside the target covers the same pixels as one just outside it, and keeps the arithmetic exact */\n"
    "    cells=clamp(cells,vec4(-4.0),vec4(uCellNative+vec2(4.0),uCellNative+vec2(4.0)).xyxy*vec4(1.0));\n"
    "#ifdef P4_X_CONT\n"
    "    vCells=cells;\n"
    "#endif\n"
    "    vec2 corner=vec2(float(gl_VertexID&1), float(gl_VertexID>>1));\n"
    "    vec2 px=pixelEdge(mix(cells.xy, cells.zw, corner));\n"
    "#ifdef P4_X_OVER\n"
    "    /* An edge on the target's border moves one pixel outside it: the pixels the rectangle covers are the same (what lies outside the target is clipped), but no edge of the geometry\n"
    "     * sits on the border itself, where a GPU that snaps or clips an edge lying exactly on the viewport can leave the border row or column of a full-screen fade unwritten. */\n"
    "    px-=vec2(lessThanEqual(px,vec2(0.0)));\n"
    "    px+=vec2(greaterThanEqual(px,uCellPhysical));\n"
    "#endif\n"
    "    vColor0=aColor0/255.0;\n"
    "#ifndef P4_X_CONSTC\n"
    "    vColor1=aColor1/255.0; vColor2=aColor2/255.0; vColor3=aColor3/255.0;\n"
    "#endif\n"
    "#ifdef P4_X_TEX\n"
    "    vUVQ0=vec3(aUVQ0.xy*aUVQ0.z,aUVQ0.z); vUVQ1=vec3(aUVQ1.xy*aUVQ1.z,aUVQ1.z);\n"
    "    vUVQ2=vec3(aUVQ2.xy*aUVQ2.z,aUVQ2.z); vUVQ3=vec3(aUVQ3.xy*aUVQ3.z,aUVQ3.z);\n"
    "#endif\n"
    "#if !defined(P4_X_CONSTC) || defined(P4_X_TEX)\n"
    "    vRect=aRect;\n"
    "    vSize=aRect.zw-aRect.xy;\n"
    "    vDiag=float(int(aCellFlags)&1);\n"
    "#endif\n"
    "    float depth=(1.0-clamp(aDepth.x,0.0,65535.0)/65535.0)*0.999;\n"
    "    gl_Position=vec4(px.x/uCellPhysical.x*2.0-1.0, 1.0-px.y/uCellPhysical.y*2.0, depth*2.0-1.0, 1.0);\n"
    "}\n";

static const char kExactFragmentSource[] =
    "flat in vec4 vColor0;\n"
    "#ifndef P4_X_CONSTC\n"
    "flat in vec4 vColor1, vColor2, vColor3;\n"
    "#endif\n"
    "#ifdef P4_X_TEX\n"
    "flat in vec3 vUVQ0, vUVQ1, vUVQ2, vUVQ3;\n"
    "#endif\n"
    "#if !defined(P4_X_CONSTC) || defined(P4_X_TEX)\n"
    "flat in vec4 vRect;\n"
    "flat in vec2 vSize;\n"
    "flat in float vDiag;\n"
    "vec4 cellWeights(vec2 p) {\n"
    "    vec2 t=(p-vRect.xy)/vSize;\n"
    "    if(vDiag!=0.0) {\n"
    "        if(t.y<=t.x) return vec4(1.0-t.x,t.x-t.y,0.0,t.y);\n"
    "        return vec4(1.0-t.y,0.0,t.y-t.x,t.x);\n"
    "    }\n"
    "    if(t.x+t.y<=1.0) return vec4(1.0-t.x-t.y,t.x,t.y,0.0);\n"
    "    return vec4(0.0,1.0-t.y,1.0-t.x,t.x+t.y-1.0);\n"
    "}\n"
    "#endif\n"
    "uniform vec2 uCellPhysical;\n"
    "uniform vec2 uCellNative;\n"
    "uniform vec2 uCellInvK;\n"
    "uniform vec4 uCanvas;\n"
    "uniform vec2 uViewport;\n"
    "uniform vec2 uVirtualTextureSize;\n"
    "uniform sampler2D uTexture;\n"
    "uniform int uTextured;\n"
    "uniform int uBorder;\n"
    "#ifdef P4_X_CONT\n"
    "flat in vec4 vCells;\n"
    "uniform int uCellContinuousUV;\n"
    P4GL_CELL_SAMPLE_GLSL
    "#endif\n"
    "#ifndef P4_X_NOALPHA\n"
    "uniform int uAlphaFunc;\n"
    "uniform float uAlphaRef;\n"
    "uniform int uAlphaInvert;\n"
    "bool alphaPasses(float a) {\n"
    "    float t = p4GsAlpha(a);\n"
    "    if (uAlphaFunc == 8) return false;\n"
    "    if (uAlphaFunc == 2) return t < uAlphaRef;\n"
    "    if (uAlphaFunc == 3) return t <= uAlphaRef;\n"
    "    if (uAlphaFunc == 4) return t == uAlphaRef;\n"
    "    if (uAlphaFunc == 5) return t >= uAlphaRef;\n"
    "    if (uAlphaFunc == 6) return t > uAlphaRef;\n"
    "    if (uAlphaFunc == 7) return t != uAlphaRef;\n"
    "    return true;\n"
    "}\n"
    "#endif\n"
    "out vec4 fragColor;\n"
    "void main() {\n"
    "#if !defined(P4_X_CONSTC) || (defined(P4_X_TEX) && !defined(P4_X_CONT))\n"
    "#define P4_X_WEIGHTS\n"
    "#endif\n"
    "#if defined(P4_X_WEIGHTS) || defined(P4_X_CONT)\n"
    "    vec2 physical=vec2(gl_FragCoord.x,uCellPhysical.y-gl_FragCoord.y);\n"
    "    bool identity=uCanvas==vec4(1.0,1.0,0.0,0.0);\n"
    "#endif\n"
    "#ifdef P4_X_WEIGHTS\n"
    "#ifdef P4_X_INT\n"
    "    /* physical is a pixel centre (p+0.5), so the quotient is never near an integer: the cell is floor((p+0.5)/k) with any reciprocal of k */\n"
    "    vec2 cell=floor(physical*uCellInvK);\n"
    "#else\n"
    "    vec2 cell;\n"
    "    {\n"
    "        /* floor((2*pixel+1)*native/(2*size)) as in the cell shader: a float division corrected by its remainder (the numerator is below 2^24) */\n"
    "        vec2 numerator=(floor(physical)*2.0+vec2(1.0))*uCellNative, denominator=uCellPhysical*2.0;\n"
    "        vec2 quotient=floor(numerator/denominator);\n"
    "        vec2 remainder=numerator-quotient*denominator;\n"
    "        quotient-=vec2(lessThan(remainder,vec2(0.0)));\n"
    "        quotient+=vec2(greaterThanEqual(remainder,denominator));\n"
    "        cell=quotient;\n"
    "    }\n"
    "#endif\n"
    "    vec2 samplePoint=cell;\n"
    "    if(!identity || uCellNative!=uViewport) {\n"
    "        samplePoint=(cell+vec2(0.5))*uViewport/uCellNative;\n"
    "        if(!identity) samplePoint=(samplePoint-uViewport*0.5-uCanvas.zw*vec2(1.0,-1.0)*uViewport*0.5)/uCanvas.xy+uViewport*0.5;\n"
    "        samplePoint-=vec2(0.5);\n"
    "    }\n"
    "    vec4 weights=cellWeights(samplePoint);\n"
    "#endif\n"
    "#ifdef P4_X_CONSTC\n"
    "    vec4 c=vColor0;\n"
    "#else\n"
    "    vec4 c=vColor0*weights.x+vColor1*weights.y+vColor2*weights.z+vColor3*weights.w;\n"
    "#endif\n"
    "#ifdef P4_X_TEX\n"
    "    if (uTextured != 0) {\n"
    "#ifdef P4_X_CONT\n"
    "        vec2 p=physical*uViewport/uCellPhysical;\n"
    "        if(!identity) p=(p-uViewport*0.5-uCanvas.zw*vec2(1.0,-1.0)*uViewport*0.5)/uCanvas.xy+uViewport*0.5;\n"
    "        p-=vec2(0.5);\n"
    "        if(uCellContinuousUV==2) p=clamp(p, p4CellSample(vCells.xy), p4CellSample(vCells.zw-vec2(1.0)));\n"
    "        vec4 uvWeights=cellWeights(p);\n"
    "#else\n"
    "        vec4 uvWeights=weights;\n"
    "#endif\n"
    "        vec3 uvq=vUVQ0*uvWeights.x+vUVQ1*uvWeights.y+vUVQ2*uvWeights.z+vUVQ3*uvWeights.w;\n"
    "        vec2 texels = uVirtualTextureSize.x > 0.0 ? uVirtualTextureSize : vec2(textureSize(uTexture, 0));\n"
    "        uvq.xy += uvq.z / (texels * 64.0);\n"
    "        vec4 tx;\n"
    "        if (uBorder != 0) {\n"
    "            tx = p4SampleBorder(uTexture, uvq.xy / uvq.z, uBorder);\n"
    "        } else {\n"
    "            tx = textureProj(uTexture, uvq);\n"
    "        }\n"
    "        if (uTextured == 2) {\n"
    "            tx.a = 1.0;\n"
    "        }\n"
    "        c *= tx;\n"
    "    }\n"
    "#endif\n"
    "#ifndef P4_X_NOALPHA\n"
    "    if (uAlphaFunc != 0 && alphaPasses(c.a) == (uAlphaInvert != 0)) {\n"
    "        discard;\n"
    "    }\n"
    "#endif\n"
    "    c.a = p4GsAlphaOut(c.a);\n"
    "#ifdef P4_ROUND_BIAS\n"
    "    c.rgb = p4GsTruncate(c.rgb);\n"
    "#endif\n"
    "    fragColor = c;\n"
    "}\n";

/* DATE and AA1-line variants share the material/alpha-test fragment path. Line
 * expansion is compiled out of ordinary draws, including their vertex fetches. */
typedef struct ImProgram {
    GLuint program;
    GLint viewport;
    GLint canvas;
    GLint canvasClip;
    GLint pixelDensity;
    GLint virtualTextureSize;
    GLint cellPhysical;
    GLint cellNative;
    GLint cellContinuousUV;
    GLint cellInvK;
    GLint textured;
    GLint alphaFunc;
    GLint alphaRef;
    GLint alphaInvert;
    GLint sampler;
    GLint date;
    GLint border;
    GLint linePixelScale;
    GLint lineABE;
    GLint gsZf;
    GLint gsFix;
} ImProgram;

static ImProgram sZfProgs[96]; /* the same index as sProgs: the programs of the exact ADD/SUB (sGsZf != 0, no destination alpha test: that one has it in its own program) */
static ImProgram sProgs[96]; /* date | line << 1 | clip << 2 | rect cells << 3 | (cells with a varying depth) << 4; 32 + the exact-cell programs (select_program) */
static int sXTex, sXCont, sXNoAlpha, sXInt; /* what the draw in hand needs of an exact-cell program: textured, sampled at the pixel, no alpha test */
static int sXK[2];                   /* the whole multiple of native cells that the target is, for exact cells */
static GLuint sProgram;
static GLint sViewportLocation;
static GLint sCanvasLocation;
static GLint sCanvasClipLocation;
static GLint sPixelDensityLocation;
static GLint sVirtualTextureSizeLocation;
static GLint sCellPhysicalLocation;
static GLint sCellNativeLocation;
static GLint sCellContinuousUVLocation;
static GLint sCellInvKLocation;
static GLint sTexturedLocation;
static GLint sAlphaFuncLocation;
static GLint sAlphaRefLocation;
static GLint sAlphaInvertLocation;
static GLint sSamplerLocation;
static GLint sDateLocation;
static GLint sBorderLocation;
static GLint sLinePixelScaleLocation;
static GLint sLineABELocation;
static GLint sGsZfLocation;
static GLint sGsFixLocation;
static int sGsZf;  /* the draw in hand: 0 = the GL blend, 1 = exact ADD(As), 2 = SUB(As), 3 = ADD(FIX), 4 = SUB(FIX) (im2d_gs_blend; P4GL_GSBLEND_ZF_STMT, drawn with GL_ONE, GL_ONE) */
static int sGsFix; /* the ALPHA_1 FIX value, 0..255 */
static GLuint sDestTexture;
static int sDestW;
static int sDestH;
static GLuint sVao;
static GLuint sVbo;
static GLuint sEbo;
static GLuint sRingVao, sRingVaoBuffer; /* the vertex array of draws that read their vertices from the streaming ring (p4gl_ring.h), and the ring buffer it was made for */
static size_t sRingVaoBase;              /* the byte offset in the ring its attribute pointers hold: 0 for a draw of consecutive vertices (read from vertex `first`), the copy's for an indexed one */
static GLuint sLineVao;
static P4Sky2Vertex *sLineVertices;
static size_t sLineCapacity;
static int sReady;   /* set once the program and buffers exist */
static int sPrewarmKey = -1; /* the presentation mode whose variants im2d_prewarm built (-1: none yet) */
static int sFailed;  /* set after a failed setup; draws then fail without retrying */

/* TL, TR, BL, BR retain the authored diagonal and attributes. One instanced
 * envelope shades each native GS sample across its complete physical cell. */
typedef struct CellRect {
    float bounds[4], color[4][4], uvq[4][3], depth[4];
    float flags; /* diagonal TL-BR, constant Z, constant colour */
} CellRect;
typedef struct CellCandidate {
    float bounds[4];
    uint32_t corner[4];
    unsigned diagonal;
} CellCandidate;
typedef struct CellRun {
    int cells;
    uint32_t first, count;
} CellRun;
static CellRect *sCells;
static CellRun *sCellRuns;
static uint32_t *sCellIndices;
static size_t sCellCapacity, sCellRunCapacity, sCellIndexCapacity, sCellBase = SIZE_MAX;
static uint32_t sCellCount, sCellRunCount, sCellIndexCount;
static GLuint sCellVao, sCellVbo, sCellEbo;

typedef struct ImTextureState {
    int textured, border, continuous, nearest;
    float virtualWidth, virtualHeight;
} ImTextureState;

/* The draw in hand, for deciding which rectangles can use exact cells (kinds 3 and 4 of a CellRun): the pixel and cell edges must be exact in a float, and a
 * draw with a clipped canvas draws exactly only the rectangles that lie well inside the clip (the others keep the cell shader's per-fragment test). */
static struct {
    int ok, clip, textured, continuous, nearest;
    double viewport[2], native[2], canvas[4], bounds[4], area; /* area: physical pixels per virtual pixel squared */
} sCellCtx;
/* P4PC_IM2D_CELLSTATS=1: what the rectangles of the cell draws are (counts and physical pixels, printed every 4000 cell draws): by run kind, and the classes
 * a (one colour, untextured), b (one colour, NEAREST texture, planar coordinates), c (frame or camera copy, planar coordinates), d (the rest) */
static unsigned long long sStatCount[16], sStatArea[16];
static unsigned sStatDraws;
static int sStatOn = -1;

static void im2d_exact_context(int width, int height, int pw, int ph, int nw, int nh, const float canvas[4], const float bounds[4], int clip, const ImTextureState *texture)
{
    static int enabled = -1;

    if (enabled < 0) {
        enabled = p4gl_gl_feature("P4PC_IM2D_EXACT");
    }
    sCellCtx.ok = 0;
    sXK[0] = sXK[1] = 0;
    sXInt = 0;
    sCellCtx.textured = texture->textured != 0;
    sCellCtx.continuous = texture->continuous != 0;
    sCellCtx.nearest = texture->nearest != 0;
    sCellCtx.area = ((double)pw / (double)width) * ((double)ph / (double)height);
    sCellCtx.viewport[0] = width; sCellCtx.viewport[1] = height;
    /* the cell edges and pixel edges are exact in a float while 2 * (cells + 4) * pixels stays below 2^24 */
    if (!enabled || nw <= 0 || nh <= 0 || 2.0 * ((double)nw + 4.0) * (double)pw >= 16000000.0 || 2.0 * ((double)nh + 4.0) * (double)ph >= 16000000.0) {
        return;
    }
    sCellCtx.ok = 1;
    if (pw % nw == 0 && ph % nh == 0 && pw / nw <= 64 && ph / nh <= 64) {
        sXInt = 1;
        sXK[0] = pw / nw;
        sXK[1] = ph / nh;
    }
    sCellCtx.clip = clip;
    sCellCtx.viewport[0] = width; sCellCtx.viewport[1] = height;
    sCellCtx.native[0] = nw; sCellCtx.native[1] = nh;
    for (int i = 0; i < 4; i++) {
        sCellCtx.canvas[i] = canvas[i];
        sCellCtx.bounds[i] = bounds[i];
    }
}

static double ceil_d(double x)
{
    const long long i = (long long)x;

    return (double)i + ((double)i < x ? 1.0 : 0.0);
}

/* Whether every cell of the rectangle, with one cell to spare on each side (the vertex shader's float arithmetic and the tie bias may move an edge by one), has its
 * centre inside the canvas clip by a clear margin: then the clip test of the cell shader would discard nothing. */
static int cell_inside_clip(const float b[4])
{
    const double margin = 1e-4;
    const int identity = sCellCtx.canvas[0] == 1.0 && sCellCtx.canvas[1] == 1.0 && sCellCtx.canvas[2] == 0.0 && sCellCtx.canvas[3] == 0.0;
    double c[4];

    if (sCellCtx.native[0] == sCellCtx.viewport[0] && sCellCtx.native[1] == sCellCtx.viewport[1] && identity) {
        for (int i = 0; i < 4; i++) c[i] = ceil_d(b[i]);
    } else {
        for (int i = 0; i < 4; i++) {
            const int y = i & 1;
            const double offset = y ? -0.5 * sCellCtx.canvas[3] : 0.5 * sCellCtx.canvas[2];
            const double e = ((b[i] + 0.5) / sCellCtx.viewport[y] - 0.5) * sCellCtx.canvas[y] + 0.5 + offset;

            c[i] = ceil_d(e * sCellCtx.native[y] - 0.5);
        }
    }
    for (int i = 0; i < 2; i++) {
        const double x = ((i ? c[2] : c[0] - 1.0) + 0.5) / sCellCtx.native[0] * 2.0 - 1.0;
        const double y = 1.0 - ((i ? c[3] : c[1] - 1.0) + 0.5) / sCellCtx.native[1] * 2.0;

        if (!(x >= sCellCtx.bounds[0] + margin && x < sCellCtx.bounds[2] - margin)) return 0;
        if (!(y >= sCellCtx.bounds[1] + margin && y < sCellCtx.bounds[3] - margin)) return 0;
    }
    return 1;
}

static void cell_triangle(GLenum mode, const uint16_t *indices, uint32_t triangle, uint32_t out[3])
{
    if (mode == GL_TRIANGLES) {
        out[0] = triangle * 3; out[1] = out[0] + 1; out[2] = out[0] + 2;
    } else if (mode == GL_TRIANGLE_FAN) {
        out[0] = 0; out[1] = triangle + 1; out[2] = triangle + 2;
    } else {
        out[0] = triangle; out[1] = triangle + 1; out[2] = triangle + 2;
    }
    if (indices) for (unsigned i = 0; i < 3; i++) out[i] = indices[out[i]];
}

static int cell_same_attributes(const P4Sky2Vertex *a, const P4Sky2Vertex *b)
{
    const float aq = a->recipZ > 0 ? a->recipZ : 1, bq = b->recipZ > 0 ? b->recipZ : 1;
    return a->z == b->z && a->u == b->u && a->v == b->v && aq == bq &&
           a->r == b->r && a->g == b->g && a->b == b->b && a->a == b->a;
}

static int cell_rectangle(GLenum mode, const P4Sky2Vertex *vertices, const uint16_t *indices,
                          uint32_t triangle, CellCandidate *out)
{
    uint32_t refs[6], masks[2] = {0, 0}, seen = 0;
    float x[6], y[6];
    cell_triangle(mode, indices, triangle, refs);
    cell_triangle(mode, indices, triangle + 1, refs + 3);
    for (unsigned i = 0; i < 6; i++) {
        x[i] = floorf(vertices[refs[i]].x * 16.0f) / 16.0f;
        y[i] = floorf(vertices[refs[i]].y * 16.0f) / 16.0f;
        if (i == 0) {
            out->bounds[0] = out->bounds[2] = x[i];
            out->bounds[1] = out->bounds[3] = y[i];
        } else {
            if (x[i] < out->bounds[0]) out->bounds[0] = x[i];
            if (y[i] < out->bounds[1]) out->bounds[1] = y[i];
            if (x[i] > out->bounds[2]) out->bounds[2] = x[i];
            if (y[i] > out->bounds[3]) out->bounds[3] = y[i];
        }
    }
    if (!(out->bounds[0] < out->bounds[2] && out->bounds[1] < out->bounds[3])) return 0;
    for (unsigned i = 0; i < 6; i++) {
        unsigned corner, bit;
        if ((x[i] != out->bounds[0] && x[i] != out->bounds[2]) ||
            (y[i] != out->bounds[1] && y[i] != out->bounds[3])) return 0;
        corner = (x[i] == out->bounds[2]) | ((y[i] == out->bounds[3]) << 1);
        bit = 1u << corner;
        if (masks[i / 3] & bit) return 0;
        masks[i / 3] |= bit;
        if (seen & bit) {
            if (!cell_same_attributes(&vertices[refs[i]], &vertices[out->corner[corner]])) return 0;
        } else {
            out->corner[corner] = refs[i];
            seen |= bit;
        }
    }
    if (seen != 15 || ((masks[0] & masks[1]) != 6 && (masks[0] & masks[1]) != 9)) return 0;
    out->diagonal = (masks[0] & masks[1]) == 9;
    return 1;
}

static void *cell_grow(void *buffer, size_t *capacity, size_t needed, size_t elementSize)
{
    const size_t maximum = (size_t)PTRDIFF_MAX / elementSize;
    size_t next = *capacity ? *capacity : 16;
    void *grown;
    if (needed <= *capacity) return buffer;
    if (needed > maximum) return NULL;
    while (next < needed) {
        if (next > maximum / 2) { next = needed; break; }
        next *= 2;
    }
    grown = realloc(buffer, next * elementSize);
    if (grown) *capacity = next;
    return grown;
}

static int cell_run(int cells, uint32_t first, uint32_t count)
{
    if (sCellRunCount && sCellRuns[sCellRunCount - 1].cells == cells) {
        sCellRuns[sCellRunCount - 1].count += count;
    } else {
        CellRun *grown = cell_grow(sCellRuns, &sCellRunCapacity, (size_t)sCellRunCount + 1, sizeof *grown);
        if (!grown) return 0;
        sCellRuns = grown;
        sCellRuns[sCellRunCount++] = (CellRun){cells, first, count};
    }
    return 1;
}

/* The four corners (top left, top right, bottom left, bottom right) have texture coordinates that depend on x for u and on y for v alone, and one q. */
static int cell_planar(const CellRect *r)
{
    return r->uvq[0][0] == r->uvq[2][0] && r->uvq[1][0] == r->uvq[3][0] && r->uvq[0][1] == r->uvq[1][1] && r->uvq[2][1] == r->uvq[3][1] &&
           r->uvq[0][2] == r->uvq[1][2] && r->uvq[0][2] == r->uvq[2][2] && r->uvq[0][2] == r->uvq[3][2];
}

static int cell_append_rect(const P4Sky2Vertex *vertices, const CellCandidate *candidate)
{
    CellRect *grown = cell_grow(sCells, &sCellCapacity, (size_t)sCellCount + 1, sizeof *grown);
    CellRect *rect;
    unsigned flags = candidate->diagonal | 6u;
    if (!grown) return 0;
    sCells = grown;
    rect = &sCells[sCellCount];
    memcpy(rect->bounds, candidate->bounds, sizeof rect->bounds);
    for (unsigned i = 0; i < 4; i++) {
        const P4Sky2Vertex *v = &vertices[candidate->corner[i]];
        rect->depth[i] = v->z;
        rect->color[i][0] = v->r; rect->color[i][1] = v->g;
        rect->color[i][2] = v->b; rect->color[i][3] = v->a;
        rect->uvq[i][0] = v->u; rect->uvq[i][1] = v->v;
        rect->uvq[i][2] = v->recipZ > 0 ? v->recipZ : 1;
        if (i) {
            if (rect->depth[i] != rect->depth[0]) flags &= ~2u;
            if (v->r != rect->color[0][0] || v->g != rect->color[0][1] ||
                v->b != rect->color[0][2] || v->a != rect->color[0][3]) flags &= ~4u;
        }
    }
    rect->flags = (float)flags;
    {
        /* 1: one depth for the whole rectangle (the hardware depth is exact), 2: a depth that varies (the shader writes it); 3 and 4: one depth too, at a target that is a whole
         * multiple of the native cells and (with a clipped canvas) inside the clip: the quad is the exact block of pixels, with one colour (3) or four (4) */
        int kind = (flags & 2u) != 0 ? 1 : 2;

        if (kind == 1 && sCellCtx.ok && (!sCellCtx.clip || cell_inside_clip(rect->bounds))) {
            kind = (flags & 4u) != 0 ? 3 : 4;
        }
        if (!cell_run(kind, sCellCount, 1)) return 0;
        if (sStatOn > 0) {
            const double area = (double)(rect->bounds[2] - rect->bounds[0]) * (double)(rect->bounds[3] - rect->bounds[1]) * sCellCtx.area;
            const int cc = (flags & 4u) != 0, planar = cell_planar(rect);
            const int cls = kind == 2 ? 12 : !sCellCtx.textured ? (cc ? 8 : 11) : sCellCtx.continuous ? (planar ? 10 : 15) : (cc && planar && sCellCtx.nearest ? 9 : sCellCtx.nearest ? 13 : 14);

            sStatCount[kind] += 1; sStatArea[kind] += (unsigned long long)area;
            sStatCount[cls] += 1; sStatArea[cls] += (unsigned long long)area;
        }
    }
    sCellCount++;
    return 1;
}

static int cell_append_triangle(GLenum mode, const uint16_t *indices, uint32_t triangle)
{
    uint32_t *grown;
    if (sCellIndexCount > INT_MAX - 3) return 0;
    grown = cell_grow(sCellIndices, &sCellIndexCapacity, (size_t)sCellIndexCount + 3, sizeof *grown);
    if (!grown) return 0;
    sCellIndices = grown;
    cell_triangle(mode, indices, triangle, &sCellIndices[sCellIndexCount]);
    if (!cell_run(0, sCellIndexCount, 3)) return 0;
    sCellIndexCount += 3;
    return 1;
}

/* No allocation/upload when a draw has no rectangles. Keep source ordering for
 * mixed lists/strips/fans, and the original draw-log/skip identity. */
static int cell_build(GLenum mode, const P4Sky2Vertex *vertices, const uint16_t *indices, uint32_t count)
{
    const uint32_t triangles = mode == GL_TRIANGLES ? count / 3 : count > 2 ? count - 2 : 0;
    uint32_t first = 0, triangle;
    CellCandidate candidate;
    while (first + 1 < triangles && !cell_rectangle(mode, vertices, indices, first, &candidate)) first++;
    if (first + 1 >= triangles) return 0;
    sCellCount = sCellRunCount = sCellIndexCount = 0;
    for (triangle = 0; triangle < first; triangle++)
        if (!cell_append_triangle(mode, indices, triangle)) goto failed;
    if (!cell_append_rect(vertices, &candidate)) goto failed;
    for (triangle = first + 2; triangle < triangles;) {
        if (triangle + 1 < triangles && cell_rectangle(mode, vertices, indices, triangle, &candidate)) {
            if (!cell_append_rect(vertices, &candidate)) goto failed;
            triangle += 2;
        } else {
            if (!cell_append_triangle(mode, indices, triangle++)) goto failed;
        }
    }
    return 1;
failed:
    fprintf(stderr, "p4gl: cannot allocate logical-cell rectangle transport\n");
    return -1;
}

static void cell_bind(uint32_t first)
{
    static const GLint sizes[11] = {4,4,4,4,4,3,3,3,3,4,1};
    static const size_t offsets[11] = {
        offsetof(CellRect, bounds), offsetof(CellRect, color[0]), offsetof(CellRect, color[1]),
        offsetof(CellRect, color[2]), offsetof(CellRect, color[3]), offsetof(CellRect, uvq[0]),
        offsetof(CellRect, uvq[1]), offsetof(CellRect, uvq[2]), offsetof(CellRect, uvq[3]),
        offsetof(CellRect, depth), offsetof(CellRect, flags)
    };
    if (!sCellVao) {
        p4gl_glGenVertexArrays(1, &sCellVao);
        p4gl_glGenBuffers(1, &sCellVbo);
        p4gl_glGenBuffers(1, &sCellEbo);
        p4gl_glBindVertexArray(sCellVao);
        for (GLuint i = 0; i < 11; i++) {
            p4gl_glEnableVertexAttribArray(i);
            p4gl_glVertexAttribDivisor(i, 1);
        }
    } else p4gl_glBindVertexArray(sCellVao);
    p4gl_glBindBuffer(GL_ARRAY_BUFFER, sCellVbo);
    if (sCellBase != first) {
        for (GLuint i = 0; i < 11; i++)
            p4gl_glVertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, sizeof(CellRect),
                                      (const void *)((size_t)first * sizeof(CellRect) + offsets[i]));
        sCellBase = first;
    }
}

/* Whether the exact-cell vertex shader moves an edge on the target's border one pixel outside it (P4PC_IM2D_OVERCOVER=0 keeps the edge on the border). */
static int overcover_on(void)
{
    static int v = -1;

    if (v < 0) {
        v = p4gl_gl_feature("P4PC_IM2D_OVERCOVER");
    }
    return v;
}

/* The stage's source with the defines of its feature set in front, in memory the caller frees (NULL when there is none). */
static char *stage_text(const char *source, int features, int fragDepth, int exact)
{
    static const char *const defines[] = {
        "", "#define P4_AA_LINE\n", "#define P4_CANVAS_CLIP\n",
        "#define P4_AA_LINE\n#define P4_CANVAS_CLIP\n",
        "#define P4_RECT_CELLS\n", "#define P4_RECT_CELLS\n#define P4_AA_LINE\n",
        "#define P4_RECT_CELLS\n#define P4_CANVAS_CLIP\n",
        "#define P4_RECT_CELLS\n#define P4_CANVAS_CLIP\n#define P4_AA_LINE\n"
    };
    char *combined;
    static const char kFragDepth[] = "#define P4_CELL_FRAGDEPTH\n";
    static const char *const kExact[6] = {"#define P4_X_CONSTC\n", "#define P4_X_TEX\n", "#define P4_X_CONT\n", "#define P4_X_NOALPHA\n", "", "#define P4_X_INT\n"};
    const size_t featureLength = strlen(defines[features]), depthLength = fragDepth ? sizeof kFragDepth - 1 : 0, length = strlen(source) + 1;
    size_t exactLength = 0, at;
    static const char kOver[] = "#define P4_X_OVER\n";

    for (int i = 0; i < 6; i++) {
        if ((exact & 16) && (exact & (1 << i))) exactLength += strlen(kExact[i]);
    }
    combined = malloc(featureLength + depthLength + exactLength + sizeof kOver + length);
    if (combined == NULL) {
        return NULL;
    }
    memcpy(combined, defines[features], featureLength);
    if (fragDepth) memcpy(combined + featureLength, kFragDepth, depthLength);
    at = featureLength + depthLength;
    for (int i = 0; i < 6; i++) {
        if ((exact & 16) && (exact & (1 << i))) {
            const size_t n = strlen(kExact[i]);

            memcpy(combined + at, kExact[i], n);
            at += n;
        }
    }
    if ((exact & 16) && overcover_on()) {
        memcpy(combined + at, kOver, sizeof kOver - 1);
        at += sizeof kOver - 1;
    }
    memcpy(combined + at, source, length);
    return combined;
}

/* Builds (or loads from the binary cache) the program of these two stage texts and finds its uniforms. */
static int link_program(const char *vertexText, const char *fragmentText, const char *what, ImProgram *out)
{
    GLint destLocation;

    out->program = p4gl_gl_build_program(vertexText, fragmentText, what);
    if (out->program == 0) {
        return 0;
    }
    {
        /* all of the program's uniforms in one round trip to the render thread (each lookup waited for it: 18 waits per variant) */
        static const char *const kNames[] = {"uViewport", "uCanvas", "uPixelDensity", "uVirtualTextureSize", "uCellPhysical", "uCellNative",
                                             "uCellContinuousUV", "uTextured", "uAlphaFunc", "uAlphaRef", "uAlphaInvert", "uTexture", "uDate",
                                             "uBorder", "uLinePixelScale", "uLineABE", "uDest", "uCanvasClip", "uCellInvK", "uGsZf", "uGsFix"};
        GLint loc[sizeof kNames / sizeof kNames[0]];

        p4gl_gl_uniform_locations(out->program, (int)(sizeof kNames / sizeof kNames[0]), kNames, loc);
        out->viewport = loc[0];
        out->canvas = loc[1];
        out->pixelDensity = loc[2];
        out->virtualTextureSize = loc[3];
        out->cellPhysical = loc[4];
        out->cellNative = loc[5];
        out->cellContinuousUV = loc[6];
        out->textured = loc[7];
        out->alphaFunc = loc[8];
        out->alphaRef = loc[9];
        out->alphaInvert = loc[10];
        out->sampler = loc[11];
        out->date = loc[12];
        out->border = loc[13];
        out->linePixelScale = loc[14];
        out->lineABE = loc[15];
        out->canvasClip = loc[17];
        out->cellInvK = loc[18];
        out->gsZf = loc[19];
        out->gsFix = loc[20];
        destLocation = loc[16];
    }
    p4gl_glUseProgram(out->program);
    p4gl_glUniform1i(out->sampler, 0);
    if (out->date >= 0) {
        p4gl_glUniform1i(destLocation, 1);
    }
    return 1;
}

static int build_variant_program(ImProgram *out, int date, int line, int clip, int cells, int zf);
static int im2d_zf_on(void);

static int sZfBroken; /* the driver refused a program of the exact ADD/SUB: the GL blend serves from here on */

static ImProgram *program_slot(ImProgram *table, int date, int line, int clip, int cells)
{
    return cells >= 3 ? &table[32 + (date != 0) + ((cells - 3) << 1) + (sXTex << 2) + (sXCont << 3) + (sXNoAlpha << 4) + (sXInt << 5)]
                      : &table[(date != 0) | ((line != 0) << 1) | ((clip != 0) << 2) | ((cells != 0) << 3) | ((cells == 2) << 4)];
}

static int select_program(int date, int line, int clip, int cells)
{
    int zf = sGsZf != 0 && !date; /* a destination alpha test draw has the exact ADD/SUB in its own program */
    ImProgram *p = program_slot(zf ? sZfProgs : sProgs, date, line, clip, cells);

    if (zf && p->program == 0 && (sFailed || !build_variant_program(p, date, line, clip, cells, 1))) {
        sZfBroken = 1;
        sGsZf = 0;
        zf = 0;
        p4gl_sky_apply_blend(); /* the draw's blend was set up for the exact program: back to the game's own */
        p = program_slot(sProgs, date, line, clip, cells);
    }
    if (!zf && (clip || cells) && p->program == 0) {
        if (sFailed || !build_variant_program(p, date, line, clip, cells, 0)) {
            sFailed = 1;
            return 0;
        }
    }

    sProgram = p->program;
    sViewportLocation = p->viewport;
    sCanvasLocation = p->canvas;
    sCanvasClipLocation = p->canvasClip;
    sPixelDensityLocation = p->pixelDensity;
    sVirtualTextureSizeLocation = p->virtualTextureSize;
    sCellPhysicalLocation = p->cellPhysical;
    sCellNativeLocation = p->cellNative;
    sCellContinuousUVLocation = p->cellContinuousUV;
    sCellInvKLocation = p->cellInvK;
    sTexturedLocation = p->textured;
    sAlphaFuncLocation = p->alphaFunc;
    sAlphaRefLocation = p->alphaRef;
    sAlphaInvertLocation = p->alphaInvert;
    sSamplerLocation = p->sampler;
    sDateLocation = p->date;
    sBorderLocation = p->border;
    sLinePixelScaleLocation = p->linePixelScale;
    sLineABELocation = p->lineABE;
    sGsZfLocation = p->gsZf;
    sGsFixLocation = p->gsFix;
    return 1;
}

/* The fragment source with the destination alpha test added: the frame buffer's alpha MSB (GS alpha 0x80 is 1.0 here) must
 * equal DATM, read from a copy of the target on texture unit 1. With zf the program also has the exact ADD/SUB (P4GL_GSBLEND_ZF_STMT, uGsZf: Izanagi's order, the test
 * before the colour is finished); without it the text is the one this function always made. */
static char *date_fragment_source(const char *base, int zf)
{
    static const char kUniforms[] = "uniform int uTextured;\nuniform sampler2D uDest;\nuniform int uDate;\n";
    static const char kZfUniforms[] = "uniform int uGsZf;\nuniform int uGsFix;\n";
    static const char kTest[] =
        "    if (uDate != 0) {\n"
        "        bool set = texelFetch(uDest, ivec2(gl_FragCoord.xy), 0).a >= (254.5 / 255.0);\n"
        "        if (set != (uDate == 2)) {\n"
        "            discard;\n"
        "        }\n"
        "    }\n";
    static const char kPlainTail[] = "    fragColor = c;\n";
    const char *u = strstr(base, "uniform int uTextured;\n");
    const char *f = strstr(base, zf ? P4GL_GSBLEND_FETCH_TRUNC : kPlainTail);
    const size_t fLength = zf ? sizeof P4GL_GSBLEND_FETCH_TRUNC - 1 : sizeof kPlainTail - 1;
    char *out;
    size_t n;

    if (u == NULL || f == NULL || u > f) {
        return NULL;
    }
    n = strlen(base) + sizeof kUniforms + sizeof kZfUniforms + sizeof kTest + sizeof P4GL_GSBLEND_ZF_STMT + sizeof kPlainTail;
    out = malloc(n);
    if (out == NULL) {
        return NULL;
    }
    snprintf(out, n, "%.*s%s%s%.*s%s%s", (int)(u - base), base, kUniforms, zf ? kZfUniforms : "",
             (int)(f - (u + strlen("uniform int uTextured;\n"))), u + strlen("uniform int uTextured;\n"), kTest, zf ? P4GL_GSBLEND_ZF_STMT : kPlainTail);
    {
        /* the tail after the replaced statement */
        size_t have = strlen(out);

        snprintf(out + have, n - have, "%s", f + fLength);
    }
    return out;
}

/* The fragment source of the exact ADD/SUB without the destination alpha test: P4GL_GSBLEND_ZF_STMT in place of the last statement. */
static char *zf_fragment_source(const char *base)
{
    static const char kOut[] = "out vec4 fragColor;\n";
    static const char kZfUniforms[] = "uniform int uGsZf;\nuniform int uGsFix;\n";
    const char *o = strstr(base, kOut);
    const char *t = strstr(base, P4GL_GSBLEND_FETCH_TRUNC);
    char *out;
    size_t n;

    if (o == NULL || t == NULL || o > t) {
        return NULL;
    }
    n = strlen(base) + sizeof kZfUniforms + sizeof P4GL_GSBLEND_ZF_STMT + 16u;
    out = malloc(n);
    if (out == NULL) {
        return NULL;
    }
    snprintf(out, n, "%.*s%s%.*s%s", (int)(o - base), base, kZfUniforms, (int)(t - o), o, P4GL_GSBLEND_ZF_STMT);
    {
        size_t have = strlen(out);

        snprintf(out + have, n - have, "%s", t + sizeof P4GL_GSBLEND_FETCH_TRUNC - 1);
    }
    return out;
}

/* Native programs stay unchanged; clipped/cell variants are compiled on demand. zf: the program of the exact ADD/SUB (no destination alpha test). */
static int build_variant_program(ImProgram *out, int date, int line, int clip, int cells, int zf)
{
    const char *base = cells >= 3 ? kExactFragmentSource : kImFragmentSource;
    char *dateSource = date ? date_fragment_source(base, im2d_zf_on()) : zf ? zf_fragment_source(base) : NULL;
    const int features = cells >= 3 ? 0 : (line ? 1 : 0) | (clip ? 2 : 0) | (cells ? 4 : 0);
    const int exact = cells >= 3 ? 16 | (cells == 3) | (sXTex << 1) | (sXCont << 2) | (sXNoAlpha << 3) | (sXInt << 5) : 0;
    char *vertex, *fragment;
    int ok;

    if ((date || zf) && dateSource == NULL) return 0;
    vertex = stage_text(cells >= 3 ? kExactVertexSource : cells ? kCellVertexSource : kImVertexSource, features, 0, exact);
    fragment = stage_text(date || zf ? dateSource : base, features, cells == 2, exact);
    free(dateSource);
    ok = vertex != NULL && fragment != NULL &&
         link_program(vertex, fragment, cells >= 3 ? "Im2D exact cells" : features == 0 ? "Im2D" : (features & 2) ? "Im2D clipped canvas" : "Im2D AA1 line", out);
    free(vertex);
    free(fragment);
    if (!ok && out->program != 0) {
        p4gl_glDeleteProgram(out->program);
        out->program = 0;
    }
    return ok;
}

/* The clipped-canvas and rect-cell variants are what the UI draws in a widescreen or scaled presentation, and they used to be compiled the first time a draw needed one, in the
 * middle of play (20 to 150 ms on a cold program cache, a driver call each on a binary cache hit, and the uniform lookups behind them). The presentation mode decides which
 * can occur (a non-4:3 aspect: the clipped canvas; a target of other pixels than the native cells: rect cells), so the first draw in a mode builds them together, at boot,
 * where nobody sees a hitch. P4PC_IM2D_PREWARM=0 leaves them lazy. */
static void im2d_prewarm(int pw, int ph, int nw, int nh)
{
    static int sPrewarmOn = -1;
    const int clipPossible = p4gl_aspect_width() != 1.0f;
    const int cellsPossible = pw != nw || ph != nh;
    const int key = clipPossible | (cellsPossible << 1);

    if (key == sPrewarmKey) {
        return;
    }
    sPrewarmKey = key;
    if (sPrewarmOn < 0) {
        sPrewarmOn = p4gl_gl_feature("P4PC_IM2D_PREWARM");
    }
    if (!sPrewarmOn || key == 0 || sFailed) {
        return;
    }
    for (int date = 0; date < 2; date++) {
        for (int cells = 0; cells <= (cellsPossible ? 2 : 0); cells++) {
            for (int clip = 0; clip <= clipPossible; clip++) {
                ImProgram *p = &sProgs[date | (clip << 2) | ((cells != 0) << 3) | ((cells == 2) << 4)];

                if ((clip || cells) && p->program == 0) {
                    build_variant_program(p, date, 0, clip, cells, 0);
                }
                if (date == 0 && im2d_zf_on() && !sZfBroken) {
                    ImProgram *z = &sZfProgs[(clip << 2) | ((cells != 0) << 3) | ((cells == 2) << 4)];

                    if (z->program == 0 && !build_variant_program(z, 0, 0, clip, cells, 1)) {
                        sZfBroken = 1;
                    }
                }
            }
        }
        if (clipPossible) {
            ImProgram *p = &sProgs[date | 2 | 4];

            if (p->program == 0) {
                build_variant_program(p, date, 1, 1, 0, 0);
            }
        }
    }
}

/* Builds the Im2D program and its VAO/VBO/EBO on first use. Needs the GL context current. */
static int im2d_init(void)
{
    if (sReady) {
        return 1;
    }
    if (sFailed) {
        return 0;
    }

    /* the four native programs: plain, destination-alpha test, AA1 line, both (sProgs is indexed by date | line << 1) */
    if (!build_variant_program(&sProgs[0], 0, 0, 0, 0, 0) || !build_variant_program(&sProgs[1], 1, 0, 0, 0, 0) || !build_variant_program(&sProgs[2], 0, 1, 0, 0, 0) ||
        !build_variant_program(&sProgs[3], 1, 1, 0, 0, 0)) {
        sFailed = 1;
        p4gl_core_program_failed("2D drawing");
        return 0;
    }
    if (im2d_zf_on() && !build_variant_program(&sZfProgs[0], 0, 0, 0, 0, 1)) {
        sZfBroken = 1; /* the exact ADD/SUB is built with the others, not in the middle of play */
    }
    select_program(0, 0, 0, 0);

    p4gl_glGenVertexArrays(1, &sVao);
    p4gl_glGenBuffers(1, &sVbo);
    p4gl_glGenBuffers(1, &sEbo);
    p4gl_glBindVertexArray(sVao);
    p4gl_glBindBuffer(GL_ARRAY_BUFFER, sVbo);
    p4gl_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sEbo);
    p4gl_glEnableVertexAttribArray(0);
    p4gl_glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(P4Sky2Vertex),
                               (const void *)offsetof(P4Sky2Vertex, x));
    p4gl_glEnableVertexAttribArray(1);
    p4gl_glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(P4Sky2Vertex),
                               (const void *)offsetof(P4Sky2Vertex, r));
    p4gl_glEnableVertexAttribArray(2);
    p4gl_glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(P4Sky2Vertex),
                               (const void *)offsetof(P4Sky2Vertex, u));
    p4gl_glEnableVertexAttribArray(3);
    p4gl_glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(P4Sky2Vertex),
                               (const void *)offsetof(P4Sky2Vertex, recipZ));

    /* Divisors belong to this separate VAO; ordinary triangle draws retain divisor zero. */
    p4gl_glGenVertexArrays(1, &sLineVao);
    p4gl_glBindVertexArray(sLineVao);
    p4gl_glBindBuffer(GL_ARRAY_BUFFER, sVbo);
    for (GLuint attribute = 0; attribute < 8; attribute++) {
        p4gl_glEnableVertexAttribArray(attribute);
        p4gl_glVertexAttribDivisor(attribute, 1);
    }

    sReady = 1;
    return 1;
}

/* Maps an RwPrimitiveType to a GL mode. Returns 0 for types Im2D does not draw here
 * (POINTLIST and NAPRIMTYPE). */
/* RwTextureAddressMode (decomp/include/rw/sky2/rwplcore.h:5385-5393) to a GL wrap mode.
 * Unset (native, 0) is wrap, the RenderWare default. The border colour is not set, so border
 * takes GL's default transparent black. A context with no GL_CLAMP_TO_BORDER (OpenGL ES 3.0 without
 * GL_EXT_texture_border_clamp, p4gl_gl_border_native) samples such a texture clamped to the edge and the
 * fragment shader does the border itself: p4gl_texture_border_mode gives it the mode (p4SampleBorder in p4gl_gl.c). */
static GLint address_mode(uint32_t mode)
{
    switch (mode) {
    case 2:
        return GL_MIRRORED_REPEAT;
    case 3:
        return GL_CLAMP_TO_EDGE;
    case 4:
        return GL_CLAMP_TO_BORDER;
    default:
        return GL_REPEAT;
    }
}

/* RwTextureFilterMode (rwplcore.h:5306-5316) to a GL filter. The device keeps one mip level,
 * so the mip modes fall back to linear. Unset is linear, the RenderWare default. */
static GLint filter_mode(uint32_t mode)
{
    return mode == 1 ? GL_NEAREST : GL_LINEAR;
}

/* P4PC_GS_TEX_EXACT=1 (off by default): every bilinear textured draw filters in the fragment shader as the GS does (p4SampleBorder, mode bit 32: the
 * position in 1/16 texel, 4-bit weights, whole 8-bit texels and a flooring shift, in fp32), where a GPU's GL_LINEAR weighs with fewer bits and rounds.
 * The cost is the four texture taps (textureGather on ES 3.1/GL 4.0, else four texelFetch). */
static int tex_exact_on(void)
{
    return p4gl_gl_tex_exact();
}

static int sBorderMode;
static int sBorderAddressing; /* the bound texture reads transparent black outside its image (hardware or emulated border addressing) */
static uint32_t sBoundSampler; /* the filter and address modes the last bind set, packed as RwTexture.filterAddressing */

/* Wrap code of a RwTextureAddressMode for p4SampleBorder: 0 repeat, 1 mirror, 2 clamp to edge, 3 border. */
static int border_code(uint32_t mode)
{
    return mode == 2u ? 1 : mode == 3u ? 2 : mode == 4u ? 3 : 0;
}

/* The p4SampleBorder mode (the shader's uBorder) of the texture the last p4gl_texture_bind bound, 0 when the hardware samples it. */
int p4gl_texture_border_mode(void)
{
    return sBorderMode;
}

int p4gl_texture_samples_border(void)
{
    return sBorderAddressing;
}

uint32_t p4gl_texture_bound_sampler(void)
{
    return sBoundSampler;
}

/* Atomics take the sampler from RwTexture.filterAddressing, not the immediate-mode
 * render states left by a previous sprite. Both paths share the GL/border setup. */
int p4gl_texture_bind_sampler(uint32_t rasterValue, uint32_t sampler)
{
    const uint32_t resolved = p4gl_texture_sampler(rasterValue, sampler);
    const uint32_t addressU = (resolved >> 8) & 15u;
    const uint32_t addressV = (resolved >> 12) & 15u;
    const uint32_t filter = resolved & 255u;
    GLuint texture;

    texture = p4gl_raster_texture((const P4RwRaster *)P4_G2H(rasterValue));
    if (texture == 0) {
        return 0;
    }

    sBorderMode = 0;
    sBorderAddressing = addressU == 4u || addressV == 4u;
    sBoundSampler = filter | (addressU << 8) | (addressV << 12);
    p4gl_glBindTexture(GL_TEXTURE_2D, texture);
    {
        const int exact = tex_exact_on() && filter_mode(filter) == GL_LINEAR;
        const int emulate = (addressU == 4u || addressV == 4u) && !p4gl_gl_border_native();
        const int gather = exact && !emulate && p4gl_gl_tex_gather(); /* the sampler's own wrap serves the four textureGather taps */

        if (gather) {
            sBorderMode = 16 | 32 | 64;
            p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, address_mode(addressU));
            p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, address_mode(addressV));
        } else if (emulate || exact) {
            static int told;

            if (!told && (addressU == 4u || addressV == 4u)) {
                fprintf(stderr, "p4gl: texture border addressing, emulated in the shader\n");
                told = 1;
            }
            sBorderMode = border_code(addressU) | (border_code(addressV) << 2) |
                          (filter_mode(filter) == GL_LINEAR ? 16 : 0) | (exact ? 32 : 0);
            p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        } else {
            p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, address_mode(addressU));
            p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, address_mode(addressV));
        }
    }
    {
        GLint minFilter = filter_mode(filter);
        /* a texture pack image has mip levels (p4gl_texpack.c): minify it through them */
        if (p4gl_texpack_on && minFilter == GL_LINEAR && p4gl_raster_replaced((const P4RwRaster *)P4_G2H(rasterValue))) {
            minFilter = 0x2703; /* GL_LINEAR_MIPMAP_LINEAR */
        }
        p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minFilter);
    }
    p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter_mode(filter));
    return 1;
}

/* Immediate-mode draws retain the game's address and filter render states. */
int p4gl_texture_bind(uint32_t rasterValue)
{
    return p4gl_texture_bind_sampler(rasterValue, p4gl_im_sampler(rasterValue));
}


/* Binds the raster that TEXTURERASTER names, with its addressing and filter. A zero raster
 * draws untextured. Returns 0 when the named raster has no GL texture yet. */
static int im2d_prepare_texture(ImTextureState *out)
{
    uint32_t rasterValue = p4gl_render_state(P4GL_RS_TEXTURERASTER);
    *out = (ImTextureState){0};
    if (rasterValue == 0) return 1;
    if (!p4gl_texture_bind(rasterValue)) {
        fprintf(stderr, "p4gl: Im2D textured draw of a raster with no GL texture\n");
        return 0;
    }
    {
        const P4RwRaster *raster = (const P4RwRaster *)P4_G2H(rasterValue);
        const int frame = p4gl_raster_is_frame(raster);
        const int camera = (raster->cType & 15u) == 5u;
        out->virtualWidth = frame || camera ? (GLfloat)raster->width : 0;
        out->virtualHeight = frame || camera ? (GLfloat)raster->height : 0;
        /* A texture pack image is read at every screen pixel too: once per PS2 pixel threw its detail away (p4gl_packsample.h) */
        out->continuous = p4gl_uv_sampling(frame || camera, p4gl_texpack_on && p4gl_raster_replaced(raster));
        /* A frame read takes colour only (TEX0.TCC = 0) whatever the blend: the frame's alpha channel is what earlier draws left there, and with a blend that does not
         * read the source alpha it still becomes the written alpha. The battle camera-cut crossfade copies the shown frame into its texture with such a blend
         * (mdlEffectCaptureCrossfadeDisplay, ALPHA_1 0x2024) and then blends that texture by its alpha: the alpha of every HUD quad's empty texels came through as
         * squares around the banner and the party panel. */
        out->textured = frame ? 2 : 1;
        out->nearest = !(frame || camera) && p4gl_render_state(P4GL_RS_TEXTUREFILTER) == 1u;
        out->border = p4gl_texture_border_mode();
    }
    return 1;
}

/* Virtual coordinates never follow the window or physical render resolution. */
static int sTargetOverrideW;
static int sTargetOverrideH;
static int sTargetPixelW;
static int sTargetPixelH;

void p4gl_target_override(int width, int height, int pixelWidth, int pixelHeight)
{
    p4gl_im2d_flush(); /* the quads the batcher holds were made for the old target */
    p4gl_date_stencil_tag = 0;
    sTargetOverrideW = width;
    sTargetOverrideH = height;
    sTargetPixelW = pixelWidth;
    sTargetPixelH = pixelHeight;
}

int p4gl_target_pixel_size(int *width, int *height)
{
    uint32_t pw = 0, ph = 0;

    if (sTargetOverrideW > 0 && sTargetOverrideH > 0) {
        *width = sTargetPixelW;
        *height = sTargetPixelH;
        return *width > 0 && *height > 0;
    }
    p4gl_readback_pixel_size(&pw, &ph);
    if (pw > 0 && ph > 0) {
        *width = (int)pw;
        *height = (int)ph;
        return 1;
    }
    SDL_Window *window = p4pc_pad_sdl_window();
    if (window == NULL && p4_battle_sim_renderless) {
        /* The sink's coordinate extent is virtual; pixel readback is forbidden. */
        *width = 640;
        *height = 448;
        return 1;
    }
    return window != NULL && SDL_GetWindowSizeInPixels(window, width, height) && *width > 0 && *height > 0;
}

int p4gl_target_size(int *width, int *height)
{
    if (sTargetOverrideW > 0 && sTargetOverrideH > 0) {
        *width = sTargetOverrideW;
        *height = sTargetOverrideH;
        return 1;
    }
    uint32_t w = 0, h = 0;
    p4gl_readback_virtual_size(&w, &h);
    if (w == 0 && p4pc_pad_sdl_window() == NULL && !p4_battle_sim_renderless) return 0;
    *width = w ? (int)w : 640;
    *height = h ? (int)h : 448;
    return 1;
}

/* Draw scopes are attached to ordering-table producers, not guessed from a
 * texture's contents or the current game sequence. In particular world-space
 * billboards and the field's multi-strip filters already use the camera's
 * widened view matrix and must not receive the centred UI transform again. */
static int sLayout = P4GL_LAYOUT_CENTER;
enum { MODEL_FIT_GENERIC = 1, MODEL_FIT_BATTLE = 2 };
static int sModelFit;
static int sMovieFit = -1;
typedef struct P4LayoutScope {
    int layout, modelFit;
    uint32_t key; /* the enclosing scope's ordering-table queue / node callback, for P4PC_LAYOUT_LOG */
} P4LayoutScope;
static P4LayoutScope sLayouts[64];
static unsigned sLayoutDepth;
static uint32_t sLayoutKey; /* retail address of the queue or node callback of the innermost scope (0: none) */
static unsigned sLayoutCommand;

float p4gl_layout_model_scale(void)
{
    static float previousRatio = 1.0f, fit = 1.0f;
    if (!sModelFit) return 1.0f;
    const float ratio = p4gl_aspect_width();
    if (ratio != previousRatio) {
        fit = ratio > 1.0f ? 1.0f / ratio : 1.0f;
        previousRatio = ratio;
    }
    return fit;
}

/* Panels/dividers cover uniformly, but their portrait masks and image sampling
 * are separate: widening a mask must not enlarge the face painted inside it. */
int p4gl_layout_model_material(const void *material)
{
    extern void *mdlGetMaterialNameUserData(void *);
    if (!sModelFit || material == NULL || p4gl_aspect_width() <= 1.0f)
        return P4GL_MODEL_FIT;
    const uint32_t nameAddress = P4_H2G(mdlGetMaterialNameUserData((void *)material));
    if (nameAddress == 0) return P4GL_MODEL_FIT;
    const char *name = (const char *)P4_G2H(nameAddress);
    /* These common node names belong to battle cut-ins only. Generic circular
     * communication panels must not inherit a full-width background policy. */
    if (sModelFit == MODEL_FIT_BATTLE &&
        (func_00524128(name, "bord") == 0 || func_00524128(name, "back") == 0 ||
         func_00524128(name, "flash") == 0 || func_00524128(name, "kasan01") == 0 ||
         func_00524128(name, "kasan02") == 0))
        return P4GL_MODEL_FILL_X;
    if (func_00524670(name, "haikei_", 7) == 0 ||
        func_00524128(name, "koma_moyou") == 0 || func_00524128(name, "siro_line") == 0 ||
        (func_00524670(name, "koma_flash_", 11) == 0 &&
         name[11] >= 'a' && name[11] <= 'd' && name[12] == '\0'))
        return P4GL_MODEL_COVER;
    const char *part = NULL;
    int first = P4GL_MODEL_PORTRAIT_A;
    if (func_00524670(name, "koma_", 5) == 0) part = name + 5;
    else if (func_00524670(name, "megane_kiran_", 13) == 0) {
        part = name + 13;
        first = P4GL_MODEL_GLINT_A;
    }
    if (part != NULL && part[0] >= 'a' && part[0] <= 'd' && part[1] == '\0')
        return first + part[0] - 'a';
    return P4GL_MODEL_FIT;
}

/* i386 callback words can contain a compiled host address; x64 keeps retail
 * code addresses in guest memory. Resolve each i386 producer once, then keep
 * the hot ordering-table path allocation-free. Unknown port callbacks inherit
 * their enclosing layout. This is a cache, so saturation can safely replace
 * an entry rather than imposing a limit on the game's callback count. */
static uint32_t layout_callback_id(uint32_t callback)
{
    if (callback == 0 || (callback >= 0x00100000u && callback < 0x02000000u)) return callback;
#ifndef P4_GUEST64
    static struct { uint32_t host, retail; } cache[1024];
    const unsigned first = ((callback >> 4) * 2654435761u) >> 22;
    unsigned slot = first;
    uint32_t retail = 0;

    for (unsigned n = 0; n < 1024; n++, slot = (slot + 1u) & 1023u) {
        if (cache[slot].host == callback) return cache[slot].retail;
        if (cache[slot].host == 0) break;
    }
    for (size_t i = 0; i < p4pc_native_count; i++) {
        if ((uintptr_t)p4pc_native_table[i].fn == (uintptr_t)callback) {
            retail = p4pc_native_table[i].addr;
            break;
        }
    }
    if (cache[slot].host != 0) slot = first;
    cache[slot].host = callback;
    cache[slot].retail = retail;
    return retail;
#else
    return P4_FN_H2G(P4_FN_G2H(callback));
#endif
}

/* Render-only hidden HUD scopes (mod HUD groups, src/platform/mods/
 * game_services.c): every draw inside a hidden ordering-table bucket or node
 * is dropped by p4gl_gl_suppress_draw while the node itself still runs, so
 * the game's glyph/sprite lists are consumed and released as usual. Every
 * layout begin opens one scope and p4gl_layout_end closes it, with or
 * without widescreen; queue and node begins say whether theirs is hidden. */
static const uint32_t *sHudQueues;
static const uint32_t (*sHudCallbacks)[2];
static unsigned sHudQueueCount, sHudCallbackCount, sHudDepth, sHudOverflow;
static uint8_t sHudStack[64];
static int sHudPending;

/* The caller keeps both arrays alive until the next call. */
void p4gl_hud_hidden_set(const uint32_t *queues, unsigned queueCount, const uint32_t (*callbacks)[2],
                         unsigned callbackCount)
{
    sHudQueues = queues;
    sHudQueueCount = queueCount;
    sHudCallbacks = callbacks;
    sHudCallbackCount = callbackCount;
}

static int hud_active(void) { return sHudQueueCount || sHudCallbackCount || sHudDepth || sHudOverflow; }

static int hud_queue_hidden(uint32_t queue)
{
    for (unsigned i = 0; i < sHudQueueCount; i++)
        if (sHudQueues[i] == queue) return 1;
    return 0;
}

static int hud_callback_hidden(uint32_t callback)
{
    for (unsigned i = 0; i < sHudCallbackCount; i++)
        if (callback >= sHudCallbacks[i][0] && callback <= sHudCallbacks[i][1]) return 1;
    return 0;
}

static void hud_push(int hidden)
{
    /* Scopes nested deeper than the stack keep their parent's state. */
    if (sHudDepth == sizeof sHudStack) {
        ++sHudOverflow;
        return;
    }
    const int state = (sHudDepth && sHudStack[sHudDepth - 1]) || hidden;
    sHudStack[sHudDepth++] = (uint8_t)state;
    p4gl_gl_suppress_draw(state);
}

static void hud_pop(void)
{
    if (sHudOverflow) {
        --sHudOverflow;
        return;
    }
    if (sHudDepth == 0) return;
    --sHudDepth;
    p4gl_gl_suppress_draw(sHudDepth ? sHudStack[sHudDepth - 1] : 0);
}

void p4gl_layout_begin(uint32_t callback, unsigned command)
{
    if (hud_active()) hud_push(sHudPending);
    sHudPending = 0;
    if (p4gl_aspect_width() == 1.0f) return;
    /* The widescreen layout rules below are keyed by Persona 4 draw callbacks, ordering-table queues and elements (P3_NO_MATCH): none of them
     * exists in Persona 3, so every rule is inert and each scope keeps the default layout. */
    p3_note_no_counterpart("p4gl widescreen layout rules (Persona 4 draw callbacks, queues and elements)");
    callback = layout_callback_id(callback);
    if (sLayoutDepth == sizeof sLayouts / sizeof sLayouts[0]) {
        fprintf(stderr, "p4gl: widescreen draw nesting exceeds ordering-table stack\n");
        abort();
    }
    sLayouts[sLayoutDepth++] = (P4LayoutScope){sLayout, sModelFit, sLayoutKey};
    if (callback != 0) {
        sLayoutKey = callback;
        sLayoutCommand = command;
    }
    if ((command >= 21 && command <= 27) ||
        (callback >= P3_NO_MATCH(0x00480000u) && callback < P3_NO_MATCH(0x00500000u)) ||
        callback == P3_NO_MATCH(0x001221a0u) || /* shared flat/wipe/radial full-screen fade */
        callback == P3_NO_MATCH(0x00160680u) || callback == P3_NO_MATCH(0x001607e0u)) {
        sLayout = P4GL_LAYOUT_FILL;
    } else if (callback == P3_NO_MATCH(0x002167f0u)) {
        sLayout = P4GL_LAYOUT_PARTY; /* battle party portraits: hung from the right edge at Persona 4 Golden's size and spacing */
    } else if (callback == P3_NO_MATCH(0x00122a40u) || callback == P3_NO_MATCH(0x00363540u) || callback == P3_NO_MATCH(0x002aa450u)) {
        sLayout = P4GL_LAYOUT_RIGHT; /* date/weather and loading corner */
    } else if (callback >= P3_NO_MATCH(0x0020b1a0u) && callback <= P3_NO_MATCH(0x0020b5b0u)) {
        sLayout = P4GL_LAYOUT_LEFT; /* command wheel and its list/grid */
    }
}

void p4gl_layout_push(int layout)
{
    p4gl_layout_begin(0, 0);
    if (p4gl_aspect_width() != 1.0f) {
        sLayout = layout;
        sModelFit = 0;
    }
}

/* Retail layers 0x4a..0x53 are the field banner and minimap. The map's
 * opening state callback supplies its mode before the tile/symbol layers:
 * compact map is edge-anchored; expanded map remains a centred layout. */
static int sCompactMap;

void p4gl_layout_queue_begin(uint32_t queue)
{
    if (p4gl_aspect_width() == 1.0f && !hud_active()) return;
    sHudPending = hud_active() && hud_queue_hidden(queue);
    p4gl_layout_begin(0, 0);
    if (p4gl_aspect_width() == 1.0f) return;
    sLayoutKey = queue;
    sLayoutCommand = 0;
    if (queue == P3_NO_MATCH(0x00794c30u)) sCompactMap = 0;
    if (queue == P3_NO_MATCH(0x00794930u) || queue == P3_NO_MATCH(0x007943c0u) || queue == P3_NO_MATCH(0x00794960u))
        sLayout = P4GL_LAYOUT_FILL; /* all fog/noise strips and colour-filter grid cells */
    else if (queue == P3_NO_MATCH(0x00794c60u) ||
             (sCompactMap && queue >= P3_NO_MATCH(0x00794c90u) && queue <= P3_NO_MATCH(0x00794e10u)))
        sLayout = P4GL_LAYOUT_LEFT;
    if (queue == P3_NO_MATCH(0x00795050u) ||
        (queue >= P3_NO_MATCH(0x00796520u) && queue <= P3_NO_MATCH(0x00796640u) && (queue - P3_NO_MATCH(0x00796520u)) % 0x30u == 0)) {
        /* All-out/skill and generic cut-in tables are authored screen models,
         * not world geometry. Foreground art keeps its original proportions;
         * material-level background geometry fills the wider canvas. */
        sModelFit = queue == P3_NO_MATCH(0x00795050u) ? MODEL_FIT_BATTLE : MODEL_FIT_GENERIC;
        p4gl_atomic_model_scope_begin();
    }
}

void p4gl_layout_node_begin(const void *node)
{
    const uint8_t *packet = (const uint8_t *)node;
    uint32_t callback, argument;
    uint16_t command;
    if (p4gl_aspect_width() == 1.0f && !hud_active()) return;
    memcpy(&callback, packet + 8, sizeof callback);
    memcpy(&argument, packet + 16, sizeof argument);
    memcpy(&command, packet + 24, sizeof command);
    callback = layout_callback_id(callback);
    sHudPending = hud_active() && hud_callback_hidden(callback);
    p4gl_layout_begin(callback, command);
    if (p4gl_aspect_width() == 1.0f) return;
    if (callback == P3_NO_MATCH(0x002add10u) && argument != 0)
        sCompactMap = ((const uint8_t *)P4_G2H(argument))[0xb8] == 0;
}

void p4gl_layout_end(void)
{
    hud_pop();
    if (p4gl_aspect_width() == 1.0f) return;
    if (sLayoutDepth == 0) {
        fprintf(stderr, "p4gl: unbalanced widescreen ordering-table draw\n");
        abort();
    }
    const P4LayoutScope *scope = &sLayouts[--sLayoutDepth];
    sLayout = scope->layout;
    sModelFit = scope->modelFit;
    sLayoutKey = scope->key;
}

/* Every photograph/brightness pass, including the depth-10 transition copy,
 * uses the same uniform cover; title logo, silhouettes and text are untouched. */
void p4gl_title_photo_draw(float depth, uint32_t color, uint8_t alpha, int32_t entry,
                          int32_t offset, void *pack, int32_t states)
{
    extern int32_t shdSpriteDrawNow(float, float, float, int32_t, uint8_t,
                                  int32_t, int32_t, void *, int32_t);
    p4gl_layout_push(P4GL_LAYOUT_ZOOM);
    shdSpriteDrawNow(-1.0f, -1.0f, depth, (int32_t)color, alpha, entry, offset, pack, states);
    p4gl_layout_end();
}

/* Producers that draw a full-screen effect and ordinary 4:3 interface from one ordering-table callback cannot be told
 * apart by their scope, so the widescreen mode looks at each draw. Every row was found with P4PC_LAYOUT_LOG on the screen
 * a player reported (docs/platform/video_presentation.md "Widescreen layouts"). A row only applies where the scope's own
 * layout is the unclipped default, never over an explicit queue/callback policy. */
enum { RULE_ANY, RULE_NOISE_TILE, RULE_TOP_LEFT_SPRITE, RULE_BIG, RULE_BUST, RULE_SIDE, RULE_OVERHANG, RULE_TV_SET };
#define OVER_CENTER 1u
#define OVER_LEFT 2u
static const struct { uint32_t first, last; int kind; int layout; unsigned over; } kElementRules[] = {
    /* The tunnel of the TV entry (rotating nested frames over solid backdrops): its quads run past the 4:3 canvas, so the
     * sides showed only the backdrop colour changing from frame to frame. */
    {P3_NO_MATCH(0x00268230u), P3_NO_MATCH(0x00268230u), RULE_ANY, P4GL_LAYOUT_FILL, OVER_CENTER},
    /* The memory-card screen: yellow backdrop, big translucent circles and the sliding DATA list. */
    {P3_NO_MATCH(0x002a6650u), P3_NO_MATCH(0x002a6650u), RULE_ANY, P4GL_LAYOUT_OPEN, OVER_CENTER},
    /* The weather-forecast window: its 6x5 grid of 126-pixel noise tiles (a 128x128 texture) covers the picture... */
    {P3_NO_MATCH(0x00283490u), P3_NO_MATCH(0x00283490u), RULE_NOISE_TILE, P4GL_LAYOUT_FILL, OVER_CENTER},
    /* ...and its large ring sprite hangs from the top-left corner of the screen. */
    {P3_NO_MATCH(0x00283490u), P3_NO_MATCH(0x00283490u), RULE_TOP_LEFT_SPRITE, P4GL_LAYOUT_LEFT, OVER_CENTER},
    /* The date-change calendar (and its weekday row): days slide in from, and run past, the screen edges; the extra width shows
     * the next days instead of cutting them at the 4:3 canvas. */
    {P3_NO_MATCH(0x00263cb0u), P3_NO_MATCH(0x00263cb0u), RULE_ANY, P4GL_LAYOUT_OPEN, OVER_CENTER},
    {P3_NO_MATCH(0x00266690u), P3_NO_MATCH(0x00266690u), RULE_ANY, P4GL_LAYOUT_OPEN, OVER_CENTER},
    /* Conversation busts (queue 0x00796460) are cut by the screen's own edge in the 4:3 game: they hang from the right (or left)
     * edge of the screen, so the cut stays at the edge instead of in the middle of the picture. */
    {P3_NO_MATCH(0x00796460u), P3_NO_MATCH(0x00796460u), RULE_BUST, P4GL_LAYOUT_RIGHT, OVER_CENTER},
    /* The battle command interface (callbacks 0020b1a0..0020b5b0, drawn at the left edge: command wheel, its list). The TV set is
     * one frame, as in the retail frame and in Persona 4 Golden's 16:9 layout: its frame polygons, side bar and the 126-pixel static
     * tiles at its corners are as wide as Golden's frame (TV: tv_warp, corner pieces unscaled) in the middle of the picture (moved left only as far as the party portraits, queue
     * 002167f0, need to stay outside the frame; the 3D scene shows around it), and only the screen-wide fills and the help bar (a
     * 4-vertex draw as wide as the screen) span the target. The wheel and its text stay at the left edge, over the frame's lower
     * left corner. */
    {P3_NO_MATCH(0x0020b1a0u), P3_NO_MATCH(0x0020b5b0u), RULE_TV_SET, P4GL_LAYOUT_TV, OVER_LEFT},
    {P3_NO_MATCH(0x0020b1a0u), P3_NO_MATCH(0x0020b5b0u), RULE_NOISE_TILE, P4GL_LAYOUT_TV, OVER_LEFT},
    /* The enemy analysis cut-in (callbacks 0021a7b0, 00219790): its panel hangs from the left edge of the screen and the diamond with the
     * enemy from the right edge, where the 4:3 game cuts them; centred they were cut in the middle of the wide picture. */
    {P3_NO_MATCH(0x00219790u), P3_NO_MATCH(0x00219790u), RULE_SIDE, P4GL_LAYOUT_RIGHT, OVER_CENTER},
    {P3_NO_MATCH(0x0021a7b0u), P3_NO_MATCH(0x0021a7b0u), RULE_SIDE, P4GL_LAYOUT_RIGHT, OVER_CENTER},
    /* The Persona stat / level-up screen (callbacks 00119e10, 0021fea0): its red wedge and the LEVEL UP lettering are 512-pixel quads whose
     * right edge runs just past the 4:3 screen (x 643), so they ended in a vertical line at the canvas with the backdrop colour beyond;
     * every wide quad that overhangs the right edge fills the target (the Persona art, which lies inside the screen, stays centred). */
    {P3_NO_MATCH(0x00119e10u), P3_NO_MATCH(0x00119e10u), RULE_OVERHANG, P4GL_LAYOUT_FILL, OVER_CENTER},
    {P3_NO_MATCH(0x0021fea0u), P3_NO_MATCH(0x0021fea0u), RULE_OVERHANG, P4GL_LAYOUT_FILL, OVER_CENTER},
    /* The Shuffle Time cut-in's diagonal bars (00212270) and the shuffle card screen's black Decline/Start band (0038cd70) are cut by the screen
     * edge in the 4:3 game: unclipped, their whole shape shows. */
    {P3_NO_MATCH(0x00212270u), P3_NO_MATCH(0x00212270u), RULE_ANY, P4GL_LAYOUT_OPEN, OVER_CENTER},
    {P3_NO_MATCH(0x0038cd70u), P3_NO_MATCH(0x0038cd70u), RULE_ANY, P4GL_LAYOUT_OPEN, OVER_CENTER},
};

int p4gl_layout_element(uint32_t key, int layout, int rasterWidth, int rasterHeight, const float box[4], int vertexCount)
{
    const float width = box[2] - box[0], height = box[3] - box[1];
    const unsigned scope = layout == P4GL_LAYOUT_CENTER ? OVER_CENTER : layout == P4GL_LAYOUT_LEFT ? OVER_LEFT : 0u;

    if (scope == 0u) return layout;
    for (size_t i = 0; i < sizeof kElementRules / sizeof kElementRules[0]; i++) {
        if (key < kElementRules[i].first || key > kElementRules[i].last || (kElementRules[i].over & scope) == 0u) continue;
        switch (kElementRules[i].kind) {
        case RULE_ANY:
            return kElementRules[i].layout;
        case RULE_NOISE_TILE:
            if (vertexCount == 4 && rasterWidth == 128 && rasterHeight == 128 &&
                width >= 120.0f && width <= 132.0f && height >= 120.0f && height <= 132.0f)
                return kElementRules[i].layout;
            break;
        case RULE_TOP_LEFT_SPRITE:
            if (vertexCount == 4 && rasterWidth >= 256 && rasterHeight >= 256 && width >= 60.0f && height >= 60.0f &&
                (box[0] + box[2]) * 0.5f < 150.0f && (box[1] + box[3]) * 0.5f < 100.0f)
                return kElementRules[i].layout;
            break;
        case RULE_BIG:
            if (width >= 400.0f || height >= 300.0f) return kElementRules[i].layout;
            break;
        case RULE_TV_SET:
            if (vertexCount == 4 && width >= 640.0f) return P4GL_LAYOUT_FILL;
            if (width >= 400.0f || height >= 300.0f) return kElementRules[i].layout;
            break;
        case RULE_BUST:
            if (width >= 400.0f) return (box[0] + box[2]) * 0.5f < 320.0f ? P4GL_LAYOUT_LEFT : kElementRules[i].layout;
            break;
        case RULE_OVERHANG:
            if (width >= 500.0f && box[2] > 640.5f && box[0] > 0.0f) return kElementRules[i].layout;
            break;
        case RULE_SIDE:
            if (width < 620.0f) return (box[0] + box[2]) * 0.5f < 320.0f ? P4GL_LAYOUT_LEFT : kElementRules[i].layout;
            break;
        }
    }
    return layout;
}

/* P4PC_LAYOUT_LOG=1: one line per distinct (scope, layout, clip, texture, size class) widescreen Im2D draw, with the
 * ordering-table queue / node callback that drew it and its parents. Answers "which producer draws this piece of the
 * screen, and where does the widescreen mode put it" without a debugger. Diagnostic only: nothing else reads it. */
static int sLastLayout; /* the layout im2d_canvas settled on for the latest draw, element rules included */

static __attribute__((noinline)) void layout_log(int layout, int clip, const P4Sky2Vertex *vertices, int32_t count, uint32_t raster)
{
    static long enabled = -1;
    static uint64_t seen[1024];
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    uint64_t h;
    unsigned slot, depth, shown = 0;
    char chain[160] = "";
    extern uint32_t p4pc_flip_count(void);
    int every;

    if (enabled < 0) {
        const char *value = getenv("P4PC_LAYOUT_LOG");
        enabled = 0;
        if (value != NULL) {
            for (enabled = 0; *value >= '0' && *value <= '9'; value++) enabled = enabled * 10 + (*value - '0');
            if (enabled < 1) enabled = 1;
        }
    }
    if (!enabled || count <= 0) return;
    every = enabled > 1 && (long)p4pc_flip_count() == enabled; /* P4PC_LAYOUT_LOG=<flip>: every draw of that flip, undeduplicated */
    if (enabled > 1 && !every && (long)p4pc_flip_count() > enabled) return;
    for (int32_t i = 0; i < count; i++) {
        if (vertices[i].x < x0) x0 = vertices[i].x;
        if (vertices[i].x > x1) x1 = vertices[i].x;
        if (vertices[i].y < y0) y0 = vertices[i].y;
        if (vertices[i].y > y1) y1 = vertices[i].y;
    }
    h = ((uint64_t)sLayoutKey << 24) ^ ((uint64_t)sLayoutCommand << 16) ^ ((uint64_t)layout << 8) ^ ((uint64_t)clip << 4) ^
        (raster != 0 ? 2u : 0u) ^ (x0 < 0.0f ? 1u : 0u) ^ (x1 > 640.0f ? 8u : 0u) ^ ((uint64_t)((x1 - x0) >= 639.0f) << 3);
    h = h * 0x9E3779B97F4A7C15ull + 1u;
    slot = (unsigned)(h >> 54) & 1023u;
    if (!every) {
        for (unsigned n = 0; n < 1024; n++, slot = (slot + 1u) & 1023u) {
            if (seen[slot] == h) return;
            if (seen[slot] == 0) break;
        }
        if (seen[slot] != 0) return; /* full: stop logging new combinations */
        seen[slot] = h;
    }
    for (depth = sLayoutDepth; depth > 0 && shown < 4; depth--) {
        if (sLayouts[depth - 1].key == 0) continue;
        snprintf(chain + shown * 10, sizeof chain - shown * 10, " <%08x", (unsigned)sLayouts[depth - 1].key);
        shown++;
    }
    {
        extern uint32_t p4pc_flip_count(void);
        static const char *const names[] = {"CENTER", "LEFT", "RIGHT", "FILL", "ZOOM", "OPEN", "TV", "PARTY"};
        fprintf(stderr, "p4gl: layoutlog flip %u key %08x cmd %u%s layout %s clip %d %s bbox (%.0f,%.0f)-(%.0f,%.0f) x%d\n",
                (unsigned)p4pc_flip_count(), (unsigned)sLayoutKey, sLayoutCommand, chain,
                layout >= 0 && layout <= 7 ? names[layout] : "?", clip, raster != 0 ? "textured" : "solid",
                (double)x0, (double)y0, (double)x1, (double)y1, (int)count);
    }
}

/* P4PC_LAYOUT_FORCE=<hex key>=<LAYOUT>[,...] (diagnostic): draws whose innermost queue / callback (P4PC_LAYOUT_LOG's key) is listed use that
 * layout instead of the scope's, to try a layout on a screen without rebuilding. Example: 0020b3a0=FILL,00263cb0=OPEN. */
static int layout_name(const char *text)
{
    static const char *const names[] = {"CENTER", "LEFT", "RIGHT", "FILL", "ZOOM", "OPEN", "TV", "PARTY"};

    for (int i = 0; i < 8; i++) {
        int n = 0;

        while (names[i][n] != 0 && text[n] == names[i][n]) n++;
        if (names[i][n] == 0) return i;
    }
    return -1;
}

static __attribute__((noinline)) int layout_force(uint32_t key, int layout)
{
    static struct { uint32_t key; int layout; } rows[32];
    static int count = -1;

    if (count < 0) {
        const char *text = getenv("P4PC_LAYOUT_FORCE");

        count = 0;
        while (text != NULL && *text != 0 && count < 32) {
            uint32_t value = 0;
            int digits = 0, found;

            for (; (*text >= '0' && *text <= '9') || (*text >= 'a' && *text <= 'f') || (*text >= 'A' && *text <= 'F'); text++, digits++)
                value = value * 16u + (uint32_t)(*text <= '9' ? *text - '0' : (*text | 32) - 'a' + 10);
            if (digits == 0 || *text != '=') break;
            found = layout_name(text + 1);
            if (found < 0) break;
            rows[count].key = value;
            rows[count].layout = found;
            count++;
            while (*text != 0 && *text != ',' && *text != ';') text++;
            while (*text == ',' || *text == ';') text++;
        }
    }
    for (int i = 0; i < count; i++)
        if (rows[i].key == key) return rows[i].layout;
    return layout;
}

/* The battle TV set, in the 4:3 canvas (the frame polygons' extremes) and as Persona 4 Golden draws it. Golden's 3840x2160 16:9 battle
 * frame measures 2830 pixels (73.7 % of the width, 1.310 times the height) between its outer side edges, 72..1985 pixels (3.3 %..91.9 %
 * of the height) between its outer top and bottom: against the retail frame (canvas x 32..607, y 18..403) that is 54 canvas units wider
 * and its top 4 canvas units higher. The straight edges lengthen by that and the corner pieces (and the side edges' slant, TV_CORNER canvas
 * units from each end) keep their size. The bottom stays: the help bar starts 7 canvas units below the retail frame. */
#define TV_LEFT 32.0f
#define TV_RIGHT 607.0f
#define TV_TOP 18.0f
#define TV_BOTTOM 403.0f
#define TV_CORNER 40.0f
#define TV_GROW_X 27.0f /* per side: the frame is TV_GROW_X * 2 + 575 = 629 canvas units wide at every aspect (Golden: 1.310 x the height) */
#define TV_GROW_TOP 4.0f
#define TV_GROW_BOTTOM 0.0f
/* The battle party portraits (queue 002167f0), laid out like Persona 4 Golden's at 16:9: hung from the right edge, 1.3 times the PS2 portrait's size,
 * further down the screen (the COMMAND lettering of the active member spins on a circle around its portrait, and the whole circle stays on the
 * screen at every aspect and in every slot), the members PARTY_PITCH apart. The retail portrait: HP/SP digits end at canvas x 582 (their quads at 586),
 * the head's circle starts at x 497.5, a member's slot pitch is 85, and the COMMAND text's circle is centred on (535, 82) with radius 54, so it
 * spans x 481..589 and y 28..136 of the first slot. Everything is mapped about the ring's top right corner. */
#define PARTY_SCALE 1.3f
#define PARTY_RETAIL_RIGHT 589.0f /* canvas x of the retail spin circle's right end */
#define PARTY_RIGHT 636.0f        /* where it goes: 4 canvas units from the right edge of the screen (the digits then end 12.7 units from it) */
#define PARTY_RETAIL_TOP 28.0f    /* canvas y of the retail spin circle's top */
#define PARTY_TOP 6.0f            /* where it goes: 6 units below the top of the screen (the head outline starts at 28) */
#define PARTY_RETAIL_PITCH 85.0f
#define PARTY_PITCH 96.5f /* Golden: 102.7; the fourth member's spin circle then still ends above the bottom of the screen (6 + 108 * 1.3 + 3 * 96.5 = 436) */
#define PARTY_RETAIL_FIRST_CENTRE 83.5f /* y centre of the retail first member's portrait: a draw's slot is its centre's distance from it over the pitch */
/* The party portraits' circle left edge (x of the 4:3 canvas, retail), and the gap kept between them and the frame. */
#define TV_PORTRAIT_LEFT 497.5f
#define TV_GAP 8.0f
/* Persona 4 Golden's 16:9 frame sits 10.5 % from the left (the centred frame of the same width is at 13.2 %): 22.6 canvas units left of centre. */
#define TV_GOLDEN_SHIFT 22.6f

static float party_x(float x) { return PARTY_RIGHT + PARTY_SCALE * (x - PARTY_RETAIL_RIGHT); }

int p4gl_layout_party_slot(float y0, float y1)
{
    const float position = ((y0 + y1) * 0.5f - PARTY_RETAIL_FIRST_CENTRE) / PARTY_RETAIL_PITCH + 0.5f;

    return position < 1.0f ? 0 : position >= 4.0f ? 3 : (int)position; /* (int) floors the positive values */
}

float p4gl_layout_party_y(int slot, float y)
{
    return PARTY_TOP + PARTY_SCALE * (y - PARTY_RETAIL_TOP - PARTY_RETAIL_PITCH * (float)slot) + PARTY_PITCH * (float)slot;
}

/* Maps canvas coordinate `v` of the TV frame: [lo, hi] grows by growLo below and growHi above; the `corner` units at each end move
 * unscaled, the straight part between them stretches. */
static float tv_warp(float v, float lo, float hi, float corner, float growLo, float growHi)
{
    const float a = lo + corner, b = hi - corner;

    if (v <= a) return v - growLo;
    if (v >= b) return v + growHi;
    return v - growLo + (growLo + growHi) * (v - a) / (b - a);
}

static float tv_warp_x(float x) { return tv_warp(x, TV_LEFT, TV_RIGHT, TV_CORNER, TV_GROW_X, TV_GROW_X); }
static float tv_warp_y(float y) { return tv_warp(y, TV_TOP, TV_BOTTOM, TV_CORNER, TV_GROW_TOP, TV_GROW_BOTTOM); }

/* The horizontal scale and offset (in the canvas's -1..1 units) of a layout in a picture `ratio` times as wide as 4:3 (the CENTER,
 * LEFT and RIGHT layouts keep the 4:3 scale; FILL is the whole target). */
static void layout_transform(int layout, float ratio, float *sx, float *dx)
{
    *sx = layout != P4GL_LAYOUT_FILL && ratio > 1.0f ? 1.0f / ratio : 1.0f;
    *dx = 0.0f;
    if (layout == P4GL_LAYOUT_LEFT) *dx = *sx - 1.0f;
    if (layout == P4GL_LAYOUT_RIGHT || layout == P4GL_LAYOUT_PARTY) *dx = 1.0f - *sx;
    if (layout == P4GL_LAYOUT_TV) {
        /* The battle TV frame is centred; it moves left (never right) as far as Persona 4 Golden moves it at 16:9 (10.5 % to 84.2 % of the
         * width), and further if the party portraits (PARTY: Golden's size, hung from the right edge) would come within TV_GAP of it. A
         * wider picture keeps it centred. In the retail frame the portraits sit inside the frame. */
        const float unit = *sx / 320.0f; /* one canvas unit in the target's -1..1 width */
        const float portraits = (party_x(TV_PORTRAIT_LEFT) / 320.0f - 1.0f) * *sx + (1.0f - *sx);
        const float frame = ((TV_RIGHT + TV_GROW_X) / 320.0f - 1.0f) * *sx;
        const float wide = ratio <= 4.0f / 3.0f ? (ratio - 1.0f) * 3.0f : 1.0f - (ratio - 4.0f / 3.0f) / (1.75f - 4.0f / 3.0f);
        float shift = portraits - frame - TV_GAP * unit;
        const float golden = -TV_GOLDEN_SHIFT * unit * (wide < 0.0f ? 0.0f : wide);

        if (golden < shift) shift = golden;
        if (shift < 0.0f) *dx = shift;
    }
}

void p4gl_layout_span(int layout, float x0, float x1, float span[2])
{
    float sx, dx;

    layout_transform(layout, p4gl_aspect_width(), &sx, &dx);
    if (layout == P4GL_LAYOUT_TV) x0 = tv_warp_x(x0), x1 = tv_warp_x(x1);
    if (layout == P4GL_LAYOUT_PARTY) x0 = party_x(x0), x1 = party_x(x1);
    span[0] = ((x0 / 320.0f - 1.0f) * sx + dx + 1.0f) * 0.5f;
    span[1] = ((x1 / 320.0f - 1.0f) * sx + dx + 1.0f) * 0.5f;
}

static int im2d_canvas(const P4Sky2Vertex *vertices, int32_t count, int width, int height,
                       float canvas[4], float bounds[4])
{
    const float ratio = p4gl_aspect_width();
    float sx = 1.0f, sy = 1.0f, dx = 0.0f;
    int layout = layout_force(sLayoutKey, sLayout);
    const uint32_t raster = p4gl_render_state(P4GL_RS_TEXTURERASTER);
    int clip = 0, fullWidthSolid = 0;

    /* The 16:9 layout of Persona 3 (docs/p3/WIDESCREEN.md): the game lays its interface out for a 16:9 frame itself (the rows of config/widescreen_sites.tsv:
     * x constants, 0.75 scales, a 16:9 view window), the 640x448 canvas covers the whole wide target as on the PS2 behind the patch, so no 4:3 layout rule applies. */
    if (ratio != 1.0f && p3ws_active()) layout = P4GL_LAYOUT_FILL;

    if (width == 640 && height == 448 && sMovieFit >= P4CFG_MOVIE_ZOOM) {
        float left = vertices[0].x, right = left;
        float top = vertices[0].y, bottom = top;
        for (int32_t i = 1; i < count; i++) {
            if (vertices[i].x < left) left = vertices[i].x;
            if (vertices[i].x > right) right = vertices[i].x;
            if (vertices[i].y < top) top = vertices[i].y;
            if (vertices[i].y > bottom) bottom = vertices[i].y;
        }
        const float halfWidth = (right - left) / 640.0f;
        const float halfHeight = (bottom - top) / 448.0f;
        if (halfWidth > 0.0f && halfHeight > 0.0f) {
            if (sMovieFit == P4CFG_MOVIE_STRETCH) {
                sx = 1.0f / halfWidth;
                sy = 1.0f / halfHeight;
            } else {
                sx = ratio > 1.0f ? 1.0f / ratio : 1.0f;
                sy = ratio < 1.0f ? ratio : 1.0f;
                const float scaledWidth = halfWidth * sx, scaledHeight = halfHeight * sy;
                const float zoom = 1.0f / (scaledWidth < scaledHeight ? scaledWidth : scaledHeight);
                sx *= zoom;
                sy *= zoom;
            }
            canvas[0] = sx;
            canvas[1] = sy;
            canvas[2] = -(left + right - 640.0f) / 640.0f * sx;
            canvas[3] = (top + bottom - 448.0f) / 448.0f * sy;
            const uint32_t nativeWidth = p4gl_aspect_native_width();
            canvas[2] += 1.0f / (float)nativeWidth - sx / 640.0f;
            canvas[3] += (sy - 1.0f) / 448.0f;
            return 0; /* Crop at the full target, not at the centred UI canvas. */
        }
    }
    if (ratio != 1.0f && width == 640 && height == 448 && (layout == P4GL_LAYOUT_CENTER || layout == P4GL_LAYOUT_LEFT) && !sModelFit && count > 0) {
        float box[4] = {vertices[0].x, vertices[0].y, vertices[0].x, vertices[0].y};
        const P4RwRaster *bound = raster != 0 ? (const P4RwRaster *)P4_G2H(raster) : NULL;

        for (int32_t i = 1; i < count; i++) {
            if (vertices[i].x < box[0]) box[0] = vertices[i].x;
            if (vertices[i].y < box[1]) box[1] = vertices[i].y;
            if (vertices[i].x > box[2]) box[2] = vertices[i].x;
            if (vertices[i].y > box[3]) box[3] = vertices[i].y;
        }
        layout = p4gl_layout_element(sLayoutKey, layout, bound != NULL ? bound->width : 0, bound != NULL ? bound->height : 0, box, count);
    }
    if (ratio != 1.0f && width == 640 && height == 448) {
        /* Frame reads are a complete target, even when split into strips or
         * displaced for feedback/bloom. An untextured 640-wide primitive is
         * a screen clear, fade or letterbox bar, not a stretched UI sprite. */
        if (layout == P4GL_LAYOUT_ZOOM) {
            sx = ratio < 1.0f ? 1.0f / ratio : 1.0f;
            sy = ratio > 1.0f ? ratio : 1.0f;
            layout = P4GL_LAYOUT_FILL;
        } else if (raster != 0 && p4gl_raster_is_frame(P4_G2H(raster))) {
            layout = P4GL_LAYOUT_FILL;
        } else {
            if (raster == 0 && sMovieFit < 0) {
                float left = vertices[0].x, right = left;
                for (int32_t i = 1; i < count; i++) {
                    if (vertices[i].x < left) left = vertices[i].x;
                    if (vertices[i].x > right) right = vertices[i].x;
                }
                fullWidthSolid = left <= 0.0f && right >= 640.0f;
            }
            if (fullWidthSolid) {
                layout = P4GL_LAYOUT_FILL;
            } else if (sModelFit) {
                sx = sy = p4gl_layout_model_scale();
                clip = 1;
                layout = P4GL_LAYOUT_FILL; /* screen-model projection is already applied */
            }
        }
        if (layout != P4GL_LAYOUT_FILL) {
            clip = layout != P4GL_LAYOUT_OPEN; /* OPEN keeps the 4:3 scale and centre but not its edges */
            layout_transform(layout, ratio, &sx, &dx);
            sy = ratio < 1.0f ? ratio : 1.0f;
        }
        if (raster == 0 && layout == P4GL_LAYOUT_FILL && !clip && sTargetOverrideW == 0) {
            const int usesFrameAlpha = p4gl_im2d_uses_frame_alpha(p4gl_frame_mask_get(), p4gl_render_state_or(P4GL_RS_VERTEXALPHAENABLE, 0u) != 0u,
                                                                  p4gl_sky_alpha_raw(), p4gl_sky_date() != 0);
            /* Expand geometry, not the GS half-cell bias. Otherwise x=0
             * moves past native cell zero at wider aspects. No UV changes. */
            dx = p4gl_im2d_solid_shift(p4gl_aspect_native_width(), usesFrameAlpha, fullWidthSolid);
        }
    }
    sLastLayout = layout;
    canvas[0] = sx; canvas[1] = sy; canvas[2] = dx; canvas[3] = 0;
    if (clip) {
        const float halfX = sx;
        const float halfY = ratio < 1.0f ? ratio : 1.0f;
        bounds[0] = dx - halfX; bounds[1] = -halfY;
        bounds[2] = dx + halfX; bounds[3] = halfY;
    }
    return clip;
}

/* The battle TV frame's vertices, moved by tv_warp_x / tv_warp_y (the layout's affine map then places them): the frame polygons, the side bar and the
 * corner static tiles all go through the same map, so the static keeps filling the frame. Returns the warped copy (valid until the next call). */
static const P4Sky2Vertex *tv_warp_vertices(const P4Sky2Vertex *vertices, int32_t count)
{
    static P4Sky2Vertex *copy;
    static int32_t capacity;

    if (count > capacity) {
        P4Sky2Vertex *grown = (P4Sky2Vertex *)realloc(copy, (size_t)count * sizeof *copy);

        if (grown == NULL) return vertices;
        copy = grown;
        capacity = count;
    }
    for (int32_t i = 0; i < count; i++) {
        copy[i] = vertices[i];
        copy[i].x = tv_warp_x(vertices[i].x);
        copy[i].y = tv_warp_y(vertices[i].y);
    }
    return copy;
}

/* The party portraits' vertices of one draw, moved by party_x / p4gl_layout_party_y for the party slot the draw belongs to (a portrait's pieces -
 * head, gauge bars, digits, the COMMAND arc - are separate draws that each lie within one slot's band). Returns the moved copy. */
static const P4Sky2Vertex *party_warp_vertices(const P4Sky2Vertex *vertices, int32_t count)
{
    static P4Sky2Vertex *copy;
    static int32_t capacity;
    float top = vertices[0].y, bottom = top;
    int slot;

    if (count > capacity) {
        P4Sky2Vertex *grown = (P4Sky2Vertex *)realloc(copy, (size_t)count * sizeof *copy);

        if (grown == NULL) return vertices;
        copy = grown;
        capacity = count;
    }
    for (int32_t i = 1; i < count; i++) {
        if (vertices[i].y < top) top = vertices[i].y;
        if (vertices[i].y > bottom) bottom = vertices[i].y;
    }
    slot = p4gl_layout_party_slot(top, bottom);
    for (int32_t i = 0; i < count; i++) {
        copy[i] = vertices[i];
        copy[i].x = party_x(vertices[i].x);
        copy[i].y = p4gl_layout_party_y(slot, vertices[i].y);
    }
    return copy;
}

/* Each shadow projects several meshes onto the opaque part of the scene.
 * One initial alpha texture seeds the mask. A successful shadow fragment has
 * alpha below the DATE threshold, so the next mesh must not cover it again.
 * The GS applies the DATE test per fragment against the live destination alpha,
 * so a second overlapping fragment is rejected even inside the same mesh: the
 * shadow blends Ad down to its source alpha (160/255), below the opaque
 * threshold, and a later fragment sees that. With descending stencil
 * references and GREATER an accepted fragment stamps the pixel once; equal
 * references no longer pass (GEQUAL let every triangle of a mesh overlap
 * itself and double-darkened the shadows into torn patches). The optional
 * RGB_ONLY pass tests but never stamps (it preserves Ad, as the GS does). Only
 * this code uses stencil: write mask 0xff, clear value 0, no scissor. */
int p4gl_date_stencil_available(void)
{
    return p4gl_date_stencil_enabled() && !sTargetOverrideW &&
           (p4gl_readback_framebuffer() || p4gl_date_window_stencil());
}

unsigned p4gl_date_stencil_begin(int width, int height)
{
    p4gl_im2d_flush();
    extern uint32_t p4pc_flip_count(void);
    static uint32_t lastFlip;
    const uint32_t flip = p4pc_flip_count();
    unsigned tag = lastFlip == flip ? p4gl_date_stencil_tag : 0;
    lastFlip = flip;
    if (tag <= 1) {
        p4gl_dest_alpha_snapshot(width, height);
        p4gl_glClear(GL_STENCIL_BUFFER_BIT);
        tag = 255;
    } else {
        /* Rebind unit 1 if touched in between, with no new copy. */
        p4gl_dest_alpha_snapshot_rect(width, height, 0, 0, 0, 0);
        --tag;
    }
    p4gl_glEnable(GL_STENCIL_TEST);
    p4gl_glStencilFunc(GL_GREATER, (GLint)tag, 255);
    p4gl_glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    return tag;
}

void p4gl_date_stencil_end(unsigned tag)
{
    p4gl_glDisable(GL_STENCIL_TEST);
    p4gl_date_stencil_tag = tag;
}

/* Prepares a draw with the destination alpha test: the frame buffer as it is, a copy of the current target on texture unit 1. */
void p4gl_dest_alpha_snapshot(int width, int height)
{
    p4gl_dest_alpha_snapshot_rect(width, height, 0, 0, width, height);
}

/* The same copy of the rectangle [x, x + w) x [y, y + h) of the target only (a draw reads the snapshot at the window position of its own fragments, so the
 * pixels outside the rectangle its triangles can reach are never read: p4gl_date_rect.h); the texture is the target's size. Nothing is copied for an empty rectangle. */
void p4gl_dest_alpha_snapshot_rect(int width, int height, int x, int y, int w, int h)
{
    p4gl_im2d_flush(); /* the copy must hold what the batched quads draw */
    p4gl_glActiveTexture(GL_TEXTURE1);
    if (sDestTexture == 0) {
        p4gl_glGenTextures(1, &sDestTexture);
    }
    p4gl_glBindTexture(GL_TEXTURE_2D, sDestTexture);
    if (sDestW != width || sDestH != height) {
        p4gl_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        sDestW = width;
        sDestH = height;
    }
    if (w > 0 && h > 0) p4gl_glCopyTexSubImage2D(GL_TEXTURE_2D, 0, x, y, x, y, w, h);
    p4gl_glActiveTexture(GL_TEXTURE0);
}

/* P4PC_GS_LOG=<first flip>,<last flip>: one line per Im2D draw of those presented frames, in the terms of the PCSX2 GS-dump draw list (the retail
 * draw list): the primitive, the screen box of its vertices, z, the texture (a frame raster, or the raster's address), the raw ALPHA_1 and TEST_1 values the game
 * set, the Z test / write state and the frame mask, so that a scene's post-processing passes can be matched against the PCSX2 GS dump of the same scene. */
static void im2d_gs_log(GLenum mode, const P4Sky2Vertex *v, int32_t n)
{
    float box[4] = { 1e9f, 1e9f, -1e9f, -1e9f };
    float rgba[4];
    uint32_t tex;
    int32_t i;

    if (!p4gl_gs_log_on() || v == NULL) {
        return;
    }
    for (i = 0; i < n && i < 64; i++) {
        if (v[i].x < box[0]) box[0] = v[i].x;
        if (v[i].x > box[2]) box[2] = v[i].x;
        if (v[i].y < box[1]) box[1] = v[i].y;
        if (v[i].y > box[3]) box[3] = v[i].y;
    }
    rgba[0] = v[0].r; rgba[1] = v[0].g; rgba[2] = v[0].b; rgba[3] = v[0].a;
    tex = p4gl_render_state(P4GL_RS_TEXTURERASTER);
    p4gl_gs_log_draw("im2d", (unsigned)mode, (int)n, box, (uint32_t)(int32_t)v[0].z, rgba, tex, p4gl_sky_alpha_raw(), p4gl_sky_test_raw(),
                     (unsigned)p4gl_render_state_or(P4GL_RS_ZTESTENABLE, 1u), (unsigned)p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 1u));
}

/* Each line instance reads both endpoints from the original VBO. Only a genuinely indexed
 * multi-line draw needs a gather; a single indexed line uses two offsets without copying. */
static int im2d_line_layout(GLenum mode, const P4Sky2Vertex **vertices, int32_t *count,
                           const uint16_t *indices, int32_t numIndices)
{
    static const GLint sizes[4] = {3, 4, 2, 1};
    static const size_t offsets[4] = {
        offsetof(P4Sky2Vertex, x), offsetof(P4Sky2Vertex, r),
        offsetof(P4Sky2Vertex, u), offsetof(P4Sky2Vertex, recipZ)
    };
    size_t first = 0, next = sizeof(P4Sky2Vertex);
    GLsizei stride = (GLsizei)sizeof(P4Sky2Vertex) * (mode == GL_LINES ? 2 : 1);

    if (indices != NULL && numIndices == 2) {
        first = (size_t)indices[0] * sizeof(P4Sky2Vertex);
        next = (size_t)indices[1] * sizeof(P4Sky2Vertex);
    } else if (indices != NULL) {
        if ((size_t)numIndices > sLineCapacity) {
            size_t capacity = sLineCapacity != 0 ? sLineCapacity : 64;
            P4Sky2Vertex *grown;

            while (capacity < (size_t)numIndices) capacity *= 2;
            grown = realloc(sLineVertices, capacity * sizeof *grown);
            if (grown == NULL) return 0;
            sLineVertices = grown;
            sLineCapacity = capacity;
        }
        for (int32_t i = 0; i < numIndices; i++) sLineVertices[i] = (*vertices)[indices[i]];
        *vertices = sLineVertices;
        *count = numIndices;
    }
    p4gl_glBindVertexArray(sLineVao);
    p4gl_glBindBuffer(GL_ARRAY_BUFFER, sVbo);
    for (GLuint attribute = 0; attribute < 4; attribute++) {
        p4gl_glVertexAttribPointer(attribute, sizes[attribute], GL_FLOAT, GL_FALSE, stride,
                                  (const void *)(first + offsets[attribute]));
        p4gl_glVertexAttribPointer(attribute + 4, sizes[attribute], GL_FLOAT, GL_FALSE, stride,
                                  (const void *)(next + offsets[attribute]));
    }
    return 1;
}

static int im2d_material(int width, int height, int pw, int ph, int nw, int nh, const float canvas[4],
                        const float bounds[4], int clip, int line, int cells,
                        int alphaFunc, float alphaRef, const ImTextureState *texture)
{
    if (!select_program(p4gl_sky_date() != 0, line, clip, cells)) return 0;
    p4gl_glUseProgram(sProgram);
    p4gl_glUniform2f(sViewportLocation, (GLfloat)width, (GLfloat)height);
    p4gl_glUniform4f(sCanvasLocation, canvas[0], canvas[1], canvas[2], canvas[3]);
    if (cells) {
        p4gl_glUniform2f(sCellPhysicalLocation, (GLfloat)pw, (GLfloat)ph);
        p4gl_glUniform2f(sCellNativeLocation, (GLfloat)nw, (GLfloat)nh);
        if (cells >= 3 && sXInt) {
            p4gl_glUniform2f(sCellInvKLocation, 1.0f / (GLfloat)sXK[0], 1.0f / (GLfloat)sXK[1]);
        }
    } else {
        p4gl_glUniform2f(sPixelDensityLocation, (float)pw / width * canvas[0],
                        (float)ph / height * canvas[1]);
    }
    if (clip) p4gl_glUniform4f(sCanvasClipLocation, bounds[0], bounds[1], bounds[2], bounds[3]);
    if (line) {
        p4gl_glUniform2f(sLinePixelScaleLocation, (GLfloat)width / pw, (GLfloat)height / ph);
        p4gl_glUniform1i(sLineABELocation, p4gl_render_state_or(P4GL_RS_VERTEXALPHAENABLE, 0u) != 0u);
    }
    p4gl_glUniform1i(sTexturedLocation, texture->textured);
    p4gl_glUniform1i(sBorderLocation, texture->border);
    if (texture->textured)
        p4gl_glUniform2f(sVirtualTextureSizeLocation, texture->virtualWidth, texture->virtualHeight);
    if (cells) p4gl_glUniform1i(sCellContinuousUVLocation, texture->continuous);
    if (p4gl_sky_date()) p4gl_glUniform1i(sDateLocation, p4gl_sky_date());
    if (sGsZfLocation >= 0) p4gl_glUniform1i(sGsZfLocation, sGsZf);
    if (sGsFixLocation >= 0) p4gl_glUniform1i(sGsFixLocation, sGsFix);
    p4gl_glUniform1i(sAlphaFuncLocation, alphaFunc);
    p4gl_glUniform1f(sAlphaRefLocation, alphaRef);
    p4gl_glUniform1i(sAlphaInvertLocation, 0);
    return 1;
}

/* Whether every vertex has alpha 0 (the Z-only clip quads of the dungeon map: see the alpha test comment in im2d_draw). */
/* Alpha-test pass culling for UI draws (p4gl_passcull.h; the atomic draw does the same in p4gl_atomic.c). Under AFAIL = FB_ONLY / RGB_ONLY a draw is two draws: the
 * passing fragments and the failing ones. Most of the game's HUD sprites use ATST NEVER, so their first draw discards every fragment; others have vertex and texture
 * alpha that cannot reach the threshold or cannot fall below it. Returns bit 0: the first draw covers nothing, bit 1: the second covers nothing. When one is left,
 * its test cannot discard anything either, so the caller draws it with the alpha function off (one draw, no inversion uniforms). P4PC_PASSCULL=0 keeps both draws.
 * NEVER holds for every draw; the bounds need plain geometry (no AA line coverage, no cell transport) and a texture whose alpha range is known.
 * replaced: the decision PCSX2 makes for a texture pack image instead (p4gl_texpack.h): the range of the original's CLUT, whatever P4PC_PASSCULL says. */
static unsigned im2d_pass_cull(int32_t func, float ref, int line, int cells, const P4Sky2Vertex *v, int32_t numVertices, const uint16_t *indices,
                               int32_t numIndices, const ImTextureState *texture, int replaced)
{
    static int enabled = -1;
    float lo = 1e9f, hi = -1e9f;
    unsigned tlo = 255, thi = 255;

    if (enabled < 0) {
        enabled = p4gl_gl_feature("P4PC_PASSCULL");
    }
    if (!enabled && !replaced) {
        return 0u;
    }
    if (func == 8) {
        return 1u; /* NEVER: the first pass discards every fragment */
    }
    if (line || cells || numVertices <= 0 || (replaced && !texture->textured)) {
        return 0u;
    }
    for (int32_t i = 0, n = indices != NULL ? numIndices : numVertices; i < n; i++) {
        const float a = indices != NULL ? v[indices[i]].a : v[i].a;

        lo = a < lo ? a : lo;
        hi = a > hi ? a : hi;
    }
    if (!(lo >= 0.0f && hi <= 255.0f)) {
        return 0u; /* NaN or a colour outside the byte range: not bounded */
    }
    if (texture->textured) {
        const uint32_t raster = p4gl_render_state(P4GL_RS_TEXTURERASTER);

        if (texture->textured != 1 || texture->border != 0 || p4gl_texture_samples_border() || raster == 0
            || !(replaced ? p4gl_raster_replaced_alpha_range : p4gl_raster_alpha_range)((const P4RwRaster *)P4_G2H(raster), &tlo, &thi)) {
            return 0u;
        }
    }
    {
        const unsigned vlo = (unsigned)lo; /* lo >= 0: truncation is the floor, and the bound only has to be no larger */
        unsigned vhi = (unsigned)hi;

        if ((float)vhi < hi) {
            vhi++; /* the ceiling (hi <= 255) */
        }
        return p4gl_alpha_pass_cull(func, ref, vlo, vhi, 1.0f, tlo, thi);
    }
}

/* The exact GS ADD/SUB of the Im2D draws without a read of the frame buffer (Izanagi 27613fb0cb / 871eafa7bd, queue 001309: p4gl_gsblend.h has the arithmetic). ALPHA_1 0x48 / 0x42
 * (source alpha) and 0x68 / 0x62 (FIX, when it is neither 0 nor 128) compute Cd + ((Cs * A) >> 7) and Cd - ((Cs * A + 127) >> 7) in whole steps as the GS does; the GL blend rounds
 * the product (and weighs it in float), so the pictures move by a level in the blended pixels. ON by default (as in Izanagi) because retail's own pixels say so: in the lounge
 * (HUD gradient, the calendar widget), the changed pixels are +1.3 levels above retail's PCSX2 software-GS frame with the GL blend and +0.3 with this, and in the smooth
 * part of that layer 94% (was 43%) are within one level of retail (docs/platform/performance.md "an earlier batch"). P4PC_GS_BLEND_IM2D_ZF=0 restores the GL blend. Read once.
 * On Android it is OFF unless P4PC_GS_BLEND_IM2D_ZF=1 (Izanagi 977552b97c: v0.1.6 drew a faint grid of rectangular tiles in the Persona birth background and some battle effects on an
 * Adreno 619, public issue 38; the Adreno 650 of the S20+ draws none, and no other phone GPU has been checked here either). The exactness proof assumes the GPU turns the shader's output
 * to 8 bits by rounding to nearest before the blend adds it; a phone GPU is not required to. Re-enable per GPU once proven. */
static int im2d_zf_on(void)
{
    static int v = -1;

    if (v < 0) {
#ifdef __ANDROID__
        v = p4gl_gl_opt_in("P4PC_GS_BLEND_IM2D_ZF");
#else
        v = p4gl_gl_feature("P4PC_GS_BLEND_IM2D_ZF");
#endif
    }
    return v;
}

/* Sets sGsZf / sGsFix for the draw in hand. */
static void im2d_gs_blend(int line, int32_t numVertices)
{
    const uint32_t alphaRaw = p4gl_sky_alpha_raw();
    const uint32_t reg = alphaRaw & 0xffu;
    const int fix = (int)((alphaRaw >> 24) & 0xffu);

    sGsZf = 0;
    sGsFix = fix;
    if (!im2d_zf_on() || sZfBroken || line || numVertices < 3 || (p4gl_frame_mask_get() & 0xffffffu) == 0xffffffu) {
        return;
    }
    if (reg == 0x48u) {
        sGsZf = 1;
    } else if (reg == 0x42u) {
        sGsZf = 2;
    } else if (reg == 0x68u && fix != 0 && fix != 128) {
        sGsZf = 3;
    } else if (reg == 0x62u && fix != 0 && fix != 128) {
        sGsZf = 4;
    }
}

/* The streaming ring path of an ordinary (not line, not cell) draw: the vertices (and the 16-bit indices) are copied into the ring and a vertex array that reads the ring is bound, its
 * attributes pointing at the copy. Returns 1 with that array bound and *indexOffset the byte offset of the indices; 0 when the ring cannot take this draw (the caller uploads with
 * glBufferData into sVbo / sEbo as before). */
static int im2d_ring_bind(const P4Sky2Vertex *vertices, int32_t count, const uint16_t *indices, int32_t numIndices, size_t *indexOffset, GLint *firstVertex)
{
    const GLsizei stride = (GLsizei)sizeof(P4Sky2Vertex);
    size_t vo, io = 0, base;
    int fresh = 0;

    if (!p4gl_ring_usable()) return 0;
    /* the vertices start at a multiple of the vertex size: a draw without indices reads them from vertex `offset / size` with the attributes left where they are (no call but the copy and the draw) */
    vo = p4gl_ring_put_aligned(vertices, (size_t)count * sizeof(P4Sky2Vertex), sizeof(P4Sky2Vertex));
    if (vo == P4GL_RING_NONE) return 0;
    if (indices != NULL) {
        io = p4gl_ring_put(indices, (size_t)numIndices * sizeof(uint16_t));
        if (io == P4GL_RING_NONE) return 0;
    }
    if (sRingVao == 0 || sRingVaoBuffer != p4gl_ring_buffer()) {
        p4gl_glGenVertexArrays(1, &sRingVao);
        sRingVaoBuffer = p4gl_ring_buffer();
        p4gl_glBindVertexArray(sRingVao);
        p4gl_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sRingVaoBuffer);
        for (GLuint a = 0; a < 4; a++) p4gl_glEnableVertexAttribArray(a);
        fresh = 1;
        sRingVaoBase = (size_t)-1;
    } else {
        p4gl_glBindVertexArray(sRingVao);
    }
    base = indices != NULL ? vo : 0; /* an indexed draw's indices count from the first vertex of its own copy */
    if (fresh || sRingVaoBase != base) {
        p4gl_glBindBuffer(GL_ARRAY_BUFFER, sRingVaoBuffer);
        p4gl_glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (const void *)(base + offsetof(P4Sky2Vertex, x)));
        p4gl_glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, (const void *)(base + offsetof(P4Sky2Vertex, r)));
        p4gl_glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (const void *)(base + offsetof(P4Sky2Vertex, u)));
        p4gl_glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, stride, (const void *)(base + offsetof(P4Sky2Vertex, recipZ)));
        sRingVaoBase = base;
    }
    *indexOffset = io;
    *firstVertex = indices != NULL ? 0 : (GLint)(vo / sizeof(P4Sky2Vertex));
    return 1;
}

/* Upload once, then replay the same source-ordered runs for AFAIL. No GS log,
 * skip identity, DATE snapshot, or alpha-failure ordering is split by transport. */
static int32_t im2d_draw(GLenum mode, const P4Sky2Vertex *vertices, int32_t numVertices,
                         const uint16_t *indices, int32_t numIndices)
{
    int width = 0, height = 0, pw, ph, nw, nh;
    int fbOnly, ateOff, zWrite, cells = 0, ok = 1;
    int32_t fbFunc = 0;
    float fbRef = 0.0f;
    const int line = mode == GL_LINES || mode == GL_LINE_STRIP;
    const int32_t count = indices != NULL ? numIndices : numVertices;
    const int32_t lineCount = line ? (mode == GL_LINES ? count / 2 : count - 1) : 0;
    const P4Sky2Vertex *const gameVertices = vertices; /* before the layout warps: what the packet records */
    const P4Sky2Vertex *uploadVertices = vertices;
    int32_t uploadCount = numVertices;
    float canvas[4], bounds[4];
    int clip;
    ImTextureState texture;
    unsigned configured = 0, inverted = 0, cull;
    int prepared = 0, ring = 0;
    size_t ringIndexOffset = 0;
    GLint ringFirst = 0;
    int current = -1, single, materialDone = 0;

    /* The VBO and destination-alpha copy are refreshed by each actual draw. Nothing here
     * advances guest state; texture uploads and camera/target lifetimes are handled outside. */
    if (!p4gl_gl_prepare_draw()) {
        return 1;
    }
    if (p4gl_profile_pass != NULL) {
        const uint32_t raster = p4gl_render_state(P4GL_RS_TEXTURERASTER);
        p4gl_profile_pass(sMovieFit >= 0 ? P4GL_PROFILE_MOVIE :
            raster != 0 && p4gl_raster_is_frame(P4_G2H(raster)) ? P4GL_PROFILE_FEEDBACK : P4GL_PROFILE_UI);
    }
    if (!im2d_init() || !p4gl_target_size(&width, &height)) return 0;
    im2d_gs_log(mode, vertices, numVertices);
    if (p4gl_gs_skip()) return 1;
    if (line && lineCount <= 0) return 1;
    if (p4gl_drawlog_wanted()) { /* the box and colour are for the log only (p4gl_drawlog returns 1 at once for a draw it does not log) */
        float bb[4] = {1e9f, 1e9f, -1e9f, -1e9f}, color[4];
        for (int32_t i = 0; i < numVertices; i++) {
            if (vertices[i].x < bb[0]) bb[0] = vertices[i].x;
            if (vertices[i].y < bb[1]) bb[1] = vertices[i].y;
            if (vertices[i].x > bb[2]) bb[2] = vertices[i].x;
            if (vertices[i].y > bb[3]) bb[3] = vertices[i].y;
        }
        color[0] = vertices[numVertices - 1].r; color[1] = vertices[numVertices - 1].g;
        color[2] = vertices[numVertices - 1].b; color[3] = vertices[numVertices - 1].a;
        if (!p4gl_drawlog("im2d", (int)mode, count, bb, color, NULL)) return 1;
    }
    clip = im2d_canvas(vertices, numVertices, width, height, canvas, bounds);
    if (p4gl_aspect_width() != 1.0f) layout_log(sLastLayout, clip, vertices, numVertices, p4gl_render_state(P4GL_RS_TEXTURERASTER));
    if (sLastLayout == P4GL_LAYOUT_TV && width == 640 && height == 448) { /* line draws too: the frame's outline strips */
        vertices = tv_warp_vertices(vertices, numVertices);
        uploadVertices = vertices;
    }
    if (sLastLayout == P4GL_LAYOUT_PARTY && width == 640 && height == 448) {
        vertices = party_warp_vertices(vertices, numVertices);
        uploadVertices = vertices;
    }
    pw = width; ph = height;
    p4gl_target_pixel_size(&pw, &ph);
    nw = width; nh = height;
    if (!(sTargetOverrideW > 0 && sTargetOverrideH > 0) && width == 640 && height == 448)
        nw = (int)p4gl_aspect_native_width();
    if (width == 640 && height == 448 && !(sTargetOverrideW > 0 && sTargetOverrideH > 0)) {
        im2d_prewarm(pw, ph, nw, nh);
    }
    if (!line && (pw != nw || ph != nh)) {
        if (!im2d_prepare_texture(&texture)) return 0;
        prepared = 1;
        im2d_exact_context(width, height, pw, ph, nw, nh, canvas, bounds, clip, &texture);
        cells = cell_build(mode, vertices, indices, (uint32_t)count);
        if (cells < 0) return 0;
        if (sStatOn < 0) sStatOn = p4gl_gl_opt_in("P4PC_IM2D_CELLSTATS");
        if (cells && sStatOn && ++sStatDraws % 4000u == 0) {
            fprintf(stderr, "p4gl: im2d cells (rects, Mpx): tri-runs %llu | kind1 %llu %.2f kind2 %llu %.2f kind3 %llu %.2f kind4 %llu %.2f | a %llu %.2f b? %llu %.2f c %llu %.2f d-flat %llu %.2f dv %llu %.2f d-nearest %llu %.2f d-linear %llu %.2f d-cont %llu %.2f\n",
                    sStatCount[0], sStatCount[1], sStatArea[1] * 1e-6, sStatCount[2], sStatArea[2] * 1e-6, sStatCount[3], sStatArea[3] * 1e-6, sStatCount[4], sStatArea[4] * 1e-6,
                    sStatCount[8], sStatArea[8] * 1e-6, sStatCount[9], sStatArea[9] * 1e-6, sStatCount[10], sStatArea[10] * 1e-6, sStatCount[11], sStatArea[11] * 1e-6,
                    sStatCount[12], sStatArea[12] * 1e-6, sStatCount[13], sStatArea[13] * 1e-6, sStatCount[14], sStatArea[14] * 1e-6, sStatCount[15], sStatArea[15] * 1e-6);
        }
    }
    if (line) {
        if (!im2d_line_layout(mode, &uploadVertices, &uploadCount, indices, numIndices)) return 0;
    } else if (!cells) {
        ring = im2d_ring_bind(uploadVertices, uploadCount, indices, numIndices, &ringIndexOffset, &ringFirst);
        if (!ring) p4gl_glBindVertexArray(sVao);
    } else if (sCellIndexCount) {
        p4gl_glBindVertexArray(sVao); /* a rect-cell draw with no triangle runs only on the cell array (cell_bind): binding sVao first made every such draw switch back and forth */
    }
    if ((!cells || sCellIndexCount) && !ring) {
        p4gl_glBindBuffer(GL_ARRAY_BUFFER, sVbo);
        p4gl_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)uploadCount * sizeof(P4Sky2Vertex),
                          uploadVertices, GL_STREAM_DRAW);
    }
    if (cells) {
        cell_bind(0);
        p4gl_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)sCellCount * sizeof(CellRect), sCells, GL_STREAM_DRAW);
        if (sCellIndexCount) {
            p4gl_glBindVertexArray(sVao);
            p4gl_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sCellEbo);
            p4gl_glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)sCellIndexCount * sizeof(uint32_t),
                              sCellIndices, GL_STREAM_DRAW);
        }
    } else if (!line && indices && !ring) {
        p4gl_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sEbo);
        p4gl_glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)numIndices * sizeof(uint16_t), indices, GL_STREAM_DRAW);
    }
    if (!prepared && !im2d_prepare_texture(&texture)) return 0;
    im2d_gs_blend(line, numVertices);
    if (p4gl_sky_date()) {
        p4gl_date_trace("im2d", 0, 0, 0);
        p4gl_dest_alpha_snapshot(pw, ph);
    }
    p4gl_sky_apply_blend();
    if (sGsZf) {
        p4gl_glEnable(GL_BLEND);
        p4gl_glBlendEquation((sGsZf == 2 || sGsZf == 4) ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD);
        p4gl_glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ONE, GL_ZERO);
    }
    /* The dungeon map and the floor name are clipped by four untextured quads of alpha 0 around the box that write only Z: the tiles and letters drawn
     * after them fail the depth test outside the box. The PCSX2 GS dumps show those quads (TEST_1 517fb / 1801 of the game) reaching the GS as 517fa /
     * 51800, the alpha test off; with the game's own test (GEQUAL 0x80, AFAIL FB_ONLY, or NEVER) their alpha 0 would fail and write no Z, so nothing
     * would be clipped. That holds only for a draw whose vertices all have alpha 0 and that writes every colour channel. Other untextured draws that
     * write Z keep the game's test: the Compendium's description page lays a translucent panel (alpha 114 of 128: below AREF 0x7f, so AFAIL FB_ONLY
     * writes its colour and no Z) over the whole page, and the text, boxes and model drawn after it must not fail the depth test against it; with the
     * test off the panel wrote Z and hid the page. */
    zWrite = !line && p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 1u) != 0u;
    ateOff = !texture.textured && zWrite && p4gl_frame_mask_get() == 0u && p4rw_im2d_alpha_all_zero(vertices, numVertices);
    fbOnly = ateOff ? 0 : p4gl_gs_alpha_color_fail(p4gl_sky_test_raw(), &fbFunc, &fbRef);
    p4gl_depth_apply_values(p4gl_render_state_or(P4GL_RS_ZTESTENABLE, 1u) != 0u, zWrite);
    p4gl_glDisable(GL_CULL_FACE);
    p4gl_frame_mask_apply();
    if (texture.textured) {
        const uint32_t sampler = p4gl_texture_bound_sampler();

        p4rw_im2d_record((uint32_t)mode, gameVertices, numVertices, indices, numIndices, p4gl_render_state(P4GL_RS_TEXTURERASTER), &sampler,
                         ateOff, zWrite);
    } else {
        p4rw_im2d_record((uint32_t)mode, gameVertices, numVertices, indices, numIndices, 0u, NULL, ateOff, zWrite);
    }
    cull = fbOnly ? im2d_pass_cull(fbFunc, fbRef, line, cells, vertices, numVertices, indices, numIndices, &texture, 0) : 0u;
    if (p4gl_texpack_on && texture.textured && !ateOff && (fbOnly || p4gl_sky_alpha_func() != 0)) {
        /* a texture pack image: the alpha test as PCSX2 runs it (p4gl_texpack.h); a pass it leaves is drawn without the test */
        const unsigned forced = im2d_pass_cull(fbOnly ? fbFunc : p4gl_sky_alpha_func(), fbOnly ? fbRef : p4gl_sky_alpha_ref(), line, cells, vertices, numVertices,
                                               indices, numIndices, &texture, 1);
        if (forced == 2u || (fbOnly && forced == 1u)) {
            cull = forced;
        }
    }
    single = cull != 0u;
    sXTex = texture.textured != 0;
    sXCont = texture.textured != 0 && texture.continuous != 0;
    sXNoAlpha = (single ? 0 : fbOnly ? fbFunc : p4gl_sky_alpha_func()) == 0; /* the alpha function of both passes (nothing discards: the program has no alpha test) */
    for (int pass = 0; pass < (fbOnly ? 2 : 1) && ok; pass++) {
        const int alphaFunc = single || ateOff ? 0 : fbOnly ? fbFunc : p4gl_sky_alpha_func();
        const float alphaRef = single || ateOff ? 0.0f : fbOnly ? fbRef : p4gl_sky_alpha_ref();
        if (cull & (1u << pass)) continue; /* this draw covers no pixel */
        if (pass) {
            p4gl_glDepthMask(GL_FALSE);
            if (fbOnly == 3) p4gl_frame_mask_rgb_only();
        }
        if (cells) {
            for (uint32_t i = 0; i < sCellRunCount; i++) {
                const CellRun *run = &sCellRuns[i];
                const unsigned bit = 1u << run->cells;
                if (!(configured & bit)) {
                    if (!im2d_material(width, height, pw, ph, nw, nh, canvas, bounds, clip, 0, run->cells,
                                       alphaFunc, alphaRef, &texture)) { ok = 0; break; }
                    configured |= bit;
                    current = run->cells;
                } else if (current != run->cells) {
                    if (!select_program(p4gl_sky_date() != 0, 0, clip, run->cells)) { ok = 0; break; }
                    p4gl_glUseProgram(sProgram);
                    current = run->cells;
                }
                if (pass && !single && !(inverted & bit)) {
                    p4gl_glUniform1i(sAlphaInvertLocation, 1);
                    inverted |= bit;
                }
                if (run->cells) {
                    cell_bind(run->first);
                    p4gl_glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, (GLsizei)run->count);
                } else {
                    p4gl_glBindVertexArray(sVao);
                    p4gl_glDrawElements(GL_TRIANGLES, (GLsizei)run->count, GL_UNSIGNED_INT,
                                       (const void *)((size_t)run->first * sizeof(uint32_t)));
                }
            }
        } else {
            if (!materialDone) {
                if (!im2d_material(width, height, pw, ph, nw, nh, canvas, bounds, clip, line, 0,
                                   alphaFunc, alphaRef, &texture)) { ok = 0; break; }
                materialDone = 1;
            }
            if (pass && !single) p4gl_glUniform1i(sAlphaInvertLocation, 1);
            if (line) p4gl_glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, lineCount);
            else if (!indices) p4gl_glDrawArrays(mode, ringFirst, numVertices);
            else p4gl_glDrawElements(mode, numIndices, GL_UNSIGNED_SHORT, (const void *)ringIndexOffset);
        }
    }
    if (fbOnly && !single && ok) p4gl_glUniform1i(sAlphaInvertLocation, 0);
    p4gl_frame_mask_restore();
    p4gl_depth_restore();
    return ok;
}

/* ---- The Im2D quad batcher (Izanagi ac6fa1a53b / 5b383f70e6, the general HUD/UI part only: its halo fuser and exact GS blend are the TV world's) ----
 *
 * The HUD, the menus and the text are hundreds of one-quad draws a frame, each a buffer upload, a state sync and a driver draw. im2d_submit keeps the quads of a draw state in
 * a batch and draws a batch as one triangle list (im2d_draw with GL_TRIANGLES) when something else needs the frame buffer or the state changes: the picture is the one the quads
 * drew one by one, because
 *   - a quad joins a batch only when its game state (render states, ALPHA_1, ATEST_1, the frame mask, the clamp override, the layout scope) and target are the batch's;
 *   - when it cannot join the newest batch it may join an older one (up to NB_MAX_OPEN stay open) only if its box is disjoint (with a pixel of margin) from every batch it passes, so
 *     the order in which two quads that share a pixel are drawn never changes;
 *   - only draws that read nothing the earlier quads wrote (no frame or camera raster: those are asked for, drawn straight and flush first; no destination alpha test), do not
 *     depend on their own vertices' extent (the Z-only clip quads of the dungeon map: im2d_alpha_all_zero) and do not need a per-quad layout (the widescreen layouts and the HUD
 *     scale look at each quad as it is drawn: only the 4:3 picture without a HUD scale batches) go in;
 *   - everything that draws, copies, reads or changes what the batched quads sample or draw into flushes first (p4gl_im2d_flush: Atomic, Im3D and PTank draws, camera clears, render
 *     target changes, texture uploads, the frame's present, readbacks).
 * A quad that lies wholly outside the target covers no pixel and is dropped. P4PC_IM2D_BATCH=0 draws every quad by itself (A/B captures). */
#define NB_MAX_QUADS 256
#define NB_MAX_OPEN 8

static int nb_im2d_batch_on(void)
{
    static int v = -1;

    if (v < 0) v = p4gl_gl_feature("P4PC_IM2D_BATCH");
    return v;
}

typedef struct QuadBatch {
    int count;
    P4GlStateSnap state;
    int layout, layoutKey, layoutCmd, modelFit, movieFit;
    int width, height, pw, ph;
    float unionBox[4];
    P4Sky2Vertex verts[NB_MAX_QUADS * 6];
    float boxes[NB_MAX_QUADS][4];
} QuadBatch;

static QuadBatch sOpenBatches[NB_MAX_OPEN];
static int sOpenCount;
static int sInFlush;

static int nb_box_overlaps_pad(const float a[4], const float b[4], float pad)
{
    return !(a[2] + pad <= b[0] || b[2] + pad <= a[0] || a[3] + pad <= b[1] || b[3] + pad <= a[1]);
}

static int nb_state_same(const P4GlStateSnap *a, const P4GlStateSnap *b)
{
    if (a->skyAlpha1 != b->skyAlpha1 || a->skyTest1 != b->skyTest1 || a->frameMask != b->frameMask ||
        a->clampOverride != b->clampOverride || (a->clampOverride && a->clampValue != b->clampValue) ||
        a->rsHit != b->rsHit) return 0;
    for (int i = 0; i < 29; i++) {
        if (a->rs[i] != b->rs[i]) return 0;
    }
    return 1;
}

static void nb_flush_quad_batch(void)
{
    P4GlStateSnap cur;
    int oL, oK, oC, oM, oMv, nOpen;

    if (sOpenCount == 0) return;
    nOpen = sOpenCount;
    sOpenCount = 0;
    p4gl_state_save(&cur);
    oL = sLayout; oK = sLayoutKey; oC = sLayoutCommand; oM = sModelFit; oMv = sMovieFit;
    for (int b = 0; b < nOpen; b++) {
        QuadBatch *qb = &sOpenBatches[b];
        const int count = qb->count;

        if (count <= 0) continue;
        qb->count = 0;
        p4gl_state_restore(&qb->state);
        sLayout = qb->layout; sLayoutKey = qb->layoutKey; sLayoutCommand = qb->layoutCmd;
        sModelFit = qb->modelFit; sMovieFit = qb->movieFit;
        im2d_draw(GL_TRIANGLES, qb->verts, count * 6, NULL, 0);
    }
    p4gl_state_restore(&cur);
    sLayout = oL; sLayoutKey = oK; sLayoutCommand = oC; sModelFit = oM; sMovieFit = oMv;
}

void p4gl_im2d_flush(void)
{
    if (sInFlush || sOpenCount == 0) return;
    sInFlush = 1;
    nb_flush_quad_batch();
    sInFlush = 0;
}

/* A quad as the two triangles the rasteriser draws for it (a strip's second triangle has GL's winding, so the same pixels). */
static void nb_quad_to_tris(GLenum mode, const P4Sky2Vertex *v, const uint16_t *indices, P4Sky2Vertex out[6])
{
    if (indices != NULL) {
        if (mode == GL_TRIANGLES) {
            for (int i = 0; i < 6; i++) out[i] = v[indices[i]];
        } else if (mode == GL_TRIANGLE_FAN) {
            out[0] = v[indices[0]]; out[1] = v[indices[1]]; out[2] = v[indices[2]];
            out[3] = v[indices[0]]; out[4] = v[indices[2]]; out[5] = v[indices[3]];
        } else {
            out[0] = v[indices[0]]; out[1] = v[indices[1]]; out[2] = v[indices[2]];
            out[3] = v[indices[2]]; out[4] = v[indices[1]]; out[5] = v[indices[3]];
        }
    } else if (mode == GL_TRIANGLES) {
        memcpy(out, v, 6 * sizeof *out);
    } else if (mode == GL_TRIANGLE_FAN) {
        out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
        out[3] = v[0]; out[4] = v[2]; out[5] = v[3];
    } else {
        out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
        out[3] = v[2]; out[4] = v[1]; out[5] = v[3];
    }
}

static void nb_tris_box(const P4Sky2Vertex v[6], float out[4])
{
    float x0 = v[0].x, y0 = v[0].y, x1 = v[0].x, y1 = v[0].y;

    for (int i = 1; i < 6; i++) {
        if (v[i].x < x0) x0 = v[i].x;
        if (v[i].y < y0) y0 = v[i].y;
        if (v[i].x > x1) x1 = v[i].x;
        if (v[i].y > y1) y1 = v[i].y;
    }
    out[0] = x0; out[1] = y0; out[2] = x1; out[3] = y1;
}

/* Puts the quad (six vertices, box) into the newest open batch of its state, or into an older one it can reach without crossing a batch it overlaps, or into a new one. */
static void nb_open_batch_push(const P4GlStateSnap *curSt, int width, int height, int pw, int ph, const P4Sky2Vertex tris[6], const float box[4])
{
    int targetIdx = -1;
    QuadBatch *qb;

    /* Walk backward from the newest open batch: merge into the matching batch if it has room; a batch passed on the way must not overlap this quad. */
    for (int j = sOpenCount - 1; j >= 0; j--) {
        qb = &sOpenBatches[j];
        if (qb->width == width && qb->height == height && qb->pw == pw && qb->ph == ph &&
            qb->layout == sLayout && qb->layoutKey == sLayoutKey && qb->layoutCmd == sLayoutCommand &&
            qb->modelFit == sModelFit && qb->movieFit == sMovieFit && nb_state_same(&qb->state, curSt)) {
            if (qb->count < NB_MAX_QUADS) {
                targetIdx = j;
            }
            break; /* same state: this is the batch, or (full) the order stops here */
        }
        /* A pixel of margin (the tie bias and the cell edges). */
        if (nb_box_overlaps_pad(qb->unionBox, box, 1.0f)) {
            int ov = 0;

            for (int i = 0; i < qb->count; i++) {
                if (nb_box_overlaps_pad(qb->boxes[i], box, 1.0f)) { ov = 1; break; }
            }
            if (ov) break;
        }
    }
    if (targetIdx < 0) {
        if (sOpenCount >= NB_MAX_OPEN) {
            sInFlush = 1; nb_flush_quad_batch(); sInFlush = 0;
        }
        targetIdx = sOpenCount++;
        qb = &sOpenBatches[targetIdx];
        qb->count = 0;
        qb->state = *curSt;
        qb->layout = sLayout; qb->layoutKey = sLayoutKey; qb->layoutCmd = sLayoutCommand;
        qb->modelFit = sModelFit; qb->movieFit = sMovieFit;
        qb->width = width; qb->height = height; qb->pw = pw; qb->ph = ph;
        memcpy(qb->unionBox, box, sizeof qb->unionBox);
    }
    qb = &sOpenBatches[targetIdx];
    memcpy(&qb->verts[qb->count * 6], tris, 6 * sizeof *tris);
    memcpy(qb->boxes[qb->count], box, sizeof qb->boxes[0]);
    if (box[0] < qb->unionBox[0]) qb->unionBox[0] = box[0];
    if (box[1] < qb->unionBox[1]) qb->unionBox[1] = box[1];
    if (box[2] > qb->unionBox[2]) qb->unionBox[2] = box[2];
    if (box[3] > qb->unionBox[3]) qb->unionBox[3] = box[3];
    qb->count++;
}

/* Every Im2D draw of the game comes through here: a quad that can wait for its batch is kept, anything else flushes the batches and is drawn at once. */
/* A nearest texel on an exact boundary, as the GS picks it. The game hands the GS S = u * q (q = recipZ) computed with round-toward-zero floats, and where one end of
 * an axis has an inexact product the samples on a boundary take the texel below it, on every sample of the quad, the exact end included, whichever way the coordinate
 * runs. The shaders take the later texel (+1/64). The Answer's and the Journey's dungeon minimap draws 19-pixel tiles of 18-texel cells 18 pixels apart, turned by
 * quarter turns in their UVs: with the later texel a turned tile sat one or two pixels off its neighbour (dark seams and missing wall lines). Retail (Thebel 2F,
 * PCSX2): an upright tile and a turned one meet without an overlap, and an upright tile's first column is empty. Such an axis is moved 1/32 texel down, which is
 * 1/64 below the boundary after the shaders' bias. Applied to the minimap's cell tiles only (gSmapTexture): the other nearest-sampled art (bust-ups, cut-ins,
 * camp pages) has no retail comparison yet. */
#define P4_SMAP_TEXTURES 0x0095C0E0u /* gSmapTexture[9], the minimap's cell tiles (y_misc.c, smap/smap0..8.tmx) */
static int im2d_is_smap_tile(uint32_t raster)
{
    for (int i = 0; i < 9; i++) {
        const uint32_t texture = *(const uint32_t *)P4_G2H(P4_SMAP_TEXTURES + 4u * (uint32_t)i);

        if (texture != 0u && *(const uint32_t *)P4_G2H(texture) == raster) { /* RwTexture.raster */
            return 1;
        }
    }
    return 0;
}

static void im2d_gs_nearest_uv(P4Sky2Vertex *v, int32_t n, float texelsU, float texelsV)
{
    int axis;

    for (axis = 0; axis < 2; axis++) {
        const float texels = axis ? texelsV : texelsU;
        int inexact = 0;
        int32_t i;

        for (i = 0; i < n; i++) {
            const double product = (double)(axis ? v[i].v : v[i].u) * (double)v[i].recipZ;

            inexact |= (double)(float)product != product;
        }
        if (!inexact || !(texels > 0.0f)) {
            continue;
        }
        for (i = 0; i < n; i++) {
            float *c = axis ? &v[i].v : &v[i].u;

            *c -= 1.0f / (32.0f * texels);
        }
    }
}

static int32_t im2d_submit(GLenum mode, const P4Sky2Vertex *vertices, int32_t numVertices,
                           const uint16_t *indices, int32_t numIndices)
{
    const int32_t primCount = indices != NULL ? numIndices : numVertices;
    const int isQuad = (mode == GL_TRIANGLES && primCount == 6) ||
                       ((mode == GL_TRIANGLE_STRIP || mode == GL_TRIANGLE_FAN) && primCount == 4);
    P4Sky2Vertex clean[64];

    /* An untextured draw does not read the texture coordinates of its vertices, and the game leaves them as they were: nLineSetLayer (the stripes behind a menu)
     * stores the position, the reciprocal and the colour of a corner, and the other words of the 64-byte vertex are stack residue (a NaN on one update, a denormal
     * on the next). The rectangle's path through the cell transport followed that residue (cell_same_attributes fails on a NaN), and its edges moved by one
     * physical pixel from one update to the next (the camp menu's stripes). Zero them: the draw is then a function of what it draws. */
    if (numVertices > 0 && numVertices <= 64 && p4gl_render_state_or(P4GL_RS_TEXTURERASTER, 0u) == 0u) {
        memcpy(clean, vertices, (size_t)numVertices * sizeof clean[0]);
        for (int32_t i = 0; i < numVertices; i++) {
            clean[i].u = 0.0f;
            clean[i].v = 0.0f;
        }
        vertices = clean;
    } else if (numVertices > 0 && numVertices <= 64 && p4gl_render_state_or(P4GL_RS_TEXTUREFILTER, 2u) == 1u) {
        const uint32_t bound = p4gl_render_state_or(P4GL_RS_TEXTURERASTER, 0u);

        if (bound != 0u && im2d_is_smap_tile(bound)) {
            const P4RwRaster *raster = (const P4RwRaster *)P4_G2H(bound);

            memcpy(clean, vertices, (size_t)numVertices * sizeof clean[0]);
            im2d_gs_nearest_uv(clean, numVertices, (float)raster->width, (float)raster->height);
            vertices = clean;
        }
    }

    if (!nb_im2d_batch_on() || sInFlush || !isQuad || p4gl_drawlog_wanted() || p4gl_gs_log_on()) {
        p4gl_im2d_flush();
        return im2d_draw(mode, vertices, numVertices, indices, numIndices);
    }
    {
        const uint32_t alphaRaw = p4gl_sky_alpha_raw() & 0xffu;
        const uint32_t fbmsk = p4gl_frame_mask_get();
        /* The frame-feedback draws (a destination-alpha weighted blend, the alpha-only mask before it) read what the quads before them wrote: drawn straight. */
        const int feedback = alphaRaw == 0x54u || (alphaRaw == 0x44u && fbmsk == 0x00ffffffu);
        const uint32_t raster = p4gl_render_state(P4GL_RS_TEXTURERASTER);
        const P4RwRaster *r = raster != 0 ? (const P4RwRaster *)P4_G2H(raster) : NULL;
        const int isFrame = r != NULL && p4gl_raster_is_frame(r);
        const int isCamera = r != NULL && (r->cType & 15u) == 5u;
        int width = 0, height = 0;

        if (!feedback && !isFrame && !isCamera && p4gl_sky_date() == 0 && sMovieFit < 0 &&
            p4gl_aspect_width() == 1.0f && !hud_active()) {
            const int zWrite = p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 1u) != 0u;
            int32_t fbFunc = 0;
            float fbRef = 0.0f;
            const int fbOnly = p4gl_gs_alpha_color_fail(p4gl_sky_test_raw(), &fbFunc, &fbRef);

            if (!(zWrite && raster == 0u && fbmsk == 0u) && (fbOnly == 0 || fbFunc == 8)) {
                if (!p4gl_gl_prepare_draw()) {
                    return 1;
                }
                if (im2d_init() && p4gl_target_size(&width, &height)) {
                    float canvas[4], bounds[4];
                    const int clip = im2d_canvas(vertices, numVertices, width, height, canvas, bounds);
                    const int identity = !clip && canvas[0] == 1.0f && canvas[1] == 1.0f && canvas[2] == 0.0f && canvas[3] == 0.0f;

                    if (sLastLayout != P4GL_LAYOUT_TV && sLastLayout != P4GL_LAYOUT_PARTY) {
                        int pw = width, ph = height, nw = width, nh = height;
                        P4Sky2Vertex tris[6];
                        float qbox[4];

                        p4gl_target_pixel_size(&pw, &ph);
                        if (!(sTargetOverrideW > 0 && sTargetOverrideH > 0) && width == 640 && height == 448) nw = (int)p4gl_aspect_native_width();
                        nb_quad_to_tris(mode, vertices, indices, tris);
                        nb_tris_box(tris, qbox);
                        /* A quad wholly outside the target, under the identity 4:3 mapping, covers no pixel. */
                        if (identity && nw == width && nh == height &&
                            (qbox[2] <= -1.0f || qbox[0] >= (float)width + 1.0f ||
                             qbox[3] <= -1.0f || qbox[1] >= (float)height + 1.0f)) {
                            return 1;
                        }
                        {
                            P4GlStateSnap curSt;

                            p4gl_state_save(&curSt);
                            nb_open_batch_push(&curSt, width, height, pw, ph, tris, qbox);
                        }
                        return 1;
                    }
                }
            }
        }
    }
    p4gl_im2d_flush();
    return im2d_draw(mode, vertices, numVertices, indices, numIndices);
}

_Static_assert(P4_IM_LINES == GL_LINES && P4_IM_LINE_STRIP == GL_LINE_STRIP && P4_IM_TRIANGLES == GL_TRIANGLES &&
               P4_IM_TRIANGLE_STRIP == GL_TRIANGLE_STRIP && P4_IM_TRIANGLE_FAN == GL_TRIANGLE_FAN, "P4_IM_* are GL's primitive enums");

int32_t p4gl_im2d_submit(uint32_t mode, const P4Sky2Vertex *vertices, int32_t numVertices, const uint16_t *indices, int32_t numIndices)
{
    return im2d_submit((GLenum)mode, vertices, numVertices, indices, numIndices);
}


/* The Sofdec task submits through this seam, so movie policy cannot affect
 * dialogue portraits, event letterboxes or an unrelated 640-wide texture. */
int32_t p4gl_movie_draw(int32_t primitive, uint8_t *vertices, int32_t count)
{
    const int oldMovieFit = sMovieFit, oldLayout = sLayout, oldModelFit = sModelFit;
    sMovieFit = p4cfg_video()->movieFit;
    sLayout = P4GL_LAYOUT_CENTER;
    sModelFit = 0;
    const int32_t result = func_004edba0(primitive, vertices, count);
    sMovieFit = oldMovieFit;
    sLayout = oldLayout;
    sModelFit = oldModelFit;
    return result;
}

void p4gl_im2d_context_lost(void)
{
    sOpenCount = 0; /* the batched quads' buffers and textures went with the context */
    sInFlush = 0;
    memset(sProgs, 0, sizeof sProgs);
    memset(sZfProgs, 0, sizeof sZfProgs);
    sProgram = 0;
    sDestTexture = 0;
    sDestW = sDestH = 0;
    sVao = sLineVao = sVbo = sEbo = 0;
    sRingVao = sRingVaoBuffer = 0;
    free(sLineVertices);
    sLineVertices = NULL;
    sLineCapacity = 0;
    sCellVao = sCellVbo = sCellEbo = 0;
    free(sCells); free(sCellRuns); free(sCellIndices);
    sCells = NULL; sCellRuns = NULL; sCellIndices = NULL;
    sCellCapacity = sCellRunCapacity = sCellIndexCapacity = 0;
    sCellCount = sCellRunCount = sCellIndexCount = 0;
    sCellBase = SIZE_MAX;
    sReady = sFailed = 0;
    sPrewarmKey = -1;
}

/* P4PC_GL_SHADERCHECK (p4gl_gl.c): every Im2D program: destination alpha test or the exact ADD/SUB or neither; AA1 line, clipped canvas
 * and rect cells; and the exact-cell programs with every one of their four switches. */
void p4gl_im2d_shadercheck(int *built, int *failed)
{
    const int tex = sXTex, cont = sXCont, noAlpha = sXNoAlpha, exactInt = sXInt;

    for (int zf = 0; zf < 2; zf++) {
        for (int date = 0; date < 2 - zf; date++) {
            for (int cells = 0; cells <= 4; cells++) {
                for (int form = 0; form < (cells >= 3 ? 16 : 4); form++) {
                    ImProgram program;

                    memset(&program, 0, sizeof program);
                    sXTex = cells >= 3 && (form & 1) != 0;
                    sXCont = cells >= 3 && (form & 2) != 0;
                    sXNoAlpha = cells >= 3 && (form & 4) != 0;
                    sXInt = cells >= 3 && (form & 8) != 0;
                    if (build_variant_program(&program, date, cells >= 3 ? 0 : form & 1, cells >= 3 ? 0 : (form >> 1) & 1, cells, zf)) {
                        (*built)++;
                        p4gl_glDeleteProgram(program.program);
                    } else {
                        (*failed)++;
                        fprintf(stderr, "p4gl: shader check: Im2D zf=%d date=%d cells=%d form=%d refused\n", zf, date, cells, form);
                    }
                }
            }
        }
    }
    sXTex = tex, sXCont = cont, sXNoAlpha = noAlpha, sXInt = exactInt;
    p4gl_glUseProgram(0);
}
