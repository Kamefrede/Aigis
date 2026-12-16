/* The OpenGL side of the render state: blending, depth, colour mask and culling from the state that
 * p4rw_state.c records, and the draw log of the GL draws. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4gl.h"
#include "p4gl_gl.h"
#include "p4pc/gmem.h"
#include "p4pc/platform.h"
#include "p4pc/lockstep.h"

static int sSkyBlendWarned;

/* Derived from sky2hook src/rw_to_gl.cpp (gsAlphaToBlend), tge-was-taken, reused with permission;
 * see third_party/README.md.
 *
 * GS ALPHA register to GL blending. The register is (A - B) * C / 128 + D with A, B, D picking Cs
 * (0), Cd (1) or zero (2) and C picking As (0), Ad (1) or FIX (2). reg holds A, B, C, D in bits
 * 0-7 and FIX in bits 32-39. Mapped combinations: over (A=Cs, B=Cd, D=Cd; 0x44), additive (A=Cs,
 * B=0, D=Cd; 0x48), subtractive (A=0, B=Cs, D=Cd; 0x42, reverse subtract), modulate (A=Cs, B=0,
 * D=0) and keep-destination (A=0, B=0, D=Cd). All zero fields give Cs, which is blending off.
 * Anything else (the FIX+1 over-bright combination A=Cs, B=Cd, C=FIX, D=Cs, and unused fields)
 * blends as source-alpha over and logs once. The alpha channel takes the source alpha (GS: the frame buffer alpha is As, not blended).
 * DATE is handled by the draw shaders rather than by the blend state. */
void p4gl_gs_alpha_apply(uint64_t reg)
{
    const uint32_t fieldA = (uint32_t)(reg & 3u);
    const uint32_t fieldB = (uint32_t)((reg >> 2) & 3u);
    const uint32_t fieldC = (uint32_t)((reg >> 4) & 3u);
    const uint32_t fieldD = (uint32_t)((reg >> 6) & 3u);
    const float fix = (float)((reg >> 32) & 0xffu) / 128.0f;
    GLenum cf;
    GLenum cf1m;
    GLenum equation = GL_FUNC_ADD;
    GLenum src;
    GLenum dst;

    if ((reg & 0xffu) == 0u) {
        p4gl_glDisable(GL_BLEND);
        return;
    }
    cf = fieldC == 0u ? GL_SRC_ALPHA : fieldC == 1u ? GL_DST_ALPHA : GL_CONSTANT_ALPHA;
    cf1m = fieldC == 0u ? GL_ONE_MINUS_SRC_ALPHA : fieldC == 1u ? GL_ONE_MINUS_DST_ALPHA
                                                                 : GL_ONE_MINUS_CONSTANT_ALPHA;
    if (fieldA == 0u && fieldB == 1u && fieldD == 1u) {
        src = cf;
        dst = cf1m;
    } else if (fieldA == 0u && fieldB == 2u && fieldD == 1u) {
        src = cf;
        dst = GL_ONE;
    } else if (fieldA == 2u && fieldB == 0u && fieldD == 1u) {
        equation = GL_FUNC_REVERSE_SUBTRACT;
        src = cf;
        dst = GL_ONE;
    } else if (fieldA == 0u && fieldB == 2u && fieldD == 2u) {
        src = cf;
        dst = GL_ZERO;
    } else if (fieldA == 2u && fieldB == 2u && fieldD == 1u) {
        src = GL_ZERO;
        dst = GL_ONE;
    } else {
        if (!sSkyBlendWarned) {
            fprintf(stderr, "p4gl: GS ALPHA 0x%02x has no GL blend mapping; using source-alpha blend\n",
                    (unsigned)(reg & 0xffu));
            sSkyBlendWarned = 1;
        }
        src = GL_SRC_ALPHA;
        dst = GL_ONE_MINUS_SRC_ALPHA;
    }
    p4gl_glEnable(GL_BLEND);
    p4gl_glBlendEquation(equation);
    p4gl_glBlendColor(0.0f, 0.0f, 0.0f, fix);
    /* The GS blends the colour only; the alpha channel of the frame buffer receives the source alpha, which later
     * draws read back as Ad. */
    p4gl_glBlendFuncSeparate(src, dst, GL_ONE, GL_ZERO);
}

