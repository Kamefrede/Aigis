/* RwIm3D on OpenGL 3.3 core (replaces the sky2 transform and render pipelines; docs/renderer_port.md
 * section 9). The six RwIm3D entry points (overrides/00410420.c, 004104d0.c, 00410520.c, 004106a0.c,
 * 00410800.c, 00410930.c) keep the retail state block and call this file for the draw.
 *
 * RwIm3DTransform copies the caller's RwIm3DVertex array (RxObjSpace3DVertex, 36 bytes: position
 * @0, RGBA bytes @12, normal @16, uv @28) and moves it to clip space with the object-to-world
 * matrix and the camera of the open update (p4gl_camera_object_matrix), exactly once. Every
 * RwIm3DRender* call between Transform and End draws from that buffer with its own program.
 * Triangles and native-density lines are clipped by the GPU; scaled lines are clipped before
 * expanding to virtual-pixel-wide quads, since GLES only guarantees one-physical-pixel lines.
 * ALLOPAQUE (a hint that the vertices are opaque) does not change the alpha: the vertex alpha is blended as the vertex carries it, because the game
 * hands ALLOPAQUE vertices with real alpha (the Persona cards of Shuffle Time and the social-link panels draw their glow layers with ALPHA 0x48
 * at vertex alpha 76 and an animated level; forcing 1 made those layers three times too bright, issue 18). The uv are always read from the vertex, whatever the VERTEXUV flag says: the
 * retail PS2 vertex always carries them and the sky pipeline passes them through (P4's shadow
 * projection passes flags without the bit and still needs its texcoords; sky2hook measured the
 * flag-gated read as worse, src/pipelines/im3d/im3d.cpp). Vertex colour modulates the texel of the
 * raster TEXTURERASTER names. Blending and the alpha test follow RpSky ALPHA_1 and TEST_1; the depth
 * test and depth write follow RwRenderState ZTESTENABLE and ZWRITEENABLE.
 *
 * The shared clip-space draw at the end also serves the PTank node (src/render/p4gl_ptank.c).
 * Draw-state choices here (uv always read, depth defaults, GS blend and test decoding) follow
 * sky2hook src/pipelines/im3d/im3d.cpp, tge-was-taken, reused with permission; see
 * third_party/README.md. */
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4gl.h"
#include "p4gl_gl.h"
#include "p4gl_profile.h"
#include "p4gl_date_rect.h"
#include "p4gl_gsblend.h"

#define P4_IM3D_VERTEX_BYTES 36u
#define P4_IM3D_OFF_COLOR 12u
#define P4_IM3D_OFF_UV 28u

/* RwPrimitiveType (decomp/include/rw/sky2/rwplcore.h). */
#define P4_PRIM_LINELIST 1
#define P4_PRIM_POLYLINE 2
#define P4_PRIM_TRILIST 3
#define P4_PRIM_TRISTRIP 4
#define P4_PRIM_TRIFAN 5

static const char kIm3DVertexSource[] =
    "layout(location = 0) in vec4 aPos;\n"
    "layout(location = 1) in vec4 aCol;\n"
    "layout(location = 2) in vec2 aUv;\n"
    "out vec4 vCol;\n"
    "out float vColorW;\n"
    "out vec2 vUv;\n"
    "out float vFog;\n"
    "uniform vec4 uFog;\n"
    "void main() {\n"
    "    gl_Position = aPos;\n"
    "    /* The vertex fog byte, linear in the camera depth as the atomic shader computes it (affine in screen space like the colour). */\n"
    "    vFog = clamp((uFog.y - aPos.w) / max(uFog.y - uFog.x, 1e-3), 0.0, 1.0) * aPos.w;\n"
    "    /* Screen-affine GS RGBA, without a GLES noperspective extension. */\n"
    "    vCol = aCol * aPos.w;\n"
    "    vColorW = aPos.w;\n"
    "    vUv = aUv;\n"
    "}\n";

/* The Im3D fragment program and its exact-blend variant share everything up to the output stage (IM3D_FS_HEAD, IM3D_FS_MAIN). */
#define IM3D_FS_HEAD \
    "in vec4 vCol;\n" \
    "in float vColorW;\n" \
    "in vec2 vUv;\n" \
    "in float vFog;\n" \
    "uniform vec4 uFog;\n" \
    "uniform vec3 uFogColor;\n" \
    "uniform sampler2D uTex;\n" \
    "uniform int uTextured;\n" \
    "uniform int uBorder;\n" \
    "uniform vec4 uMatColor;\n" \
    "uniform int uAlphaFunc;\n" \
    "uniform float uAlphaRef;\n" \
    "uniform int uAlphaInvert;\n" \
    "bool alphaPasses(float a) {\n" \
    "    float t = p4GsAlpha(a);\n" \
    "    if (uAlphaFunc == 8) return false;\n" \
    "    if (uAlphaFunc == 2) return t < uAlphaRef;\n" \
    "    if (uAlphaFunc == 3) return t <= uAlphaRef;\n" \
    "    if (uAlphaFunc == 4) return t == uAlphaRef;\n" \
    "    if (uAlphaFunc == 5) return t >= uAlphaRef;\n" \
    "    if (uAlphaFunc == 6) return t > uAlphaRef;\n" \
    "    if (uAlphaFunc == 7) return t != uAlphaRef;\n" \
    "    return true;\n" \
    "}\n"

#define IM3D_FS_MAIN \
    "void main() {\n" \
    "    ivec3 q = ivec3(0);\n" \
    "    vec4 c = (vCol / vColorW) * uMatColor;\n" \
    "    if (uTextured != 0) {\n" \
    "        c *= (uBorder != 0) ? p4SampleBorder(uTex, vUv, uBorder) : texture(uTex, vUv);\n" \
    "    }\n" \
    "    /* The GS computes the fragment alpha as an integer (texel alpha * vertex alpha >> 7): the PTank rain haze (texel alpha 2 to 4 of 128) blends a third less than the float product. */\n" \
    "    c.a = floor(p4GsAlpha(c.a)) / 128.0;\n" \
    "    if (uAlphaFunc != 0 && alphaPasses(c.a) == (uAlphaInvert != 0)) {\n" \
    "        discard;\n" \
    "    }\n" \
    "    if (uFog.z != 0.0) {\n" \
    "        /* The GS fog stage as the atomic shader applies it: C = FOGCOL + ((C - FOGCOL) * F >> 8) on the 8-bit colour and fog byte. */\n" \
    "        ivec3 c8 = ivec3(floor(clamp(c.rgb, 0.0, 1.0) * 255.0 + 1.0 / 512.0));\n" \
    "        int f8 = int(floor(clamp(vFog / vColorW, 0.0, 1.0) * 255.0 + 0.5));\n" \
    "        ivec3 fc8 = ivec3(floor(uFogColor * 255.0 + 0.5));\n" \
    "        q = fc8 + (((c8 - fc8) * f8) >> 8);\n" \
    "        c.rgb = (vec3(q) + 1.0 / 128.0) / 255.0;\n" \
    "    }\n"

static const char kIm3DFragmentSource[] =
    IM3D_FS_HEAD
    "uniform int uBlended;\n"
    "out vec4 fragColor;\n"
    IM3D_FS_MAIN
    "    if (uBlended == 0) {\n"
    "        /* An opaque draw is the frame buffer's colour: the 8-bit step, written a quarter step above it, which truncating and rounding conversions both turn into the step. */\n"
    "        if (uFog.z == 0.0) q = clamp(ivec3(floor(c.rgb * 255.0 + 1.0 / 512.0)), ivec3(0), ivec3(255));\n"
    "        fragColor = vec4((vec3(q) + 0.25) / 255.0, c.a);\n"
    "        return;\n"
    "    }\n"
    "#ifdef P4_ROUND_BIAS\n"
    "    c.rgb = p4GsTruncate(c.rgb);\n"
    "#endif\n"
    "    fragColor = c;\n"
    "}\n";

/* The GS's alpha blend of a PTank draw (ALPHA_1 0x44: Cd + ((Cs - Cd) * As >> 7) in whole 8-bit steps, arithmetic shift, so every layer floors) computed here instead of by the GL
 * blend, which rounds each layer to nearest: the rain's haze is dozens of layers of fragment alpha 2 to 4 of 128 over one pixel, and the rounding made them 2.5 levels brighter than
 * the PS2 and, where one more layer overlapped, columns (public issue 34). The destination is the frame buffer through GL_EXT_shader_framebuffer_fetch (P4_FETCH, ES) or a copy of the
 * pixels the draw covers on texture unit 1 (the draw is split into layers of quads that overlap no earlier quad of their layer: clip_draw_exact). The result is written a quarter step
 * above its step, which truncating and rounding conversions both turn into the exact integer step; the alpha is the source's, as the GL blend wrote it. mediump (s16 on Adreno 650) holds
 * every product: |cs - cd| * as <= 255 * 128 = 32640. */
static const char kIm3DExactFragmentSource[] =
    IM3D_FS_HEAD
    "#ifdef P4_FETCH\n"
    "layout(location = 0) inout vec4 fragColor;\n"
    "#define P4_MP mediump\n"
    "#else\n"
    "uniform sampler2D uDest;\n"
    "out vec4 fragColor;\n"
    "#define P4_MP\n"
    "#endif\n"
    IM3D_FS_MAIN
    "    {\n"
    "#ifdef P4_FETCH\n"
    "        P4_MP ivec3 cd = ivec3(fragColor.rgb * 255.0 + 0.5);\n"
    "#else\n"
    "        P4_MP ivec3 cd = ivec3(texelFetch(uDest, ivec2(gl_FragCoord.xy), 0).rgb * 255.0 + 0.5);\n"
    "#endif\n"
    "        P4_MP ivec3 cs = clamp(ivec3(floor(c.rgb * 255.0 + 1.0 / 512.0)), ivec3(0), ivec3(255));\n"
    "        P4_MP int w = clamp(int(floor(c.a * 128.0 + 0.5)), 0, 128);\n"
    "        P4_MP ivec3 r = clamp(cd + (((cs - cd) * w) >> 7), ivec3(0), ivec3(255));\n"
    "        fragColor = vec4((vec3(r) + 0.25) / 255.0, c.a);\n"
    "    }\n"
    "}\n";

/* The cheap form of the exact PTank blend (P4PC_PTANK_EXACT=0): the GL blend (SRC_ALPHA, ONE_MINUS_SRC_ALPHA) rounds a layer to nearest where the GS floors it, and rounding the real
 * sum x = Cd + (Cs - Cd) * a minus half a step is floor(x), so the program lowers the source colour by half a step over a (64 / As steps, As the 0..128 fragment alpha): no frame buffer
 * read at all. Exact while the lowered colour stays inside 0..255 and the blend's own factor and sum are not coarser than the step (the PTank haze: As 2 to 4); with As above 16 (the
 * source quantisation would no longer be small against a step) or a source darker than the bias the layer rounds as the plain blend does. */
static const char kIm3DBiasFragmentSource[] =
    IM3D_FS_HEAD
    "out vec4 fragColor;\n"
    IM3D_FS_MAIN
    P4GL_PTANK_BIAS_STMT
    "    fragColor = c;\n"
    "}\n";

static P4ClipVertex *sClip;   /* transformed vertices of the open Transform/End pair */
static uint32_t sCount;           /* vertices in sClip */
static uint32_t sCapacity;        /* allocated vertices in sClip */
static int sUploaded;             /* sVbo holds sClip */

static int sReady;
static int sFailed;
static GLuint sProgram;
/* The uniform locations of one of the two programs (the plain one, and the exact-blend one of the PTank draws). */
typedef struct Im3DLocs {
    GLint tex, textured, border, matColor, alphaFunc, alphaRef, alphaInvert, fog, fogColor, dest, blended;
} Im3DLocs;
static Im3DLocs sPlainLocs;
static Im3DLocs sExactLocs;
static GLuint sExactProgram;
static int sExactState;   /* the exact-blend program: 0 not built yet, 1 ready, -1 failed */
static int sExactFetch;   /* the exact program reads the frame buffer (P4_FETCH) instead of a copy */
static int sExactBias;    /* the "bias" program (kIm3DBiasFragmentSource) stands in for the exact one: the GL blend stays on */
static int sExactMode;    /* the draw in progress blends exactly: 0 no, 1 with the fetch program, 2 with the copy (set by clip_draw_exact) */
static GLuint sVao;
static GLuint sVbo;
static GLuint sEbo;
static P4ClipVertex *sLineVertices;
static uint32_t *sLineIndices;
static uint32_t sLineCapacity; /* segments; scratch and immutable quad index pattern */
static GLuint sLineEbo;
static uint32_t sLineGpuCapacity;

static float f32_at(const uint8_t *base, size_t off)
{
    float value;

    memcpy(&value, base + off, sizeof value);
    return value;
}

/* Copies numVerts vertices and moves them to clip space. numVerts is the 16-bit count the retail
 * transform node reads, so the caller passes the truncated value. */
int p4gl_im3d_transform(const void *verts, uint32_t numVerts, const void *ltm, uint32_t flags)
{
    const uint8_t *src = verts;
    const void *camera = p4gl_camera_current();
    float m[4][4];
    float mvp[16];
    uint32_t i;

    (void)flags; /* the Transform flags carry nothing the clip-space copy needs (ALLOPAQUE leaves the alpha alone, see the header) */
    sCount = 0;
    sUploaded = 0;
    if (camera == NULL) {
        fprintf(stderr, "p4gl_im3d: RwIm3DTransform outside a camera update\n");
        return 0;
    }
    if (!p4gl_camera_object_matrix(ltm, camera, m, mvp)) {
        return 0;
    }
    if (numVerts > sCapacity) {
        P4ClipVertex *grown = realloc(sClip, (size_t)numVerts * sizeof *grown);

        if (grown == NULL) {
            fprintf(stderr, "p4gl_im3d: cannot allocate %u vertices\n", (unsigned)numVerts);
            return 0;
        }
        sClip = grown;
        sCapacity = numVerts;
    }
    for (i = 0; i < numVerts; i++) {
        const uint8_t *v = src + (size_t)i * P4_IM3D_VERTEX_BYTES;
        P4ClipVertex *out = &sClip[i];
        const float x = f32_at(v, 0);
        const float y = f32_at(v, 4);
        const float z = f32_at(v, 8);
        int r;

        for (r = 0; r < 4; r++) {
            out->pos[r] = mvp[r] * x + mvp[4 + r] * y + mvp[8 + r] * z + mvp[12 + r];
        }
        out->col[0] = v[P4_IM3D_OFF_COLOR + 0] / 255.0f;
        out->col[1] = v[P4_IM3D_OFF_COLOR + 1] / 255.0f;
        out->col[2] = v[P4_IM3D_OFF_COLOR + 2] / 255.0f;
        out->col[3] = v[P4_IM3D_OFF_COLOR + 3] / 255.0f;
        out->uv[0] = f32_at(v, P4_IM3D_OFF_UV);
        out->uv[1] = f32_at(v, P4_IM3D_OFF_UV + 4);
    }
    sCount = numVerts;
    return 1;
}