/* The RpSky ALPHA_1 state as a GS register: A, B, C, D in the low byte, FIX moved from bits 24-31
 * of the render-state word to bits 32-39 of the register. */
void p4gl_sky_apply_blend(void)
{
    p4gl_gs_alpha_apply((uint64_t)(p4gl_sky_alpha_raw() & 0xffu) | ((uint64_t)(p4gl_sky_alpha_raw() & 0xff000000u) << 8));
}

/* Depth test and depth write for the draw paths that follow them (Im3D, PTank). Test off with write
 * on draws with an always-pass depth test, as the PS2 GS does with ZTST ALWAYS. The caller undoes
 * it with p4gl_depth_restore. */
void p4gl_depth_apply_values(int zTest, int zWrite)
{
    if (zTest) {
        p4gl_glEnable(GL_DEPTH_TEST);
        p4gl_glDepthFunc(GL_LEQUAL);
    } else if (zWrite) {
        p4gl_glEnable(GL_DEPTH_TEST);
        p4gl_glDepthFunc(GL_ALWAYS);
    } else {
        p4gl_glDisable(GL_DEPTH_TEST);
    }
    p4gl_glDepthMask(zWrite ? GL_TRUE : GL_FALSE);
}

/* RwRenderState ZTESTENABLE and ZWRITEENABLE as set by the game. */
void p4gl_depth_apply(void)
{
    p4gl_depth_apply_values(p4gl_render_state_or(P4GL_RS_ZTESTENABLE, 1u) != 0u,
                            p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 0u) != 0u);
}

/* The other GL paths and the framebuffer clear assume depth writes on and LEQUAL. */
void p4gl_depth_restore(void)
{
    p4gl_glDepthMask(GL_TRUE);
    p4gl_glDepthFunc(GL_LEQUAL);
}

/* TEST_1 with ATST NEVER and AFAIL = RGB_ONLY (0x33001 / 0x53001, the title's glow sprites): every fragment fails the alpha test,
 * and a failing fragment updates the colour but not the frame buffer's alpha (nor Z). Such a draw never writes alpha. */
static int rgb_only_never(void)
{
    return (p4gl_sky_test_raw() & 1u) != 0u && ((p4gl_sky_test_raw() >> 1) & 7u) == 0u && ((p4gl_sky_test_raw() >> 12) & 3u) == 3u;
}

/* TEST_1 with ATST NEVER and AFAIL = ZB_ONLY (0x2001 | aref << 4: the dream battle's TV-outline passes): every fragment fails and
 * only its Z is written, so a Z-only draw. The later ZTST GEQUAL draws (the noise, the command menu's bar) then show only
 * where this Z lets them. */
static int zb_only_never(void)
{
    return (p4gl_sky_test_raw() & 1u) != 0u && ((p4gl_sky_test_raw() >> 1) & 7u) == 0u && ((p4gl_sky_test_raw() >> 12) & 3u) == 2u;
}

static int sColorMaskSet;

void p4gl_frame_mask_apply(void)
{
    const int noAlpha = rgb_only_never();

    if (zb_only_never()) {
        p4gl_glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        sColorMaskSet = 1;
    } else if (p4gl_frame_mask_get() != 0u || noAlpha) {
        p4gl_glColorMask((p4gl_frame_mask_get() & 0x000000ffu) != 0x000000ffu,
                         (p4gl_frame_mask_get() & 0x0000ff00u) != 0x0000ff00u,
                         (p4gl_frame_mask_get() & 0x00ff0000u) != 0x00ff0000u,
                         !noAlpha && (p4gl_frame_mask_get() & 0xff000000u) != 0xff000000u);
        sColorMaskSet = 1;
    }
}

void p4gl_frame_mask_rgb_only(void)
{
    p4gl_glColorMask((p4gl_frame_mask_get() & 0x000000ffu) != 0x000000ffu,
                     (p4gl_frame_mask_get() & 0x0000ff00u) != 0x0000ff00u,
                     (p4gl_frame_mask_get() & 0x00ff0000u) != 0x00ff0000u, GL_FALSE);
    sColorMaskSet = 1;
}