void p4gl_im3d_end(void)
{
    sCount = 0;
    sUploaded = 0;
}

static void im3d_locations(GLuint program, Im3DLocs *lo)
{
    lo->tex = p4gl_glGetUniformLocation(program, "uTex");
    lo->textured = p4gl_glGetUniformLocation(program, "uTextured");
    lo->border = p4gl_glGetUniformLocation(program, "uBorder");
    lo->matColor = p4gl_glGetUniformLocation(program, "uMatColor");
    lo->alphaFunc = p4gl_glGetUniformLocation(program, "uAlphaFunc");
    lo->alphaRef = p4gl_glGetUniformLocation(program, "uAlphaRef");
    lo->alphaInvert = p4gl_glGetUniformLocation(program, "uAlphaInvert");
    lo->fog = p4gl_glGetUniformLocation(program, "uFog");
    lo->fogColor = p4gl_glGetUniformLocation(program, "uFogColor");
    lo->dest = p4gl_glGetUniformLocation(program, "uDest");
    lo->blended = p4gl_glGetUniformLocation(program, "uBlended");
}

static int ensure_ready(void)
{
    if (sReady) {
        return 1;
    }
    if (sFailed || p4gl_glCreateShader == NULL) {
        return 0;
    }
    sProgram = p4gl_gl_build_program(kIm3DVertexSource, kIm3DFragmentSource, "Im3D");
    if (sProgram == 0) {
        sFailed = 1;
        return 0;
    }
    im3d_locations(sProgram, &sPlainLocs);

    p4gl_glGenVertexArrays(1, &sVao);
    p4gl_glGenBuffers(1, &sVbo);
    p4gl_glGenBuffers(1, &sEbo);
    p4gl_glBindVertexArray(sVao);
    p4gl_glBindBuffer(GL_ARRAY_BUFFER, sVbo);
    p4gl_glEnableVertexAttribArray(0);
    p4gl_glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(P4ClipVertex),
                               (const void *)offsetof(P4ClipVertex, pos));
    p4gl_glEnableVertexAttribArray(1);
    p4gl_glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(P4ClipVertex),
                               (const void *)offsetof(P4ClipVertex, col));
    p4gl_glEnableVertexAttribArray(2);
    p4gl_glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(P4ClipVertex),
                               (const void *)offsetof(P4ClipVertex, uv));
    p4gl_glUseProgram(sProgram);
    p4gl_glUniform1i(sPlainLocs.tex, 0);
    sReady = 1;
    return 1;
}

static GLenum prim_mode(int32_t primType)
{
    switch (primType) {
    case P4_PRIM_LINELIST:
        return GL_LINES;
    case P4_PRIM_POLYLINE:
        return GL_LINE_STRIP;
    case P4_PRIM_TRILIST:
        return GL_TRIANGLES;
    case P4_PRIM_TRISTRIP:
        return GL_TRIANGLE_STRIP;
    case P4_PRIM_TRIFAN:
        return GL_TRIANGLE_FAN;
    default:
        return 0;
    }
}

/* P4PC_GS_LOG (docs/renderer_port.md 11): the clip-space vertices' screen box, the draw's texture and ALPHA / TEST (its own for PTank, the game's otherwise), and for
 * the game's draws the first vertex's RGBA (the colour the GS dump's draw list shows; tests/shuffle_card_gate.sh reads the alpha of the card layers). */
static void im3d_gs_log(const P4ClipVertex *v, uint32_t n, const P4ClipDrawParams *dp, GLenum mode, int32_t count)
{
    float box[4] = { 1e9f, 1e9f, -1e9f, -1e9f };
    float rgba[4];
    uint32_t i;

    for (i = 0; i < n; i++) {
        if (v[i].pos[3] > 1e-4f) {
            const float x = (v[i].pos[0] / v[i].pos[3] * 0.5f + 0.5f) * 640.0f;
            const float y = (0.5f - v[i].pos[1] / v[i].pos[3] * 0.5f) * 448.0f;

            if (x < box[0]) box[0] = x;
            if (x > box[2]) box[2] = x;
            if (y < box[1]) box[1] = y;
            if (y > box[3]) box[3] = y;
        }
    }
    if (box[0] > box[2]) {
        box[0] = box[1] = box[2] = box[3] = 0.0f;
    }
    rgba[0] = dp->color[0] * 255.0f; rgba[1] = dp->color[1] * 255.0f; rgba[2] = dp->color[2] * 255.0f; rgba[3] = dp->color[3] * 255.0f;
    if (!dp->own && n > 0) { /* the game's draws: the first vertex's colour under the material colour, as the GS dump's RGBAQ shows it */
        for (i = 0; i < 4; i++) {
            rgba[i] = v[0].col[i] * dp->color[i] * 255.0f;
        }
    }
    p4gl_gs_log_draw(dp->own ? "ptank" : "im3d", (int)mode, (int)count, box, 0, rgba, dp->raster, dp->own ? (dp->blend ? dp->alpha : 0u) : p4gl_sky_alpha_raw(),
                     dp->own ? dp->test : p4gl_sky_test_raw(), dp->own ? (unsigned)dp->zTest : (unsigned)p4gl_render_state_or(P4GL_RS_ZTESTENABLE, 1u),
                     dp->own ? (unsigned)dp->zWrite : (unsigned)p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 0u));
}

/* Homogeneous clipping must precede division by W. The shader makes colours
 * screen-affine (col * W / W), while UV remain perspective-correct, so clipped
 * endpoint colours interpolate col*W and UV interpolate directly. */
static void line_endpoint(P4ClipVertex *out, const P4ClipVertex *a,
                          const P4ClipVertex *b, float t)
{
    if (t == 0.0f) { *out = *a; return; }
    if (t == 1.0f) { *out = *b; return; }
    for (unsigned c = 0; c < 4; c++) out->pos[c] = a->pos[c] + t * (b->pos[c] - a->pos[c]);
    for (unsigned c = 0; c < 4; c++)
        out->col[c] = (a->col[c] * a->pos[3] * (1.0f - t) +
                       b->col[c] * b->pos[3] * t) / out->pos[3];
    for (unsigned c = 0; c < 2; c++) out->uv[c] = a->uv[c] + t * (b->uv[c] - a->uv[c]);
}

/* Returns visible segments, or -1 on allocation failure. The CPU scratch and
 * GPU index pattern grow only when necessary, and survive draws/context loss. */
static int expand_lines(GLenum mode, const P4ClipVertex *verts, uint32_t numVerts,
                        const uint16_t *indices, uint32_t count, int width, int height)
{
    const uint32_t sourceCount = indices != NULL ? count : numVerts;
    const uint32_t segments = mode == GL_LINES ? sourceCount / 2u :
                              sourceCount > 1u ? sourceCount - 1u : 0u;
    uint32_t visible = 0;
    if (segments == 0) return 0;
    if (segments > INT32_MAX / 6u || segments > PTRDIFF_MAX / (4u * sizeof *sLineVertices)) return -1;
    if (segments > sLineCapacity) {
        uint32_t capacity = segments > sLineCapacity * 2u ? segments : sLineCapacity * 2u;
        P4ClipVertex *vertices;
        if (capacity > INT32_MAX / 6u || capacity > PTRDIFF_MAX / (4u * sizeof *vertices)) capacity = segments;
        vertices = realloc(sLineVertices, (size_t)capacity * 4u * sizeof *vertices);
        uint32_t *pattern;
        if (vertices == NULL) return -1;
        sLineVertices = vertices;
        pattern = realloc(sLineIndices, (size_t)capacity * 6u * sizeof *pattern);
        if (pattern == NULL) return -1;
        sLineIndices = pattern;
        for (uint32_t i = sLineCapacity; i < capacity; i++) {
            const uint32_t base = i * 4u;
            pattern[i * 6u] = base; pattern[i * 6u + 1u] = base + 2u;
            pattern[i * 6u + 2u] = base + 1u; pattern[i * 6u + 3u] = base + 1u;
            pattern[i * 6u + 4u] = base + 2u; pattern[i * 6u + 5u] = base + 3u;
        }
        sLineCapacity = capacity;
    }
    for (uint32_t i = 0; i < segments; i++) {
        const uint32_t first = mode == GL_LINES ? i * 2u : i;
        const P4ClipVertex *a = verts + (indices != NULL ? indices[first] : first);
        const P4ClipVertex *b = verts + (indices != NULL ? indices[first + 1u] : first + 1u);
        float enter = 0.0f, leave = 1.0f;
        P4ClipVertex endpoints[2];
        float dx, dy, length, ox, oy;
        for (unsigned plane = 0; plane < 6; plane++) {
            const unsigned axis = plane / 2u;
            const float sign = (plane & 1u) ? -1.0f : 1.0f;
            const float da = a->pos[3] + sign * a->pos[axis];
            const float db = b->pos[3] + sign * b->pos[axis];
            if (da < 0.0f && db < 0.0f) { enter = 1.0f; leave = 0.0f; break; }
            if ((da < 0.0f) != (db < 0.0f)) {
                const float t = da / (da - db);
                if (da < 0.0f) { if (t > enter) enter = t; }
                else if (t < leave) leave = t;
            }
        }
        if (enter > leave) continue;
        line_endpoint(&endpoints[0], a, b, enter);
        line_endpoint(&endpoints[1], a, b, leave);
        if (!(endpoints[0].pos[3] > 0.0f) || !(endpoints[1].pos[3] > 0.0f)) continue;
        dx = (endpoints[1].pos[0] / endpoints[1].pos[3] -
              endpoints[0].pos[0] / endpoints[0].pos[3]) * (float)width;
        dy = (endpoints[1].pos[1] / endpoints[1].pos[3] -
              endpoints[0].pos[1] / endpoints[0].pos[3]) * (float)height;
        length = sqrtf(dx * dx + dy * dy);
        if (!(length > 0.0f)) continue;
        ox = -dy / (length * (float)width);
        oy = dx / (length * (float)height);
        for (unsigned corner = 0; corner < 4; corner++) {
            P4ClipVertex *out = sLineVertices + visible * 4u + corner;
            const float sign = (corner & 1u) ? 1.0f : -1.0f;
            *out = endpoints[corner / 2u];
            out->pos[0] += sign * ox * out->pos[3];
            out->pos[1] += sign * oy * out->pos[3];
        }
        visible++;
    }
    if (visible != 0) {
        if (sLineEbo == 0) p4gl_glGenBuffers(1, &sLineEbo);
        p4gl_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sLineEbo);
        if (sLineGpuCapacity < sLineCapacity) {
            p4gl_glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)sLineCapacity * 6 *
                              (GLsizeiptr)sizeof *sLineIndices, sLineIndices, GL_STATIC_DRAW);
            sLineGpuCapacity = sLineCapacity;
        }
    }
    return (int)visible;
}

/* The retail pipe cuts a triangle with a vertex behind the camera at the near plane before the GS sees it, giving the new vertices the colour, UV and fog byte of the 3D points
 * (clip space is an affine image of the 3D points, so the same linear parameter gives them). The shader makes the colour and the fog screen-affine by scaling them with w, which
 * is exact only while every w is positive: a vertex behind the camera blows the scaled values up (src/render/p4gl_atomic.c draw_crosses_camera_plane has the full account;
 * public issue 19). The vertices here are already in clip space, so the cut is made on them: a triangle list, strip or fan with a vertex outside the near plane (z + w < 0, w > 0 for
 * the rest) is drawn as a triangle list of cut triangles. P4PC_NEARPLANE=0 turns it off. */
static P4ClipVertex *sCutVerts;
static uint32_t sCutVertCap;
static uint32_t *sCutIndices;
static uint32_t sCutIndexCap;
static int sInCut;

static inline __attribute__((always_inline)) int near_inside(const P4ClipVertex *v)
{
    return v->pos[3] > 1e-6f && v->pos[2] + v->pos[3] >= 0.0f;
}