void p4gl_frame_mask_restore(void)
{
    if (sColorMaskSet) {
        p4gl_glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        sColorMaskSet = 0;
    }
}

/* RwRenderState CULLMODE (rwCULLMODECULLNONE 1, CULLBACK 2, CULLFRONT 3; unset is none). RenderWare
 * follows the Direct3D convention: a triangle is front-facing when its vertices run clockwise on its
 * screen, whose y axis points down. The port's clip space has y up (and mirrors x, see
 * p4gl_camera_object_matrix, which together keep RenderWare's orientation), so front is
 * counter-clockwise in GL: GL_CCW. Checked on the model m001_005.RMD, whose closed solids come out
 * complete under CULLBACK. Applied per draw by the atomic and Im3D paths; PTank quads are never
 * culled. */
void p4gl_cull_apply(void)
{
    const uint32_t mode = p4gl_render_state_or(P4GL_RS_CULLMODE, 1u);

    if (mode == 2u || mode == 3u) {
        p4gl_glEnable(GL_CULL_FACE);
        p4gl_glFrontFace(GL_CCW);
        p4gl_glCullFace(mode == 2u ? GL_BACK : GL_FRONT);
    } else {
        p4gl_glDisable(GL_CULL_FACE);
    }
}

/* P4PC_DRAW_LOG=<first>[-<last>]: one line per draw of the presented frames first..last, in the GS terms of the PCSX2 GS-dump draw list, so that a port frame and a retail GS dump read side
 * by side: the draw path, primitive, vertex count, the screen bounding box (Im2D: pixels; the 3D paths pass none), the last vertex colour, the texture raster, the blend
 * (ALPHA_1 A B C D and FIX; the blend itself is on only with VERTEXALPHAENABLE), the alpha test, depth test and write, the frame mask and fog. */
/* P4PC_DRAW_LOG=<first>[-<last>] (or `all` for the viewer, whose flips are not scene frames) prints one DRAWLOG line per GL draw of those flips: the path (im2d, im3d, atomic), the primitive,
 * the vertex or index count, the 2D bounding box and colour, the texture, the alpha blend, the alpha test (TEST_1), the depth
 * flags, the frame mask and the fog flag; an atomic's line is followed by its material. A PCSX2 GS dump of retail decodes to
 * a draw list in the same terms. P4PC_DRAW_UPTO=<n> draws only the first n draws of each logged flip and P4PC_DRAW_SKIP=<k>
 * leaves draw k of each out: that shows which draw makes a pixel. Returns 0 when the draw is to be left out. */
static unsigned long sDrawNumber;

/* The viewer calls this at the start of every scene frame (drawWindow): its flips do not count frames. */
void p4gl_drawlog_frame(void)
{
    sDrawNumber = 0;
}

static int sDrawParsed, sDrawFirst = -1, sDrawLast = -1, sDrawUpto = -1, sDrawSkip = -1;

static void drawlog_parse(void)
{
    const char *e;

    if (sDrawParsed) {
        return;
    }
    sDrawParsed = 1;
    e = getenv("P4PC_DRAW_LOG");
    if (e != NULL) {
        sDrawFirst = atoi(e);
        sDrawLast = strchr(e, '-') != NULL ? atoi(strchr(e, '-') + 1) : sDrawFirst;
        if (strcmp(e, "all") == 0) {
            sDrawFirst = 0;
            sDrawLast = 0x7fffffff; /* every draw the viewer's draw window lets through */
        }
    }
    if (getenv("P4PC_DRAW_UPTO") != NULL) {
        sDrawUpto = atoi(getenv("P4PC_DRAW_UPTO"));
    }
    if (getenv("P4PC_DRAW_SKIP") != NULL) {
        sDrawSkip = atoi(getenv("P4PC_DRAW_SKIP"));
    }
}

/* Whether p4gl_drawlog would log or count this draw: the callers format their `extra` text only then (an atomic's material line cost a snprintf per draw, a few
 * percent of a phone's game thread in a crowd, for a log nobody had switched on). */
int p4gl_drawlog_wanted(void)
{
    drawlog_parse();
    return ((sDrawFirst >= 0 && (int)p4pc_flip_count() >= sDrawFirst && (int)p4pc_flip_count() <= sDrawLast) || p4pc_lockstep_draw_active()) && p4gl_gl_draw_enabled();
}