/* 1: the draw was cut into sCutVerts / sCutIndices (*outCount indices, possibly none), 0: it needs no cut, -1: no memory. */
static inline __attribute__((always_inline)) int near_cut(GLenum mode, const P4ClipVertex *verts, uint32_t numVerts, const void *indices, GLenum indexType, int32_t count,
                                                           uint32_t *outVerts, uint32_t *outCount)
{
    static int enabled = -1;
    const uint32_t n = indices != NULL ? (uint32_t)(count > 0 ? count : 0) : numVerts;
    const uint32_t triangles = mode == GL_TRIANGLES ? n / 3u : n >= 3u ? n - 2u : 0u;
    uint32_t i;
    int crossing = 0;
    uint32_t nv = numVerts;
    uint32_t ni = 0;

    if (enabled < 0) {
        enabled = p4gl_gl_feature("P4PC_NEARPLANE");
    }
    if (!enabled || sInCut || triangles == 0u) {
        return 0;
    }
    for (i = 0; i < n && !crossing; i++) {
        const uint32_t k = indices == NULL ? i : indexType == GL_UNSIGNED_SHORT ? ((const uint16_t *)indices)[i] : ((const uint32_t *)indices)[i];

        crossing = k < numVerts && !near_inside(&verts[k]);
    }
    if (!crossing) {
        return 0;
    }
    if (numVerts + 2u * triangles > sCutVertCap) {
        const uint32_t vc = numVerts + 2u * triangles + 16u;
        P4ClipVertex *gv = realloc(sCutVerts, (size_t)vc * sizeof *gv);

        if (gv == NULL) {
            return -1;
        }
        sCutVerts = gv;
        sCutVertCap = vc;
    }
    if (6u * triangles > sCutIndexCap) {
        const uint32_t ic = 6u * triangles + 16u;
        uint32_t *gi = realloc(sCutIndices, (size_t)ic * sizeof *gi);

        if (gi == NULL) {
            return -1;
        }
        sCutIndices = gi;
        sCutIndexCap = ic;
    }
    memcpy(sCutVerts, verts, (size_t)numVerts * sizeof *verts);
    for (i = 0; i < triangles; i++) {
        uint32_t t[3];
        uint32_t k;
        int in[3];
        int nIn = 0;
        uint32_t poly[4];
        int np = 0;

        for (k = 0; k < 3u; k++) {
            uint32_t at;

            if (mode == GL_TRIANGLES) {
                at = i * 3u + k;
            } else if (mode == GL_TRIANGLE_STRIP) {
                at = i + (((i & 1u) != 0u && k < 2u) ? 1u - k : k);
            } else {
                at = k == 0u ? 0u : i + k;
            }
            t[k] = indices == NULL ? at : indexType == GL_UNSIGNED_SHORT ? ((const uint16_t *)indices)[at] : ((const uint32_t *)indices)[at];
            if (t[k] >= numVerts) {
                break;
            }
            in[k] = near_inside(&verts[t[k]]);
            nIn += in[k];
        }
        if (k < 3u || nIn == 0) {
            continue;
        }
        if (nIn == 3) {
            sCutIndices[ni++] = t[0];
            sCutIndices[ni++] = t[1];
            sCutIndices[ni++] = t[2];
            continue;
        }
        for (k = 0; k < 3u; k++) {
            const uint32_t a = t[k];
            const uint32_t b = t[(k + 1u) % 3u];

            if (in[k]) {
                poly[np++] = a;
            }
            if (in[k] != in[(k + 1u) % 3u]) {
                const float da = verts[a].pos[2] + verts[a].pos[3];
                const float db = verts[b].pos[2] + verts[b].pos[3];
                const float u = da / (da - db);
                P4ClipVertex *o = &sCutVerts[nv];
                uint32_t c;

                for (c = 0; c < 4u; c++) {
                    o->pos[c] = verts[a].pos[c] + (verts[b].pos[c] - verts[a].pos[c]) * u;
                    o->col[c] = verts[a].col[c] + (verts[b].col[c] - verts[a].col[c]) * u;
                }
                for (c = 0; c < 2u; c++) {
                    o->uv[c] = verts[a].uv[c] + (verts[b].uv[c] - verts[a].uv[c]) * u;
                }
                poly[np++] = nv++;
            }
        }
        sCutIndices[ni++] = poly[0];
        sCutIndices[ni++] = poly[1];
        sCutIndices[ni++] = poly[2];
        if (np == 4) {
            sCutIndices[ni++] = poly[0];
            sCutIndices[ni++] = poly[2];
            sCutIndices[ni++] = poly[3];
        }
    }
    *outVerts = nv;
    *outCount = ni;
    return 1;
}

/* Draws the vertex buffer (indices NULL) or indices of the given GL type with the Im3D program.
 * `*uploaded` records whether `verts` is already in the vertex buffer. */
static int draw_common(GLenum mode, const P4ClipVertex *verts, uint32_t numVerts, int *uploaded,
                       const void *indices, GLenum indexType, uint32_t indexSize, int32_t count,
                       const P4ClipDrawParams *dp)
{
    int skipped = 0;
    int32_t failFunc = 0;
    float failRef = 0.0f;
    int scaledLine = 0;
    int virtualWidth = 0, virtualHeight = 0, pixelWidth = 0, pixelHeight = 0;
    const int colorFail = p4gl_gs_alpha_color_fail(dp->own ? dp->test : p4gl_sky_test_raw(),
                                                &failFunc, &failRef);
    static int cullEnabled = -1;
    int never;
    const int exact = sExactMode != 0 && sExactState > 0;
    const Im3DLocs *lo = exact ? &sExactLocs : &sPlainLocs;

    /* ATST NEVER with a failure mode that writes colour: the first draw discards every fragment, so only the second one is drawn, and its test (inverted NEVER) cannot
     * discard anything, so it runs with the alpha function off (the same exact shortcut as the atomic and Im2D draws; P4PC_PASSCULL=0 keeps both). */
    if (cullEnabled < 0) {
        cullEnabled = p4gl_gl_feature("P4PC_PASSCULL");
    }
    never = colorFail && failFunc == 8 && cullEnabled;

    if (!p4gl_gl_prepare_draw()) {
        return 1;
    }
    p4gl_im2d_flush();
    if (p4gl_profile_pass != NULL) p4gl_profile_pass(P4GL_PROFILE_SCENE);

    if (!ensure_ready()) {
        return 0;
    }
    if ((mode == GL_LINES || mode == GL_LINE_STRIP) &&
        p4gl_target_size(&virtualWidth, &virtualHeight) &&
        p4gl_target_pixel_size(&pixelWidth, &pixelHeight)) {
        scaledLine = virtualWidth != pixelWidth || virtualHeight != pixelHeight;
    }

    p4gl_glBindVertexArray(sVao);
    p4gl_glBindBuffer(GL_ARRAY_BUFFER, sVbo);
    if (!*uploaded && !scaledLine) {
        p4gl_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)numVerts * (GLsizeiptr)sizeof(P4ClipVertex),
                          verts, GL_STREAM_DRAW);
        *uploaded = 1;
    }
    p4gl_glUseProgram(exact ? sExactProgram : sProgram);

    {
        const int textured = dp->raster != 0 && p4gl_texture_bind(dp->raster);

        p4gl_glUniform1i(lo->textured, textured);
        p4gl_glUniform1i(lo->border, textured ? p4gl_texture_border_mode() : 0);
    }
    p4gl_glUniform4f(lo->matColor, dp->color[0], dp->color[1], dp->color[2], dp->color[3]);
    {
        float fogStart, fogEnd, fogRgb[3];
        const int fogOn = p4gl_fog_state(&fogStart, &fogEnd, fogRgb);

        p4gl_glUniform4f(lo->fog, fogStart, fogEnd, fogOn ? 1.0f : 0.0f, 0.0f);
        p4gl_glUniform3f(lo->fogColor, fogRgb[0], fogRgb[1], fogRgb[2]);
    }
    if (dp->own) {
        if (dp->blend && (!exact || sExactBias)) {
            p4gl_gs_alpha_apply(dp->alpha);
            p4gl_glUniform1i(lo->blended, 1);
        } else {
            p4gl_glDisable(GL_BLEND);
            p4gl_glUniform1i(lo->blended, 0);
        }
        p4gl_glUniform1i(lo->alphaFunc, p4gl_gs_test_func(dp->test));
        p4gl_glUniform1f(lo->alphaRef, p4gl_gs_test_ref(dp->test));
        p4gl_depth_apply_values(dp->zTest, dp->zWrite);
    } else {
        p4gl_sky_apply_blend();
        p4gl_glUniform1i(lo->blended, 1);
        p4gl_glUniform1i(lo->alphaFunc, p4gl_sky_alpha_func());
        p4gl_glUniform1f(lo->alphaRef, p4gl_sky_alpha_ref());
        p4gl_depth_apply();
    }
    p4gl_glUniform1i(lo->alphaInvert, 0);
    if (colorFail) {
        p4gl_glUniform1i(lo->alphaFunc, never ? 0 : failFunc);
        p4gl_glUniform1f(lo->alphaRef, never ? 0.0f : failRef);
    }
    p4gl_frame_mask_apply();
    if (dp->own) {
        p4gl_glDisable(GL_CULL_FACE);
    } else {
        p4gl_cull_apply();
    }

    skipped = !p4gl_drawlog("im3d", (int)mode, indices != NULL ? (int)count : (int)numVerts, NULL, NULL, NULL);
    if (p4gl_gs_log_on()) {
        im3d_gs_log(verts, numVerts, dp, mode, indices != NULL ? count : (int32_t)numVerts);
        skipped |= p4gl_gs_skip();
    }
    if (skipped) {
        p4gl_frame_mask_restore();
        p4gl_depth_restore();
        return 1;
    }
    if (scaledLine) {
        const int visible = expand_lines(mode, verts, numVerts, indices, (uint32_t)count,
                                         virtualWidth, virtualHeight);
        if (visible <= 0) {
            p4gl_frame_mask_restore();
            p4gl_depth_restore();
            return visible == 0;
        }
        /* Logging/skipping above describe the original GS line draw, not
         * its resolution-dependent triangle transport. Lines ignore culling. */
        p4gl_glDisable(GL_CULL_FACE);
        p4gl_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)visible * 4 *
                          (GLsizeiptr)sizeof *sLineVertices, sLineVertices, GL_STREAM_DRAW);
        *uploaded = 0;
        mode = GL_TRIANGLES;
        indices = sLineIndices;
        indexType = GL_UNSIGNED_INT;
        count = visible * 6;
    }
    if (indices != NULL) {
        p4gl_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, scaledLine ? sLineEbo : sEbo);
        if (!scaledLine)
            p4gl_glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)count * (GLsizeiptr)indexSize,
                              indices, GL_STREAM_DRAW);
    }
    if (!never) {
        if (indices == NULL) {
            p4gl_glDrawArrays(mode, 0, (GLsizei)numVerts);
        } else {
            p4gl_glDrawElements(mode, count, indexType, NULL);
        }
    }
    if (colorFail) {
        if (!never) p4gl_glUniform1i(lo->alphaInvert, 1);
        p4gl_glDepthMask(GL_FALSE);
        if (colorFail == 3) {
            p4gl_frame_mask_rgb_only();
        }
        if (indices == NULL) {
            p4gl_glDrawArrays(mode, 0, (GLsizei)numVerts);
        } else {
            p4gl_glDrawElements(mode, count, indexType, NULL);
        }
        if (!never) p4gl_glUniform1i(lo->alphaInvert, 0);
    }

    p4gl_frame_mask_restore();
    p4gl_depth_restore();
    return 1;
}

/* The draw with its triangles cut at the near plane when one needs it (near_cut); draw_common draws what it is given. Not draw_common itself: the cut calls it. */
static __attribute__((noinline)) int draw_cut_common(GLenum mode, const P4ClipVertex *verts, uint32_t numVerts, int *uploaded, const void *indices, GLenum indexType, uint32_t indexSize,
                                                     int32_t count, const P4ClipDrawParams *dp)
{
    if (mode == GL_TRIANGLES || mode == GL_TRIANGLE_STRIP || mode == GL_TRIANGLE_FAN) {
        uint32_t cutVerts = 0, cutCount = 0;
        const int cut = near_cut(mode, verts, numVerts, indices, indexType, count, &cutVerts, &cutCount);

        if (cut > 0) {
            int up = 0;
            int r = 1;

            if (cutCount != 0u) {
                sInCut = 1;
                r = draw_common(GL_TRIANGLES, sCutVerts, cutVerts, &up, sCutIndices, GL_UNSIGNED_INT, (uint32_t)sizeof(uint32_t), (int32_t)cutCount, dp);
                sInCut = 0;
            }
            *uploaded = 0; /* the shared vertex buffer held the cut copy */
            return r;
        }
    }
    return draw_common(mode, verts, numVerts, uploaded, indices, indexType, indexSize, count, dp);
}

int p4gl_im3d_draw(int32_t primType, const uint16_t *indices, int32_t numIndices)
{
    const GLenum mode = prim_mode(primType);
    P4ClipDrawParams dp;
    int32_t i;

    if (mode == 0) {
        return 0;
    }
    if (indices != NULL) {
        if (numIndices <= 0) {
            return 1;
        }
        for (i = 0; i < numIndices; i++) {
            if ((uint32_t)indices[i] >= sCount) {
                fprintf(stderr, "p4gl_im3d: index %u out of range (%u vertices)\n",
                        (unsigned)indices[i], (unsigned)sCount);
                return 0;
            }
        }
    } else if (sCount == 0) {
        return 1;
    }
    memset(&dp, 0, sizeof dp);
    dp.raster = p4gl_render_state(P4GL_RS_TEXTURERASTER);
    dp.color[0] = dp.color[1] = dp.color[2] = dp.color[3] = 1.0f;
    return draw_cut_common(mode, sClip, sCount, &sUploaded, indices, GL_UNSIGNED_SHORT,
                       (uint32_t)sizeof(uint16_t), numIndices, &dp);
}

/* Whether the PTank blend takes its cheap form (kIm3DBiasFragmentSource) instead of reading the destination: on an ES context that has the frame buffer fetch (a phone: the exact form costs 18 to
 * 40 percent of a rain or fog scene's frame time on an Adreno 650, the bias form 1 to 4) and whose colour output rounds to nearest, the way its blend does (not llvmpipe, which floors both and takes
 * the exact form). P4PC_PTANK_EXACT=0 forces the bias form, P4PC_PTANK_BIAS=0 the exact one. The form also has to be exact on this GPU's own blend: p4gl_gl_ptank_bias_ok is the startup
 * probe's verdict (an Adreno 619 showed the rain's columns with the bias form on, public issue 34); a GPU that fails it takes the exact form. */
static int bias_form_on(void)
{
    return !p4gl_gl_feature("P4PC_PTANK_EXACT") || (p4gl_gl_feature("P4PC_PTANK_BIAS") && p4gl_gl_is_es() && p4gl_gl_round_bias() && p4gl_gl_ptank_bias_ok());
}