int p4gl_drawlog(const char *path, int primType, int numVerts, const float *bbox, const float *rgba, const char *extra)
{
    static uint32_t lastFlip = ~0u;
    const uint32_t tex = p4gl_render_state_or(P4GL_RS_TEXTURERASTER, 0u);
    char box[64] = "", col[24] = "", texs[96] = "untextured";
    char line[1024];
    int logThis;
    int first, last, upto, skip;
    unsigned long n;

    drawlog_parse();
    first = sDrawFirst;
    last = sDrawLast;
    upto = sDrawUpto;
    skip = sDrawSkip;
    logThis = first >= 0 && (int)p4pc_flip_count() >= first && (int)p4pc_flip_count() <= last;
    if ((!logThis && !p4pc_lockstep_draw_active()) || !p4gl_gl_draw_enabled()) {
        return 1; /* not a logged flip, or a frame the viewer's P4PC_DRAW_WINDOW does not draw */
    }
    if (p4pc_flip_count() != lastFlip) {
        lastFlip = p4pc_flip_count();
        sDrawNumber = 0; /* the draw number counts within a flip, so P4PC_DRAW_UPTO and P4PC_DRAW_SKIP act on every logged flip alike */
    }
    n = sDrawNumber++;
    if (bbox != NULL) {
        snprintf(box, sizeof box, "(%4.0f,%4.0f)-(%4.0f,%4.0f)", (double)bbox[0], (double)bbox[1], (double)bbox[2], (double)bbox[3]);
    }
    if (rgba != NULL) {
        snprintf(col, sizeof col, "%02x%02x%02x%02x", (unsigned)(rgba[0] + 0.5f), (unsigned)(rgba[1] + 0.5f), (unsigned)(rgba[2] + 0.5f), (unsigned)(rgba[3] + 0.5f));
    }
    if (tex != 0) {
        const P4RwRaster *r = (const P4RwRaster *)P4_G2H(tex);

        snprintf(texs, sizeof texs, "tex %08x %dx%d d%d type%d fmt%02x%s", (unsigned)tex, (int)r->width, (int)r->height, (int)r->depth, (int)(r->cType & 15u), (unsigned)r->cFormat,
                 p4gl_raster_is_frame(r) ? " FRAME" : "");
    }
    snprintf(line, sizeof line, "DRAWLOG flip %u #%lu %-6s prim %d x%-4d %s rgba %s | %s | alpha %u%u%u%u fix %02x %s | test %04x | z%c%c | fbmsk %08x | fog %u\n", p4pc_flip_count(), n, path, primType,
            numVerts, box, col, texs, (unsigned)(p4gl_sky_alpha_raw() & 3u), (unsigned)((p4gl_sky_alpha_raw() >> 2) & 3u), (unsigned)((p4gl_sky_alpha_raw() >> 4) & 3u), (unsigned)((p4gl_sky_alpha_raw() >> 6) & 3u),
            (unsigned)(p4gl_sky_alpha_raw() >> 24), p4gl_render_state_or(P4GL_RS_VERTEXALPHAENABLE, 0u) ? "ABE" : "opaque", (unsigned)p4gl_sky_test_raw(), p4gl_render_state_or(P4GL_RS_ZTESTENABLE, 1u) ? 'T' : '-',
            p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 1u) ? 'W' : '-', (unsigned)p4gl_frame_mask_get(), (unsigned)p4gl_render_state_or(P4GL_RS_FOGENABLE, 0u));
    p4pc_lockstep_drawline(line);
    if (logThis) fputs(line, stderr);
    if (extra != NULL) {
        if (logThis) fprintf(stderr, "        %s\n", extra);
        p4pc_lockstep_drawline(extra);
        p4pc_lockstep_drawline("\n");
    }
    /* P4PC_DRAW_UPTO=<n> draws only the first n draws of the logged frames; P4PC_DRAW_SKIP=<k> leaves out draw k: which draw makes a difference. */
    return !logThis || !((upto >= 0 && (int)n >= upto) || (skip >= 0 && (int)n == skip));
}