/* Builds the exact-blend program (kIm3DExactFragmentSource): with the frame buffer fetch where the context has it, else the copy's. 1 when it can draw. */
static int ensure_exact_ready(void)
{
    if (sExactState != 0) {
        return sExactState > 0;
    }
    if (!ensure_ready()) {
        return 0;
    }
    if (bias_form_on()) {
        sExactProgram = p4gl_gl_build_program(kIm3DVertexSource, kIm3DBiasFragmentSource, "Im3D PTank bias");
        if (sExactProgram == 0) {
            sExactState = -1;
            return 0;
        }
        sExactBias = 1;
    }
    if (!sExactBias) {
        sExactProgram = p4gl_gl_build_program(kIm3DVertexSource, kIm3DExactFragmentSource, "Im3D exact");
        if (sExactProgram == 0) {
            sExactState = -1;
            return 0;
        }
        sExactFetch = 0;
    }
    im3d_locations(sExactProgram, &sExactLocs);
    p4gl_glUseProgram(sExactProgram);
    p4gl_glUniform1i(sExactLocs.tex, 0);
    if (sExactLocs.dest >= 0) {
        p4gl_glUniform1i(sExactLocs.dest, 1);
    }
    sExactState = 1;
    return 1;
}

/* Whether PTank draws blend as the GS does (ALPHA_1 0x44, see kIm3DExactFragmentSource): on unless P4PC_GS_BLEND=0 (every exact blend) or P4PC_GS_BLEND_PTANK=0 (this one). */
static int exact_over_on(void)
{
    static int v = -1;

    if (v < 0) {
        v = p4gl_gl_feature("P4PC_GS_BLEND") && p4gl_gl_feature("P4PC_GS_BLEND_PTANK");
    }
    return v;
}

/* The layers of a draw of quads (six indices each) for the copy of the destination: a quad is in a layer above every earlier quad whose pixels it may share, so the quads of one layer
 * overlap none of each other, and a layer can read one copy of the pixels it covers. The grid is the target in cells of 32 pixels; a quad's box (its clip-space vertices through the
 * viewport, two pixels of margin, the whole viewport for a quad that reaches the camera plane) covers cells, and its layer is one above the highest layer any of them holds. */
#define IM3D_CELL 32
#define IM3D_MAX_LAYERS 64
static uint16_t *sCellLayer;
static uint32_t sCellCap;
static uint8_t *sQuadLayer;
static float *sQuadBox;       /* x0, y0, x1, y1 (target pixels) per quad */
static uint32_t sQuadCap;
static uint32_t *sLayerIndices;
static uint32_t sLayerIndexCap;
static struct {
    uint32_t count[IM3D_MAX_LAYERS + 1];   /* quads in the layer */
    float box[IM3D_MAX_LAYERS + 1][4];     /* the union of their boxes */
} sLayerStats;

/* Grows the layer scratch and clears what a draw starts from. Not inlined: the CRT guard names a host call (this function's realloc and memset) after the function that holds it, and the
 * reviewed caller list (config/crt_host_adapters.json) must not depend on a compiler's inlining. */
__attribute__((noinline)) static int layers_reserve(uint32_t quads, uint32_t cells, uint32_t indices)
{
    if (cells > sCellCap) {
        uint16_t *c = realloc(sCellLayer, (size_t)cells * sizeof *c);

        if (c == NULL) return 0;
        sCellLayer = c;
        sCellCap = cells;
    }
    if (quads > sQuadCap) {
        uint8_t *l = realloc(sQuadLayer, (size_t)quads * sizeof *l);
        float *b;

        if (l == NULL) return 0;
        sQuadLayer = l;
        b = realloc(sQuadBox, (size_t)quads * 4u * sizeof *b);
        if (b == NULL) return 0;
        sQuadBox = b;
        sQuadCap = quads;
    }
    if (indices > sLayerIndexCap) {
        uint32_t *i = realloc(sLayerIndices, (size_t)indices * sizeof *i);

        if (i == NULL) return 0;
        sLayerIndices = i;
        sLayerIndexCap = indices;
    }
    memset(sCellLayer, 0, (size_t)cells * sizeof *sCellLayer);
    memset(&sLayerStats, 0, sizeof sLayerStats);
    return 1;
}

/* The first index of each layer in sLayerIndices and its write cursor: statics, because a local array here is cleared by the pattern auto-init build with a memset the CRT guard has not reviewed. */
static uint32_t sLayerStart[IM3D_MAX_LAYERS + 2];
static uint32_t sLayerCursor[IM3D_MAX_LAYERS + 1];

static float clamp_pixel(float v, float lo, float hi)
{
    return !(v > lo) ? lo : v > hi ? hi : v;
}

/* A PTank draw with ALPHA_1 0x44 blended as the GS does (kIm3DExactFragmentSource). Returns -1 when this draw cannot be done exactly (nothing was drawn: the caller draws it with the GL blend). */
static int clip_draw_exact(const P4ClipVertex *verts, uint32_t numVerts, const uint32_t *indices, uint32_t numIndices, const P4ClipDrawParams *params)
{
    int uploaded = 0;
    int result = 1;
    int width = 0, height = 0, vp[4];
    uint32_t quads, gx, gy, q, k, layers = 0;

    if (!p4gl_gl_prepare_draw()) {
        return 1; /* a dropped draw (P4PC_TURBO=2) does no work, and no layer copy of the target either: the copies went out for every layer of every dropped PTank draw */
    }
    if (!ensure_exact_ready()) {
        return -1;
    }
    if (sExactFetch || sExactBias) {
        sExactMode = 1;
        result = draw_cut_common(GL_TRIANGLES, verts, numVerts, &uploaded, indices, GL_UNSIGNED_INT, (uint32_t)sizeof(uint32_t), (int32_t)numIndices, params);
        sExactMode = 0;
        sUploaded = 0;
        return result;
    }
    if (numIndices % 6u != 0u || !p4gl_target_pixel_size(&width, &height)) {
        return -1;
    }
    if (!p4gl_gl_viewport(vp)) {
        vp[0] = 0;
        vp[1] = 0;
        vp[2] = width;
        vp[3] = height;
    }
    quads = numIndices / 6u;
    gx = ((uint32_t)width + IM3D_CELL - 1u) / IM3D_CELL;
    gy = ((uint32_t)height + IM3D_CELL - 1u) / IM3D_CELL;
    if (gx == 0u || gy == 0u || gx > 1024u || gy > 1024u || !layers_reserve(quads, gx * gy, numIndices)) {
        return -1;
    }
    for (q = 0; q < quads; q++) {
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        int whole = 0;
        uint32_t c0, c1, r0, r1, cx, cy, layer = 0;

        for (k = 0; k < 6u; k++) {
            const P4ClipVertex *v = &verts[indices[q * 6u + k]];
            const float w = v->pos[3];

            if (!(w > P4GL_DATE_RECT_MIN_W) || !p4gl_date_finite(v->pos[0]) || !p4gl_date_finite(v->pos[1])) {
                whole = 1;
                break;
            }
            {
                const float px = (float)vp[0] + (v->pos[0] / w * 0.5f + 0.5f) * (float)vp[2];
                const float py = (float)vp[1] + (v->pos[1] / w * 0.5f + 0.5f) * (float)vp[3];

                x0 = px < x0 ? px : x0;
                x1 = px > x1 ? px : x1;
                y0 = py < y0 ? py : y0;
                y1 = py > y1 ? py : y1;
            }
        }
        if (whole) {
            x0 = (float)vp[0];
            y0 = (float)vp[1];
            x1 = (float)(vp[0] + vp[2]);
            y1 = (float)(vp[1] + vp[3]);
        }
        x0 = clamp_pixel(x0 - 2.0f, 0.0f, (float)width);
        y0 = clamp_pixel(y0 - 2.0f, 0.0f, (float)height);
        x1 = clamp_pixel(x1 + 2.0f, 0.0f, (float)width);
        y1 = clamp_pixel(y1 + 2.0f, 0.0f, (float)height);
        sQuadBox[q * 4u] = x0;
        sQuadBox[q * 4u + 1u] = y0;
        sQuadBox[q * 4u + 2u] = x1;
        sQuadBox[q * 4u + 3u] = y1;
        if (!(x1 > x0) || !(y1 > y0)) {
            sQuadLayer[q] = 0; /* off the target: nothing to order */
            continue;
        }
        c0 = (uint32_t)p4gl_date_floor(x0) / IM3D_CELL;
        c1 = ((uint32_t)p4gl_date_ceil(x1) - 1u) / IM3D_CELL;
        r0 = (uint32_t)p4gl_date_floor(y0) / IM3D_CELL;
        r1 = ((uint32_t)p4gl_date_ceil(y1) - 1u) / IM3D_CELL;
        c1 = c1 >= gx ? gx - 1u : c1;
        r1 = r1 >= gy ? gy - 1u : r1;
        for (cy = r0; cy <= r1; cy++) {
            for (cx = c0; cx <= c1; cx++) {
                const uint32_t l = sCellLayer[cy * gx + cx];

                layer = l > layer ? l : layer;
            }
        }
        layer = layer + 1u > IM3D_MAX_LAYERS ? IM3D_MAX_LAYERS : layer + 1u;   /* a deeper stack shares the last layer (its overlaps read the copy as it was) */
        for (cy = r0; cy <= r1; cy++) {
            for (cx = c0; cx <= c1; cx++) {
                sCellLayer[cy * gx + cx] = (uint16_t)layer;
            }
        }
        sQuadLayer[q] = (uint8_t)layer;
        layers = layer > layers ? layer : layers;
    }
    /* stable counting sort of the quads by layer (layer 0: quads off the target, not drawn) */
    for (q = 0; q < quads; q++) {
        const uint32_t l = sQuadLayer[q];
        const float *b = &sQuadBox[q * 4u];
        float *u = sLayerStats.box[l];

        if (l == 0u) {
            continue;
        }
        if (sLayerStats.count[l]++ == 0u) {
            u[0] = b[0];
            u[1] = b[1];
            u[2] = b[2];
            u[3] = b[3];
        } else {
            u[0] = b[0] < u[0] ? b[0] : u[0];
            u[1] = b[1] < u[1] ? b[1] : u[1];
            u[2] = b[2] > u[2] ? b[2] : u[2];
            u[3] = b[3] > u[3] ? b[3] : u[3];
        }
    }
    sLayerStart[1] = 0;
    for (k = 1; k <= layers; k++) {
        sLayerStart[k + 1u] = sLayerStart[k] + sLayerStats.count[k] * 6u;
        sLayerCursor[k] = sLayerStart[k];   /* the write cursor of layer k */
    }
    for (q = 0; q < quads; q++) {
        const uint32_t l = sQuadLayer[q];

        if (l != 0u) {
            for (k = 0; k < 6u; k++) {
                sLayerIndices[sLayerCursor[l]++] = indices[q * 6u + k];
            }
        }
    }
    sExactMode = 2;
    for (k = 1; k <= layers; k++) {
        int x, y;

        if (sLayerStart[k + 1u] == sLayerStart[k]) {
            continue;
        }
        x = p4gl_date_floor(sLayerStats.box[k][0]);
        y = p4gl_date_floor(sLayerStats.box[k][1]);
        p4gl_dest_alpha_snapshot_rect(width, height, x, y, p4gl_date_ceil(sLayerStats.box[k][2]) - x, p4gl_date_ceil(sLayerStats.box[k][3]) - y);
        result = draw_cut_common(GL_TRIANGLES, verts, numVerts, &uploaded, sLayerIndices + sLayerStart[k], GL_UNSIGNED_INT, (uint32_t)sizeof(uint32_t),
                                 (int32_t)(sLayerStart[k + 1u] - sLayerStart[k]), params) && result;
    }
    sExactMode = 0;
    sUploaded = 0;
    return result;
}

int p4gl_clip_draw_triangles(const P4ClipVertex *verts, uint32_t numVerts, const uint32_t *indices,
                             uint32_t numIndices, const P4ClipDrawParams *params)
{
    int uploaded = 0;
    uint32_t i;

    if (numIndices == 0 || numVerts == 0) {
        return 1;
    }
    for (i = 0; i < numIndices; i++) {
        if (indices[i] >= numVerts) {
            fprintf(stderr, "p4gl_clip_draw: index %u out of range (%u vertices)\n",
                    (unsigned)indices[i], (unsigned)numVerts);
            return 0;
        }
    }
    if (params->own && params->blend && (params->alpha & 0xffu) == 0x44u && exact_over_on() && ((params->test >> 14) & 1u) == 0u) {
        const int r = clip_draw_exact(verts, numVerts, indices, numIndices, params);

        if (r >= 0) {
            return r;
        }
    }
    sUploaded = 0;   /* the draw replaced the shared vertex buffer */
    return draw_cut_common(GL_TRIANGLES, verts, numVerts, &uploaded, indices, GL_UNSIGNED_INT,
                       (uint32_t)sizeof(uint32_t), (int32_t)numIndices, params);
}

/* func_0049c8c0 (retail 0x0049C8C0), the RwIm3D platform pipeline setup that func_0049c6c0 calls.
 * Retail builds the fast-transform pipe (func_0049c810) and takes the Im3D render pipes from the
 * RpPDS registry (RpPDSGetPipe ids 4, 6, 5 and 7), stores them at +0x1c..+0x3c of the Im3D state
 * block (0x8872E0 + *(gp-18000)) and registers them (0x410a40, 0x410ab0). The GL Im3D entry points
 * (overrides/00410420.c and the other five) never execute those pipelines, so nothing reads them and
 * the setup is a success without building them. The decomp's copy of this function is in the
 * excluded code1_003c_cw119.c, so this is a port-owned definition. */
int32_t func_0049c8c0(void)
{
    return 1;
}

void p4gl_im3d_context_lost(void)
{
    sProgram = 0;
    sExactProgram = 0;
    sExactState = 0;
    sExactBias = 0;
    sVao = sVbo = sEbo = 0;
    sLineEbo = 0;
    sLineGpuCapacity = 0;
    sUploaded = 0;
    sReady = sFailed = 0;
}
