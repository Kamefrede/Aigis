/* OpenGL 3.3 core / OpenGL ES 3.0 entry points, resolved through SDL_GL_GetProcAddress once the context is
 * current (see p4gl_context_open). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "p4pc/os.h"
#include "p4gl_api.h"
#include "p4gl_gl.h"
#include "p4gl_progcache.h"
#include "p4gl_win.h"
#include "p4gl_profile.h"
#include "p4gl_rt.h"
#include "p4gl_gsblend.h"

void (P4GL_APIENTRY *p4gl_glGenTextures)(GLsizei n, GLuint *textures);
void (P4GL_APIENTRY *p4gl_glDeleteTextures)(GLsizei n, const GLuint *textures);
void (P4GL_APIENTRY *p4gl_glBindTexture)(GLenum target, GLuint texture);
void (P4GL_APIENTRY *p4gl_glTexImage2D)(GLenum target, GLint level, GLint internalFormat,
                          GLsizei width, GLsizei height, GLint border,
                          GLenum format, GLenum type, const void *pixels);
void (P4GL_APIENTRY *p4gl_glCopyTexSubImage2D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y,
                                               GLsizei width, GLsizei height);
void (P4GL_APIENTRY *p4gl_glActiveTexture)(GLenum texture);
void (P4GL_APIENTRY *p4gl_glTexSubImage2D)(GLenum target, GLint level, GLint xoffset, GLint yoffset,
                             GLsizei width, GLsizei height, GLenum format, GLenum type,
                             const void *pixels);
void (P4GL_APIENTRY *p4gl_glTexParameteri)(GLenum target, GLenum pname, GLint param);
void (P4GL_APIENTRY *p4gl_glCompressedTexImage2D)(GLenum target, GLint level, GLenum internalFormat, GLsizei width, GLsizei height,
                                                  GLint border, GLsizei imageSize, const void *data);
void (P4GL_APIENTRY *p4gl_glPixelStorei)(GLenum pname, GLint param);
void (P4GL_APIENTRY *p4gl_glClearColor)(GLfloat r, GLfloat g, GLfloat b, GLfloat a);
void (P4GL_APIENTRY *p4gl_glClear)(GLbitfield mask);
void (P4GL_APIENTRY *p4gl_glFlush)(void);
void (P4GL_APIENTRY *p4gl_glViewport)(GLint x, GLint y, GLsizei width, GLsizei height);
GLenum (P4GL_APIENTRY *p4gl_glGetError)(void);

void (P4GL_APIENTRY *p4gl_glEnable)(GLenum cap);
void (P4GL_APIENTRY *p4gl_glDisable)(GLenum cap);
void (P4GL_APIENTRY *p4gl_glBlendFunc)(GLenum sfactor, GLenum dfactor);
void (P4GL_APIENTRY *p4gl_glGenVertexArrays)(GLsizei n, GLuint *arrays);
void (P4GL_APIENTRY *p4gl_glBindVertexArray)(GLuint array);
void (P4GL_APIENTRY *p4gl_glGenBuffers)(GLsizei n, GLuint *buffers);
void (P4GL_APIENTRY *p4gl_glBindBuffer)(GLenum target, GLuint buffer);
void (P4GL_APIENTRY *p4gl_glBufferData)(GLenum target, GLsizeiptr size, const void *data, GLenum usage);
void (P4GL_APIENTRY *p4gl_glBindBufferBase)(GLenum target, GLuint index, GLuint buffer);
void (P4GL_APIENTRY *p4gl_glBindBufferRange)(GLenum target, GLuint index, GLuint buffer, ptrdiff_t offset, GLsizeiptr size);
void (P4GL_APIENTRY *p4gl_glEnableVertexAttribArray)(GLuint index);
void (P4GL_APIENTRY *p4gl_glVertexAttribPointer)(GLuint index, GLint size, GLenum type,
                                   GLboolean normalized, GLsizei stride,
                                   const void *pointer);
void (P4GL_APIENTRY *p4gl_glVertexAttribDivisor)(GLuint index, GLuint divisor);
GLuint (P4GL_APIENTRY *p4gl_glCreateShader)(GLenum type);
void (P4GL_APIENTRY *p4gl_glDeleteShader)(GLuint shader);
void (P4GL_APIENTRY *p4gl_glShaderSource)(GLuint shader, GLsizei count, const GLchar *const *string,
                            const GLint *length);
void (P4GL_APIENTRY *p4gl_glCompileShader)(GLuint shader);
void (P4GL_APIENTRY *p4gl_glGetShaderiv)(GLuint shader, GLenum pname, GLint *params);
void (P4GL_APIENTRY *p4gl_glGetShaderInfoLog)(GLuint shader, GLsizei bufSize, GLsizei *length,
                                GLchar *infoLog);
GLuint (P4GL_APIENTRY *p4gl_glCreateProgram)(void);
void (P4GL_APIENTRY *p4gl_glDeleteProgram)(GLuint program);
void (P4GL_APIENTRY *p4gl_glAttachShader)(GLuint program, GLuint shader);
void (P4GL_APIENTRY *p4gl_glLinkProgram)(GLuint program);
void (P4GL_APIENTRY *p4gl_glGetProgramiv)(GLuint program, GLenum pname, GLint *params);
void (P4GL_APIENTRY *p4gl_glProgramParameteri)(GLuint program, GLenum pname, GLint value);
void (P4GL_APIENTRY *p4gl_glGetProgramBinary)(GLuint program, GLsizei bufSize, GLsizei *length, GLenum *binaryFormat, void *binary);
void (P4GL_APIENTRY *p4gl_glProgramBinary)(GLuint program, GLenum binaryFormat, const void *binary, GLsizei length);
static int sBinaryFns; /* the three program-binary entry points resolved (they are optional: P4GL_CAP_PROGRAM_BINARY says whether the context also supports them) */
void (P4GL_APIENTRY *p4gl_glUseProgram)(GLuint program);
GLint (P4GL_APIENTRY *p4gl_glGetUniformLocation)(GLuint program, const GLchar *name);
void (P4GL_APIENTRY *p4gl_glUniform2f)(GLint location, GLfloat v0, GLfloat v1);
void (P4GL_APIENTRY *p4gl_glUniform1i)(GLint location, GLint v0);
void (P4GL_APIENTRY *p4gl_glUniform1f)(GLint location, GLfloat v0);
void (P4GL_APIENTRY *p4gl_glDrawArrays)(GLenum mode, GLint first, GLsizei count);
void (P4GL_APIENTRY *p4gl_glDrawArraysInstanced)(GLenum mode, GLint first, GLsizei count, GLsizei instances);
void (P4GL_APIENTRY *p4gl_glDrawElements)(GLenum mode, GLsizei count, GLenum type, const void *indices);
void (P4GL_APIENTRY *p4gl_glGenFramebuffers)(GLsizei n, GLuint *framebuffers);
void (P4GL_APIENTRY *p4gl_glBindFramebuffer)(GLenum target, GLuint framebuffer);
void (P4GL_APIENTRY *p4gl_glFramebufferTexture2D)(GLenum target, GLenum attachment, GLenum textarget,
                                   GLuint texture, GLint level);
GLenum (P4GL_APIENTRY *p4gl_glCheckFramebufferStatus)(GLenum target);
void (P4GL_APIENTRY *p4gl_glReadPixels)(GLint x, GLint y, GLsizei width, GLsizei height,
                         GLenum format, GLenum type, void *pixels);
void (P4GL_APIENTRY *p4gl_glGenRenderbuffers)(GLsizei n, GLuint *renderbuffers);
void (P4GL_APIENTRY *p4gl_glDeleteFramebuffers)(GLsizei n, const GLuint *framebuffers);
void (P4GL_APIENTRY *p4gl_glDeleteRenderbuffers)(GLsizei n, const GLuint *renderbuffers);
void (P4GL_APIENTRY *p4gl_glBindRenderbuffer)(GLenum target, GLuint renderbuffer);
void (P4GL_APIENTRY *p4gl_glRenderbufferStorage)(GLenum target, GLenum internalformat, GLsizei width, GLsizei height);
void (P4GL_APIENTRY *p4gl_glFramebufferRenderbuffer)(GLenum target, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer);
void (P4GL_APIENTRY *p4gl_glDeleteBuffers)(GLsizei n, const GLuint *buffers);
void (P4GL_APIENTRY *p4gl_glDepthFunc)(GLenum func);
void (P4GL_APIENTRY *p4gl_glStencilFunc)(GLenum func, GLint ref, GLuint mask);
void (P4GL_APIENTRY *p4gl_glStencilOp)(GLenum sfail, GLenum zfail, GLenum zpass);
void (P4GL_APIENTRY *p4gl_glDepthMask)(GLboolean flag);
void (P4GL_APIENTRY *p4gl_glCullFace)(GLenum mode);
void (P4GL_APIENTRY *p4gl_glBlitFramebuffer)(GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0,
                               GLint dx1, GLint dy1, GLbitfield mask, GLenum filter);
void (P4GL_APIENTRY *p4gl_glFrontFace)(GLenum mode);
void (P4GL_APIENTRY *p4gl_glColorMask)(GLboolean r, GLboolean g, GLboolean b, GLboolean a);
void (P4GL_APIENTRY *p4gl_glBlendEquation)(GLenum mode);
void (P4GL_APIENTRY *p4gl_glBlendFuncSeparate)(GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha);
void (P4GL_APIENTRY *p4gl_glBlendColor)(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
void (P4GL_APIENTRY *p4gl_glUniform3f)(GLint location, GLfloat v0, GLfloat v1, GLfloat v2);
void (P4GL_APIENTRY *p4gl_glUniform3fv)(GLint location, GLsizei count, const GLfloat *value);
void (P4GL_APIENTRY *p4gl_glUniform4f)(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3);
void (P4GL_APIENTRY *p4gl_glUniform4fv)(GLint location, GLsizei count, const GLfloat *value);
void (P4GL_APIENTRY *p4gl_glUniformMatrix3fv)(GLint location, GLsizei count, GLboolean transpose, const GLfloat *value);
void (P4GL_APIENTRY *p4gl_glUniformMatrix4fv)(GLint location, GLsizei count, GLboolean transpose, const GLfloat *value);
const GLubyte *(P4GL_APIENTRY *p4gl_glGetString)(GLenum name);
const GLubyte *(P4GL_APIENTRY *p4gl_glGetStringi)(GLenum name, GLuint index);
void (P4GL_APIENTRY *p4gl_glGetIntegerv)(GLenum pname, GLint *data);

static int sIsEs;
static char sRenderer[200];   /* GL_RENDERER of the loaded context (context_probe) */
static char sVendor[100];     /* GL_VENDOR of the loaded context (context_probe): p4gl_gate_limit rows match it too */
static char sDriverId[400];  /* GL_VERSION | GL_RENDERER | GL_VENDOR of the loaded context (context_probe), the program cache's driver identity */
static int sProgCache = -1;   /* -1 not decided yet, 0 off, 1 on (progcache_usable) */
static int sBorderNative = 1;

int p4gl_gl_is_es(void)
{
    return sIsEs;
}

int p4gl_gl_border_native(void)
{
    return sBorderNative;
}

/* GLSL for the context. ES needs a precision for every type a shader uses: highp everywhere, as desktop GL computes (a fragment
 * shader may always use highp in ES 3.0, GL_FRAGMENT_PRECISION_HIGH is guaranteed). The fragment stage also carries p4SampleBorder, the
 * emulation of GL_CLAMP_TO_BORDER on a context without it: `mode` packs the wrap mode of each axis (bits 0-1 U, 2-3 V: 0 repeat, 1 mirror,
 * 2 clamp to edge, 3 transparent-black border), bit 4 linear filtering. It fetches texels itself and weights the border ones as zero, which
 * is what the hardware's border does. Unused when the uniform that feeds it is 0, so draws that do not use a border never run it. */
static const char kGlslHeaderGl[] = "#version 330 core\n";
static const char kGlslHeaderGl400[] = "#version 400 core\n"; /* textureGather with a component: GLSL 4.00 */
static const char kGlslHeaderEs[] =
    "#version 300 es\n"
    "precision highp float;\n"
    "precision highp int;\n"
    "precision highp sampler2D;\n";
static const char kGlslHeaderEs31[] =
    "#version 310 es\n" /* textureGather (P4_TEX_GATHER, the exact GS filter) */
    "precision highp float;\n"
    "precision highp int;\n"
    "precision highp sampler2D;\n";
static const char kGlslBorder[] =
    "int p4Mod(int i, int n) { int a = i < 0 ? -i : i; int r = a % n; return (i < 0 && r != 0) ? n - r : r; }\n"
    "int p4Wrap(int i, int n, int mode, out bool zero) {\n"
    "    zero = false;\n"
    "    if (mode == 3) { zero = i < 0 || i >= n; return clamp(i, 0, n - 1); }\n"
    "    if (mode == 2) { return clamp(i, 0, n - 1); }\n"
    "    if (mode == 1) { int p = 2 * n; int m = p4Mod(i, p); return m < n ? m : p - 1 - m; }\n"
    "    return p4Mod(i, n);\n"
    "}\n"
    "vec4 p4Texel(sampler2D t, ivec2 i, ivec2 n, ivec2 m) {\n"
    "    bool zx;\n"
    "    bool zy;\n"
    "    ivec2 c = ivec2(p4Wrap(i.x, n.x, m.x, zx), p4Wrap(i.y, n.y, m.y, zy));\n"
    "    return (zx || zy) ? vec4(0.0) : texelFetch(t, c, 0);\n"
    "}\n"
    "vec4 p4SampleBorder(sampler2D t, vec2 uv, int mode) {\n"
    "    ivec2 n = textureSize(t, 0);\n"
    "    ivec2 m = ivec2(mode & 3, (mode >> 2) & 3);\n"
    "    vec2 p = uv * vec2(n);\n"
    "    if ((mode & 16) == 0) { return p4Texel(t, ivec2(floor(p)), n, m); }\n"
    "    if ((mode & 32) != 0) {\n"
    "        /* The GS's bilinear filter (P4PC_GS_TEX_EXACT): the position in 1/16 texel, 4-bit weights, whole 8-bit texels and a flooring shift, so every GPU returns the same texel\n"
    "         * (a GPU's own GL_LINEAR weighs with fewer bits and rounds). In float only: the weights are multiples of 1/256, the texels 8-bit steps, so the\n"
    "         * sum is exact in fp32. Mode bit 64: the sampler wraps and the four taps are one textureGather per channel; else texelFetch with the wrap of p4Texel. */\n"
    "        vec2 s = (floor(uv * vec2(n) * 16.0) - 8.0) * (1.0 / 16.0);\n"
    "        vec2 i0 = floor(s);\n"
    "        vec2 f = s - i0;\n"
    "        vec2 f0 = vec2(1.0) - f;\n"
    "#ifdef P4_TEX_GATHER\n"
    "        if ((mode & 64) != 0) {\n"
    "            vec4 w = vec4(f0.x * f.y, f.x * f.y, f.x * f0.y, f0.x * f0.y) * 255.0;\n"
    "            vec2 g = (i0 + vec2(1.0)) / vec2(n);\n"
    "            vec4 c = vec4(dot(textureGather(t, g, 0), w), dot(textureGather(t, g, 1), w), dot(textureGather(t, g, 2), w), dot(textureGather(t, g, 3), w));\n"
    "            return floor(c + 1.0 / 512.0) / 255.0;\n"
    "        }\n"
    "#endif\n"
    "        ivec2 i = ivec2(i0);\n"
    "        const float S = 255.0 / 256.0;\n"
    "        float uf = f.x * 16.0, vf = f.y * 16.0, u0 = 16.0 - uf, v0 = 16.0 - vf;\n"
    "        vec4 acc = p4Texel(t, i, n, m) * ((u0 * v0) * S);\n"
    "        acc += p4Texel(t, i + ivec2(1, 0), n, m) * ((uf * v0) * S);\n"
    "        acc += p4Texel(t, i + ivec2(0, 1), n, m) * ((u0 * vf) * S);\n"
    "        acc += p4Texel(t, i + ivec2(1, 1), n, m) * ((uf * vf) * S);\n"
    "        return floor(acc + 1.0 / 512.0) / 255.0;\n"
    "    }\n"
    "    p -= 0.5;\n"
    "    vec2 f = fract(p);\n"
    "    ivec2 i = ivec2(floor(p));\n"
    "    vec4 a = mix(p4Texel(t, i, n, m), p4Texel(t, i + ivec2(1, 0), n, m), f.x);\n"
    "    vec4 b = mix(p4Texel(t, i + ivec2(0, 1), n, m), p4Texel(t, i + ivec2(1, 1), n, m), f.x);\n"
    "    return mix(a, b, f.y);\n"
    "}\n";

/* 1 when the context converts a shader's float colour to the 8-bit framebuffer by rounding (hardware drivers), 0 when it truncates (Mesa's llvmpipe on a
 * thread whose MXCSR is the EE's round toward zero). The GS truncates its colour, so on a rounding context every fragment shader truncates the colour
 * itself (P4_ROUND_BIAS, kGlslRoundBias): every scene gate's MAD is 0.2 to 0.3 points lower on NVIDIA hardware, as on llvmpipe. Probed once per context. */
static int sRoundBias;
static int sTexGather; /* the exact GS filter takes its four taps with textureGather (P4PC_GS_TEX_EXACT on, and the context has it) */
/* The GS's truncation on a rounding context. floor(255 c + 1/512) is the GS's 8-bit colour: the 1/512 step takes in the float error of a colour that is
 * a whole step, and every fraction the GS truncates (multiples of 1/256) stays below the next step. The shader writes that step less 3/8. Rounding drivers
 * do not split a step at its half: NVIDIA 610.88 turns n - 1/2 + d into n - 1 for d up to 1/16 of a step (measured for every n, renderer_port.md 10.6a),
 * so the half step this used to take off put every whole-step colour one step low (white wrote 254, a movie frame was one step dark on 82 % of its
 * channels). n - 3/8 is n on any conversion within 1/8 step of round to nearest. Blending stays the driver's: NVIDIA blends the 8-bit source and rounds
 * where the GS truncates. */
static const char kGlslRoundBias[] =
    "#define P4_ROUND_BIAS 1\n"
    "vec3 p4GsTruncate(vec3 c) { return max(floor(c * 255.0 + 1.0 / 512.0) - 0.375, 0.0) / 255.0; }\n";
/* A colour's alpha on the GS's scale (0x80 is 1.0) for the alpha test and AA1. The GS's alpha is the whole value (texel alpha * vertex alpha >> 7 floors), so the
 * result is the floor of that, 1/256 up: a CLUT alpha p is stored as 2p / 255 of the 8-bit scale, which is p + p/255 on the GS's, more than 1/256 above p for
 * every p from 1 to 127 (127 of the 129 values), and the old snap left it a fraction above p: EQUAL, LEQUAL and NOTEQUAL against p, and GREATER than p, then
 * compared the wrong way. (p4gl_passcull.h bounds the floor.) p4GsAlphaOut: the alpha a fragment writes. A vertex alpha of 1.0 can interpolate to 1.0 less one ulp
 * (AMD's radeonsi): a converter that rounds stores 255 and one that truncates stores 254, which is above the DATE threshold (254.5 / 255) on one and below it on the
 * other. Within 1/1024 of 1.0 the alpha is 1.0; every other value is unchanged (the byte it makes is read through (a8 + 1) >> 1, which a step either way does not move). */
static const char kGlslGsAlpha[] =
    "float p4GsAlpha(float a) { return floor(a * 128.0 + 1.0 / 256.0); }\n"
    "float p4GsAlphaOut(float a) { return a >= 1.0 - 1.0 / 1024.0 ? 1.0 : a; }\n";
/* 1 when a pixel centre exactly on the edge of a quad falls on another side than the GS's top-left rule puts it: the Im2D vertex shader then moves its
 * vertices a little up and left and the fragment shader takes that off the texture coordinates again (P4_TIE_BIAS). llvmpipe and an Adreno 650 include the
 * bottom edge of the picture and leave out the top one, so every sprite and letterbox bar was a row low at integer coordinates. Probed once per context
 * (probe_edge_rule). */
static int sTieBias;
static int sPtankBiasOk = 1; /* the PTank bias form is within tolerance of the GS's blend on this context (probe_ptank_bias), or was not measured */

int p4gl_gl_round_bias(void)
{
    return sRoundBias;
}

/* The pieces of text a stage's source is made of (the shared header, the probe defines, the body): what the compiler gets, and what the program cache keys on. */
static const char *const *sStagePieces; /* extra pieces of fragment source (defines) for the program being built: p4gl_gl_build_program_defs */
static int sStagePieceCount;
static const char *const *sStageVertexPieces; /* the same for the vertex stage (p4gl_gl_build_program_vdefs) */
static int sStageVertexPieceCount;

static GLint stage_sources(GLenum stage, const char *body, const GLchar *sources[16])
{
    GLint count = 0;

    sources[count++] = sIsEs ? (sTexGather ? kGlslHeaderEs31 : kGlslHeaderEs) : (sTexGather ? kGlslHeaderGl400 : kGlslHeaderGl);
    if (sTexGather && stage == GL_FRAGMENT_SHADER) {
        sources[count++] = "#define P4_TEX_GATHER 1\n";
    }
    if (sTieBias) {
        sources[count++] = "#define P4_TIE_BIAS 1\n";
    }
    if (stage == GL_VERTEX_SHADER) {
        /* Every vertex shader computes gl_Position the same way for the same inputs, whatever else its variant adds (a skin, a fetch, a line): the passes of a
         * coplanar surface (the dual and env passes, an alpha-fail pass) are different programs, and without this a compiler may contract a multiply-add in one
         * and not in the other (an Adreno or Mali does) and land the two passes' depths a step apart. */
        sources[count++] = "invariant gl_Position;\n";
        for (int i = 0; i < sStageVertexPieceCount && count < 15; i++) {
            sources[count++] = sStageVertexPieces[i];
        }
    }
    if (stage == GL_FRAGMENT_SHADER) {
        if (sRoundBias) {
            sources[count++] = kGlslRoundBias;
        }
        sources[count++] = kGlslGsAlpha;
        sources[count++] = kGlslBorder;
        for (int i = 0; i < sStagePieceCount && count < 15; i++) {
            sources[count++] = sStagePieces[i];
        }
    }
    sources[count++] = body;
    return count;
}

/* Not inlined: the CRT guard names a host call (this function's fprintf) after the function that holds it, and the reviewed caller list (config/crt_host_adapters.json) must not depend on a compiler's inlining. */
__attribute__((noinline)) GLuint p4gl_gl_compile_shader(GLenum stage, const char *body, const char *what)
{
    const GLchar *sources[16];
    GLint ok = GL_FALSE;
    GLuint shader = p4gl_glCreateShader(stage);
    const GLint count = stage_sources(stage, body, sources);

    p4gl_glShaderSource(shader, count, sources, NULL);
    p4gl_glCompileShader(shader);
    p4gl_glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE) {
        GLchar log[1024];
        GLsizei length = 0;

        p4gl_glGetShaderInfoLog(shader, (GLsizei)sizeof(log), &length, log);
        fprintf(stderr, "p4gl: %s shader compile failed: %s\n", what, log);
        return 0;
    }
    return shader;
}

/* Optional features of the context (P4GL_CAP_*), found once by context_probe. Nothing is required: a renderer optimisation that wants one asks p4gl_gl_caps()
 * and keeps its plain path when the bit is missing. */
static unsigned sCaps;

unsigned p4gl_gl_caps(void)
{
    return sCaps;
}

static const struct { unsigned bit; const char *name; } kCapNames[] = {
    {P4GL_CAP_BUFFER_STORAGE, "buffer_storage"}, {P4GL_CAP_FRAMEBUFFER_FETCH, "framebuffer_fetch"}, {P4GL_CAP_PARALLEL_COMPILE, "parallel_compile"},
    {P4GL_CAP_TIMER_QUERY, "timer_query"}, {P4GL_CAP_MULTI_DRAW, "multi_draw"}, {P4GL_CAP_BASE_VERTEX, "base_vertex"},
    {P4GL_CAP_PROGRAM_BINARY, "program_binary"}, {P4GL_CAP_INVALIDATE, "invalidate"}, {P4GL_CAP_ASTC, "astc"}, {P4GL_CAP_ETC2, "etc2"},
    {P4GL_CAP_BPTC, "bptc"}, {P4GL_CAP_S3TC, "s3tc"}, {P4GL_CAP_GATHER, "texture_gather"}};

static void caps_scan(int es, int major, int minor)
{
    static const struct { const char *ext; unsigned bit; } kExt[] = {
        {"GL_EXT_buffer_storage", P4GL_CAP_BUFFER_STORAGE}, {"GL_ARB_buffer_storage", P4GL_CAP_BUFFER_STORAGE},
        {"GL_EXT_shader_framebuffer_fetch", P4GL_CAP_FRAMEBUFFER_FETCH}, {"GL_ARM_shader_framebuffer_fetch", P4GL_CAP_FRAMEBUFFER_FETCH},
        {"GL_KHR_parallel_shader_compile", P4GL_CAP_PARALLEL_COMPILE}, {"GL_ARB_parallel_shader_compile", P4GL_CAP_PARALLEL_COMPILE},
        {"GL_EXT_disjoint_timer_query", P4GL_CAP_TIMER_QUERY}, {"GL_ARB_timer_query", P4GL_CAP_TIMER_QUERY},
        {"GL_EXT_multi_draw_arrays", P4GL_CAP_MULTI_DRAW}, {"GL_ANGLE_multi_draw", P4GL_CAP_MULTI_DRAW}, {"GL_EXT_multi_draw_indirect", P4GL_CAP_MULTI_DRAW},
        {"GL_ARB_multi_draw_indirect", P4GL_CAP_MULTI_DRAW},
        {"GL_EXT_draw_elements_base_vertex", P4GL_CAP_BASE_VERTEX}, {"GL_OES_draw_elements_base_vertex", P4GL_CAP_BASE_VERTEX},
        {"GL_ARB_draw_elements_base_vertex", P4GL_CAP_BASE_VERTEX},
        {"GL_ARB_get_program_binary", P4GL_CAP_PROGRAM_BINARY}, {"GL_OES_get_program_binary", P4GL_CAP_PROGRAM_BINARY},
        {"GL_ARB_invalidate_subdata", P4GL_CAP_INVALIDATE},
        {"GL_KHR_texture_compression_astc_ldr", P4GL_CAP_ASTC}, {"GL_ARB_ES3_compatibility", P4GL_CAP_ETC2},
        {"GL_ARB_texture_compression_bptc", P4GL_CAP_BPTC}, {"GL_EXT_texture_compression_bptc", P4GL_CAP_BPTC},
        {"GL_EXT_texture_compression_s3tc", P4GL_CAP_S3TC}};
    int n = 0, i;
    unsigned k;

    sCaps = 0;
    if (es) {
        sCaps |= P4GL_CAP_PROGRAM_BINARY | P4GL_CAP_INVALIDATE | P4GL_CAP_ETC2; /* core in OpenGL ES 3.0 */
        if (major > 3 || (major == 3 && minor >= 2)) {
            sCaps |= P4GL_CAP_BASE_VERTEX | P4GL_CAP_ASTC;
        }
        if (major > 3 || (major == 3 && minor >= 1)) {
            sCaps |= P4GL_CAP_GATHER; /* core in ES 3.1 */
        }
    } else {
        if (major >= 4) {
            sCaps |= P4GL_CAP_GATHER; /* core in GL 4.0: the programs are then #version 400 core while the exact GS filter is on */
        }
        if (major > 4 || (major == 4 && minor >= 1)) {
            sCaps |= P4GL_CAP_PROGRAM_BINARY;
        }
        if (major > 4 || (major == 4 && minor >= 3)) {
            sCaps |= P4GL_CAP_INVALIDATE | P4GL_CAP_ETC2;
        }
        if (major > 4 || (major == 4 && minor >= 2)) {
            sCaps |= P4GL_CAP_BPTC; /* core in OpenGL 4.2 */
        }
        if (major > 4 || (major == 4 && minor >= 4)) {
            sCaps |= P4GL_CAP_BUFFER_STORAGE;
        }
        if (major > 3 || (major == 3 && minor >= 2)) {
            sCaps |= P4GL_CAP_BASE_VERTEX;
        }
        if (major > 3 || (major == 3 && minor >= 3)) {
            sCaps |= P4GL_CAP_TIMER_QUERY; /* ARB_timer_query is core in 3.3 */
        }
    }
    if (p4gl_glGetIntegerv == NULL || p4gl_glGetStringi == NULL) {
        return;
    }
    p4gl_glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (i = 0; i < n; i++) {
        const char *e = (const char *)p4gl_glGetStringi(GL_EXTENSIONS, (GLuint)i);

        for (k = 0; e != NULL && k < sizeof kExt / sizeof kExt[0]; k++) {
            if (strcmp(e, kExt[k].ext) == 0) {
                sCaps |= kExt[k].bit;
            }
        }
    }
}

/* The exact GS texture filter (P4PC_GS_TEX_EXACT): see p4gl_im2d.c tex_exact_on for what it does and costs. */
int p4gl_gl_tex_exact(void)
{
    static int v = -1;
    if (v < 0) {
        v = p4gl_gl_opt_in("P4PC_GS_TEX_EXACT");
    }
    return v;
}

int p4gl_gl_tex_gather(void)
{
    return sTexGather;
}

/* Reads the context's identity (ES or desktop, its version, whether a texture border is available) once the entry points are loaded. */
static void context_probe(void)
{
    const char *version = (const char *)p4gl_glGetString(GL_VERSION);
    const char *renderer = (const char *)p4gl_glGetString(GL_RENDERER);
    const char *vendor = (const char *)p4gl_glGetString(GL_VENDOR);
    const char *force = getenv("P4PC_GLES_BORDER");
    int major = 0, minor = 0;
    int n = 0, i;

    if (version == NULL) {
        version = "";
    }
    snprintf(sRenderer, sizeof sRenderer, "%s", renderer != NULL ? renderer : "");
    snprintf(sVendor, sizeof sVendor, "%s", vendor != NULL ? vendor : "");
    snprintf(sDriverId, sizeof sDriverId, "%s|%s|%s", version, renderer != NULL ? renderer : "", vendor != NULL ? vendor : "");
    {
        /* the crash report's gpu line: the driver and the format of the window's frame buffer */
        int r = 0, g = 0, b = 0, a = 0, depth = 0, stencil = 0;
        char note[256];

        SDL_GL_GetAttribute(SDL_GL_RED_SIZE, &r);
        SDL_GL_GetAttribute(SDL_GL_GREEN_SIZE, &g);
        SDL_GL_GetAttribute(SDL_GL_BLUE_SIZE, &b);
        SDL_GL_GetAttribute(SDL_GL_ALPHA_SIZE, &a);
        SDL_GL_GetAttribute(SDL_GL_DEPTH_SIZE, &depth);
        SDL_GL_GetAttribute(SDL_GL_STENCIL_SIZE, &stencil);
        snprintf(note, sizeof note, "%s | %s | %s | window frame buffer R%dG%dB%dA%d depth %d stencil %d", version, renderer != NULL ? renderer : "",
                 vendor != NULL ? vendor : "", r, g, b, a, depth, stencil);
        p4_os_crash_detail_set(P4_OS_CRASH_GPU, note);
    }
    sProgCache = -1;
    sIsEs = strncmp(version, "OpenGL ES", 9) == 0;
    sscanf(version + (sIsEs ? 10 : 0), "%d.%d", &major, &minor);
    sBorderNative = 1;
    if (sIsEs && (major < 3 || (major == 3 && minor < 2))) {
        sBorderNative = 0;
        p4gl_glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (i = 0; i < n; i++) {
            const char *e = (const char *)p4gl_glGetStringi(GL_EXTENSIONS, (GLuint)i);

            if (e != NULL && (strcmp(e, "GL_EXT_texture_border_clamp") == 0 || strcmp(e, "GL_OES_texture_border_clamp") == 0)) {
                sBorderNative = 1;
            }
        }
    }
    if (force != NULL && strcmp(force, "shader") == 0) {
        sBorderNative = 0;
    } else if (force != NULL && strcmp(force, "native") == 0) {
        sBorderNative = 1;
    }
    fprintf(stderr, "p4gl: %s, %s, %s (%s, texture border %s)\n", version, renderer != NULL ? renderer : "?", vendor != NULL ? vendor : "?",
            sIsEs ? "OpenGL ES" : "desktop OpenGL", sBorderNative ? "hardware" : "shader");
    /* The GPU half of the compact start block (p4diag.c): stdout, so a log that only keeps the game's output still names the driver. */
    fprintf(stdout, "orpheus: gpu: vendor=%s renderer=%s version=%s api=%s\n", vendor != NULL ? vendor : "?", renderer != NULL ? renderer : "?", version,
            sIsEs ? "OpenGL ES" : "OpenGL");
    fflush(stdout);
    caps_scan(sIsEs, major, minor);
    sTexGather = p4gl_gl_tex_exact() && (sCaps & P4GL_CAP_GATHER) != 0 && p4gl_gl_feature("P4PC_GS_TEX_GATHER");
    fprintf(stderr, "p4gl: shaders: GLSL %s (context %s %d.%d)\n", sIsEs ? (sTexGather ? "310 es" : "300 es") : (sTexGather ? "400 core" : "330 core"),
            sIsEs ? "OpenGL ES" : "OpenGL", major, minor);
    {
        char line[240];
        size_t len = 0;
        unsigned k;

        for (k = 0; k < sizeof kCapNames / sizeof kCapNames[0] && len < sizeof line; k++) {
            len += (size_t)snprintf(line + len, sizeof line - len, " %s=%d", kCapNames[k].name, (sCaps & kCapNames[k].bit) != 0);
        }
        fprintf(stderr, "p4gl: optional features:%s\n", line);
    }
}

/* Exact comparisons for the CI policy. The i386 build rejects game-side libc references the
 * compiler rewrites (strcmp/strncmp of the fixed renderer buffer against a literal becomes memcmp). */
static int str_is(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int str_starts(const char *s, const char *prefix)
{
    while (*prefix != '\0' && *s == *prefix) {
        s++;
        prefix++;
    }
    return *prefix == '\0';
}

/* P4PC_GATE_RENDERER is one qualified GL_RENDERER or a '|'-separated list of them (the renderers whose frames are byte-identical, the private renderer-gates notes):
 * the loaded renderer must equal one entry, whole and case-insensitively (an entry is never a substring match, so ANGLE's description never passes for the GPU it names). */
static int renderer_listed(const char *list, const char *renderer)
{
    size_t n = strlen(renderer);

    for (;;) {
        size_t len = 0, i;

        while (list[len] != '\0' && list[len] != '|') {
            len++;
        }
        if (len > 0 && len == n) {
            for (i = 0; i < len; i++) {
                char a = list[i], b = renderer[i];

                if (a >= 'A' && a <= 'Z') {
                    a = (char)(a - 'A' + 'a');
                }
                if (b >= 'A' && b <= 'Z') {
                    b = (char)(b - 'A' + 'a');
                }
                if (a != b) {
                    break;
                }
            }
            if (i == len) {
                return 1;
            }
        }
        if (list[len] == '\0') {
            return 0;
        }
        list += len + 1;
    }
}

static int contains_nocase(const char *hay, const char *needle)
{
    size_t n = strlen(needle), i, j;

    for (i = 0; hay[i] != '\0'; i++) {
        for (j = 0; j < n; j++) {
            char a = hay[i + j], b = needle[j];

            if (a == '\0') {
                return 0;
            }
            if (a >= 'A' && a <= 'Z') {
                a = (char)(a - 'A' + 'a');
            }
            if (b >= 'A' && b <= 'Z') {
                b = (char)(b - 'A' + 'a');
            }
            if (a != b) {
                break;
            }
        }
        if (j == n) {
            return 1;
        }
    }
    return 0;
}

/* The limit (percent, as text) a gate judges a frame by. envName (P4PC_REF_MAX, P4PC_CAPTURE_REF_MAX) holds the CTest limit.
 * tests/gate_limits.txt (P4PC_GATE_LIMITS) lists limits for specific renderers, one row per gate (P4PC_GATE_NAME)
 * and renderer: `<gate> <substring of GL_RENDERER or GL_VENDOR, any case> <limit>` (a GPU vendor row matches every GPU of that vendor).
 * The first matching row wins; no row, no file or no context: the CTest limit. */
const char *p4gl_gate_limit(const char *envName)
{
    static char text[40];
    const char *base = getenv(envName);
    const char *path = getenv("P4PC_GATE_LIMITS");
    const char *gate = getenv("P4PC_GATE_NAME");
    FILE *f;
    char line[256];

    if (base == NULL || path == NULL || gate == NULL || sRenderer[0] == '\0' || (f = fopen(path, "r")) == NULL) {
        return base;
    }
    while (fgets(line, sizeof line, f) != NULL) {
        char name[96], pat[96], lim[40];
        char *hash = strchr(line, '#');

        if (hash != NULL) {
            *hash = '\0';
        }
        if (sscanf(line, "%95s %95s %39s", name, pat, lim) == 3 && strcmp(name, gate) == 0 &&
            (contains_nocase(sRenderer, pat) || contains_nocase(sVendor, pat))) {
            snprintf(text, sizeof text, "%s", lim);
            fclose(f);
            fprintf(stderr, "p4gl: gate %s: limit %s for a renderer matching '%s' (the ctest limit is %s)\n", gate, text, pat, base);
            return text;
        }
    }
    fclose(f);
    return base;
}

/* Resolves one entry point. Prints the missing name; returns 0 on success. */
static int p4gl_resolve(void **slot, const char *name)
{
    *slot = (void *)p4gl_win_proc(name);
    if (*slot == NULL) {
        fprintf(stderr, "p4gl: GL entry point %s not available\n", name);
        return 1;
    }
    return 0;
}

/* P4PC_TURBO=2: draw calls outside the flips just before a captured frame are dropped (p4gl_gl_set_draw), the rasteriser being
 * nearly all of an unattended run's time. Clears and draws are skipped; uploads, blits and state calls still run, so the
 * textures and render targets a later frame samples are valid. */
static void (P4GL_APIENTRY *sRealClear)(GLbitfield mask);
static void (P4GL_APIENTRY *sRealDrawArrays)(GLenum mode, GLint first, GLsizei count);
static void (P4GL_APIENTRY *sRealDrawArraysInstanced)(GLenum, GLint, GLsizei, GLsizei);
static void (P4GL_APIENTRY *sRealDrawElements)(GLenum mode, GLsizei count, GLenum type, const void *indices);

static void P4GL_APIENTRY skipClear(GLbitfield mask) { (void)mask; }
static void P4GL_APIENTRY skipDrawArrays(GLenum mode, GLint first, GLsizei count) { (void)mode; (void)first; (void)count; }
static void P4GL_APIENTRY skipDrawArraysInstanced(GLenum m, GLint f, GLsizei n, GLsizei instances)
{
    (void)m; (void)f; (void)n; (void)instances;
}
static void P4GL_APIENTRY skipDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices)
{
    (void)mode;
    (void)count;
    (void)type;
    (void)indices;
}

static int sDrawOn = 1;

int p4gl_gl_draw_enabled(void)
{
    return sDrawOn;
}

int p4gl_gl_prepare_draw(void)
{
    static int observed = -1;

    if (sDrawOn) {
        return 1;
    }
    if (observed < 0) {
        observed = getenv("P4PC_DRAW_LOG") != NULL || getenv("P4PC_DRAW_UPTO") != NULL ||
                   getenv("P4PC_DRAW_SKIP") != NULL || getenv("P4PC_GS_LOG") != NULL ||
                   getenv("P4PC_GS_SKIP") != NULL || getenv("P4PC_GLSTATS") != NULL;
    }
    return observed;
}

static int sDrawSuppressed;

static void apply_draw_pointers(void)
{
    const int on = sDrawOn && !sDrawSuppressed;
    if (sRealClear == NULL) {
        sRealClear = p4gl_glClear;
        sRealDrawArrays = p4gl_glDrawArrays;
        sRealDrawArraysInstanced = p4gl_glDrawArraysInstanced;
        sRealDrawElements = p4gl_glDrawElements;
    }
    p4gl_glClear = on ? sRealClear : skipClear;
    p4gl_glDrawArrays = on ? sRealDrawArrays : skipDrawArrays;
    p4gl_glDrawArraysInstanced = on ? sRealDrawArraysInstanced : skipDrawArraysInstanced;
    p4gl_glDrawElements = on ? sRealDrawElements : skipDrawElements;
}

void p4gl_gl_set_draw(int on)
{
    sDrawOn = on != 0;
    apply_draw_pointers();
}

/* Render-only suppression for hidden ordering-table scopes (mod HUD groups,
 * p4gl_im2d.c): clears and draws are dropped like P4PC_TURBO=2's, while the
 * game's callbacks, glyph/sprite bookkeeping, uploads and state still run. */
void p4gl_gl_suppress_draw(int suppressed)
{
    if (sDrawSuppressed == (suppressed != 0)) return;
    sDrawSuppressed = suppressed != 0;
    apply_draw_pointers();
}

/* P4PC_GLSTATS=1: counts of the GL calls the frames make, printed every 1000 presented frames by p4gl_gl_stats_report (called
 * from the flip, src/render/p4gl_context.c). The counting wrappers sit on the function pointers, so they cost nothing when off. */
static struct {
    unsigned draws, bufferData, bufferBytes, texParam, texImage, copyTex, useProgram, bindTexture, uniforms;
} sStats;
static int sStatsOn;
static FILE *sHitchTrace;

static void hitch_note_at(const char *kind, uint64_t start, uint64_t end, unsigned object, int width, int height)
{
    if (!sHitchTrace || !start) return;
    fprintf(sHitchTrace, "%s,%llu,%llu,%u,%d,%d\n", kind, (unsigned long long)start,
            (unsigned long long)(end - start), object, width, height);
}

static void hitch_note(const char *kind, uint64_t start, unsigned object, int width, int height)
{
    if (sHitchTrace && start)
        hitch_note_at(kind, start, p4gl_profile_now_ns(), object, width, height);
}

uint64_t p4gl_gl_hitch_begin(void)
{
    return sHitchTrace ? p4gl_profile_now_ns() : 0;
}

void p4gl_gl_hitch_api(const char *kind, uint64_t start, GLuint object, int width, int height)
{
    if (sHitchTrace && start) {
        const uint64_t end = p4gl_profile_now_ns();
        if (end - start >= 1000000ull)
            hitch_note_at(kind, start, end, object, width, height);
    }
}

static void (P4GL_APIENTRY *rCompileShader)(GLuint);
static void (P4GL_APIENTRY *rLinkProgram)(GLuint);
static void P4GL_APIENTRY cCompileShader(GLuint shader)
{
    const uint64_t start = p4gl_profile_now_ns();
    rCompileShader(shader);
    hitch_note("compile_shader_api", start, shader, 0, 0);
}
static void P4GL_APIENTRY cLinkProgram(GLuint program)
{
    const uint64_t start = p4gl_profile_now_ns();
    rLinkProgram(program);
    hitch_note("link_program_api", start, program, 0, 0);
}

static void (P4GL_APIENTRY *rDrawArrays)(GLenum, GLint, GLsizei);
static void (P4GL_APIENTRY *rDrawArraysInstanced)(GLenum, GLint, GLsizei, GLsizei);
static void (P4GL_APIENTRY *rDrawElements)(GLenum, GLsizei, GLenum, const void *);
static void (P4GL_APIENTRY *rBufferData)(GLenum, GLsizeiptr, const void *, GLenum);
static void (P4GL_APIENTRY *rTexParameteri)(GLenum, GLenum, GLint);
static void (P4GL_APIENTRY *rTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
static void (P4GL_APIENTRY *rTexSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *);
static void (P4GL_APIENTRY *rCopyTexSubImage2D)(GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei);
static void (P4GL_APIENTRY *rUseProgram)(GLuint);
static void (P4GL_APIENTRY *rBindTexture)(GLenum, GLuint);
static void (P4GL_APIENTRY *rUniform1i)(GLint, GLint);
static void (P4GL_APIENTRY *rUniform1f)(GLint, GLfloat);
static void (P4GL_APIENTRY *rUniform2f)(GLint, GLfloat, GLfloat);
static void (P4GL_APIENTRY *rClear)(GLbitfield);
static void (P4GL_APIENTRY *rBlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
static void (P4GL_APIENTRY *rFlush)(void);
static void (P4GL_APIENTRY *rReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);
static GLenum (P4GL_APIENTRY *rGetError)(void);
static void P4GL_APIENTRY cFlush(void)
{
    const uint64_t start = p4gl_profile_now_ns();
    rFlush();
    p4gl_gl_hitch_api("flush_api", start, 0, 0, 0);
}
static void P4GL_APIENTRY cReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum t, void *p)
{
    const uint64_t start = p4gl_profile_now_ns();
    rReadPixels(x, y, w, h, f, t, p);
    p4gl_gl_hitch_api("read_pixels_api", start, f, w, h);
}
static GLenum P4GL_APIENTRY cGetError(void)
{
    const uint64_t start = p4gl_profile_now_ns();
    GLenum result = rGetError();
    p4gl_gl_hitch_api("get_error_api", start, result, 0, 0);
    return result;
}
static void P4GL_APIENTRY cClear(GLbitfield mask)
{
    p4gl_profile_touch();
    const uint64_t start = sHitchTrace ? p4gl_profile_now_ns() : 0;
    rClear(mask);
    if (start) p4gl_gl_hitch_api("clear_api", start, mask, 0, 0);
}
static void P4GL_APIENTRY cBlitFramebuffer(GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield mask, GLenum filter)
{
    const unsigned previous = p4gl_profile_feedback_begin();
    p4gl_profile_touch();
    const uint64_t start = sHitchTrace ? p4gl_profile_now_ns() : 0;
    rBlitFramebuffer(a, b, c, d, e, f, g, h, mask, filter);
    if (start) p4gl_gl_hitch_api("blit_framebuffer_api", start, mask, 0, 0);
    p4gl_profile_feedback_end(previous);
}
static void P4GL_APIENTRY cDrawArrays(GLenum m, GLint f, GLsizei n)
{
    p4gl_profile_touch(); sStats.draws++;
    const uint64_t start = sHitchTrace ? p4gl_profile_now_ns() : 0;
    rDrawArrays(m, f, n);
    if (start) p4gl_gl_hitch_api("draw_arrays_api", start, m, n, 1);
}
static void P4GL_APIENTRY cDrawArraysInstanced(GLenum m, GLint f, GLsizei n, GLsizei instances)
{
    p4gl_profile_touch(); sStats.draws++;
    const uint64_t start = sHitchTrace ? p4gl_profile_now_ns() : 0;
    rDrawArraysInstanced(m, f, n, instances);
    if (start) p4gl_gl_hitch_api("draw_arrays_instanced_api", start, m, n, instances);
}
static void P4GL_APIENTRY cDrawElements(GLenum m, GLsizei n, GLenum t, const void *i)
{
    p4gl_profile_touch(); sStats.draws++;
    const uint64_t start = sHitchTrace ? p4gl_profile_now_ns() : 0;
    rDrawElements(m, n, t, i);
    if (start) p4gl_gl_hitch_api("draw_elements_api", start, m, n, 1);
}
static void P4GL_APIENTRY cBufferData(GLenum t, GLsizeiptr s, const void *d, GLenum u)
{
    p4gl_profile_touch(); sStats.bufferData++; sStats.bufferBytes += (unsigned)s;
    const uint64_t start = sHitchTrace ? p4gl_profile_now_ns() : 0;
    rBufferData(t, s, d, u);
    if (start) p4gl_gl_hitch_api(d ? "buffer_data_api" : "buffer_orphan_api", start, t, (int)s, (int)u);
}
static void P4GL_APIENTRY cTexParameteri(GLenum t, GLenum p, GLint v) { sStats.texParam++; rTexParameteri(t, p, v); }
static void P4GL_APIENTRY cTexImage2D(GLenum t, GLint l, GLint i, GLsizei w, GLsizei h, GLint b, GLenum f, GLenum ty, const void *p)
{
    const uint64_t start = sHitchTrace != NULL ? p4gl_profile_now_ns() : 0;
    p4gl_profile_touch();
    sStats.texImage++;
    rTexImage2D(t, l, i, w, h, b, f, ty, p);
    if (sHitchTrace != NULL) hitch_note("tex_image_api", start, 0, w, h);
}
static void P4GL_APIENTRY cTexSubImage2D(GLenum t, GLint l, GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum ty, const void *p)
{
    const uint64_t start = sHitchTrace != NULL ? p4gl_profile_now_ns() : 0;
    p4gl_profile_touch();
    sStats.texImage++;
    rTexSubImage2D(t, l, x, y, w, h, f, ty, p);
    if (sHitchTrace != NULL) hitch_note("tex_subimage_api", start, 0, w, h);
}
static void P4GL_APIENTRY cCopyTexSubImage2D(GLenum t, GLint l, GLint xo, GLint yo, GLint x, GLint y, GLsizei w, GLsizei h)
{
    const unsigned previous = p4gl_profile_feedback_begin();
    p4gl_profile_touch();
    sStats.copyTex++;
    const uint64_t start = sHitchTrace ? p4gl_profile_now_ns() : 0;
    rCopyTexSubImage2D(t, l, xo, yo, x, y, w, h);
    if (start) p4gl_gl_hitch_api("copy_tex_subimage_api", start, t, w, h);
    p4gl_profile_feedback_end(previous);
}
static void P4GL_APIENTRY cUseProgram(GLuint p) { sStats.useProgram++; rUseProgram(p); }
static void P4GL_APIENTRY cBindTexture(GLenum t, GLuint n) { sStats.bindTexture++; rBindTexture(t, n); }
static void P4GL_APIENTRY cUniform1i(GLint l, GLint v) { sStats.uniforms++; rUniform1i(l, v); }
static void P4GL_APIENTRY cUniform1f(GLint l, GLfloat v) { sStats.uniforms++; rUniform1f(l, v); }
static void P4GL_APIENTRY cUniform2f(GLint l, GLfloat a, GLfloat b) { sStats.uniforms++; rUniform2f(l, a, b); }

static void stats_install(void)
{
    sStatsOn = 1;
    rClear = p4gl_glClear; p4gl_glClear = cClear;
    rBlitFramebuffer = p4gl_glBlitFramebuffer; p4gl_glBlitFramebuffer = cBlitFramebuffer;
    const char *trace = getenv("P4PC_GL_HITCH_TRACE");
    if (sHitchTrace == NULL && trace != NULL && *trace != '\0') {
        sHitchTrace = fopen(trace, "w");
        if (sHitchTrace != NULL) {
            setvbuf(sHitchTrace, NULL, _IOFBF, 65536);
            fprintf(sHitchTrace, "kind,timestamp_ns,duration_ns,object,width,height\n");
        } else {
            fprintf(stderr, "p4gl: cannot open hitch trace %s\n", trace);
        }
    }
    if (sHitchTrace != NULL) {
        rCompileShader = p4gl_glCompileShader; p4gl_glCompileShader = cCompileShader;
        rLinkProgram = p4gl_glLinkProgram; p4gl_glLinkProgram = cLinkProgram;
        rFlush = p4gl_glFlush; p4gl_glFlush = cFlush;
        rReadPixels = p4gl_glReadPixels; p4gl_glReadPixels = cReadPixels;
        rGetError = p4gl_glGetError; p4gl_glGetError = cGetError;
    }
    rDrawArrays = p4gl_glDrawArrays; p4gl_glDrawArrays = cDrawArrays;
    rDrawArraysInstanced = p4gl_glDrawArraysInstanced; p4gl_glDrawArraysInstanced = cDrawArraysInstanced;
    rDrawElements = p4gl_glDrawElements; p4gl_glDrawElements = cDrawElements;
    rBufferData = p4gl_glBufferData; p4gl_glBufferData = cBufferData;
    rTexParameteri = p4gl_glTexParameteri; p4gl_glTexParameteri = cTexParameteri;
    rTexImage2D = p4gl_glTexImage2D; p4gl_glTexImage2D = cTexImage2D;
    rTexSubImage2D = p4gl_glTexSubImage2D; p4gl_glTexSubImage2D = cTexSubImage2D;
    rCopyTexSubImage2D = p4gl_glCopyTexSubImage2D; p4gl_glCopyTexSubImage2D = cCopyTexSubImage2D;
    rUseProgram = p4gl_glUseProgram; p4gl_glUseProgram = cUseProgram;
    rBindTexture = p4gl_glBindTexture; p4gl_glBindTexture = cBindTexture;
    rUniform1i = p4gl_glUniform1i; p4gl_glUniform1i = cUniform1i;
    rUniform1f = p4gl_glUniform1f; p4gl_glUniform1f = cUniform1f;
    rUniform2f = p4gl_glUniform2f; p4gl_glUniform2f = cUniform2f;
}

/* P4PC_GLERR=1: glGetError after every draw, clear, copy, blit and texture upload, printed with the call's name (first 40 only). For bringing up a new GL
 * implementation (ANGLE on Metal, a phone driver): the first INVALID_OPERATION names the call that the driver refuses. Installed outermost. */
static int sErrPrinted;
static void (P4GL_APIENTRY *eDrawArrays)(GLenum, GLint, GLsizei);
static void (P4GL_APIENTRY *eDrawArraysInstanced)(GLenum, GLint, GLsizei, GLsizei);
static void (P4GL_APIENTRY *eDrawElements)(GLenum, GLsizei, GLenum, const void *);
static void (P4GL_APIENTRY *eClear)(GLbitfield);
static void (P4GL_APIENTRY *eCopyTexSubImage2D)(GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei);
static void (P4GL_APIENTRY *eBlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
static void (P4GL_APIENTRY *eTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
static void (P4GL_APIENTRY *eTexSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *);
static void err_check(const char *what)
{
    GLenum e;

    while ((e = p4gl_glGetError()) != GL_NO_ERROR) {
        if (sErrPrinted++ < 40) {
            fprintf(stderr, "p4gl: GL error 0x%x after %s\n", e, what);
        }
    }
}
static void P4GL_APIENTRY xDrawArrays(GLenum m, GLint f, GLsizei n) { eDrawArrays(m, f, n); err_check("glDrawArrays"); }
static void P4GL_APIENTRY xDrawArraysInstanced(GLenum m, GLint f, GLsizei n, GLsizei instances)
{
    eDrawArraysInstanced(m, f, n, instances); err_check("glDrawArraysInstanced");
}
static void P4GL_APIENTRY xDrawElements(GLenum m, GLsizei n, GLenum t, const void *i) { eDrawElements(m, n, t, i); err_check("glDrawElements"); }
static void P4GL_APIENTRY xClear(GLbitfield m) { eClear(m); err_check("glClear"); }
static void P4GL_APIENTRY xCopyTexSubImage2D(GLenum t, GLint l, GLint xo, GLint yo, GLint x, GLint y, GLsizei w, GLsizei h) { eCopyTexSubImage2D(t, l, xo, yo, x, y, w, h); err_check("glCopyTexSubImage2D"); }
static void P4GL_APIENTRY xBlitFramebuffer(GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield m, GLenum fl) { eBlitFramebuffer(a, b, c, d, e, f, g, h, m, fl); err_check("glBlitFramebuffer"); }
static void P4GL_APIENTRY xTexImage2D(GLenum t, GLint l, GLint i, GLsizei w, GLsizei h, GLint b, GLenum f, GLenum ty, const void *p) { eTexImage2D(t, l, i, w, h, b, f, ty, p); err_check("glTexImage2D"); }
static void P4GL_APIENTRY xTexSubImage2D(GLenum t, GLint l, GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum ty, const void *p) { eTexSubImage2D(t, l, x, y, w, h, f, ty, p); err_check("glTexSubImage2D"); }

static void errcheck_install(void)
{
    eDrawArrays = p4gl_glDrawArrays; p4gl_glDrawArrays = xDrawArrays;
    eDrawArraysInstanced = p4gl_glDrawArraysInstanced; p4gl_glDrawArraysInstanced = xDrawArraysInstanced;
    eDrawElements = p4gl_glDrawElements; p4gl_glDrawElements = xDrawElements;
    eClear = p4gl_glClear; p4gl_glClear = xClear;
    eCopyTexSubImage2D = p4gl_glCopyTexSubImage2D; p4gl_glCopyTexSubImage2D = xCopyTexSubImage2D;
    eBlitFramebuffer = p4gl_glBlitFramebuffer; p4gl_glBlitFramebuffer = xBlitFramebuffer;
    eTexImage2D = p4gl_glTexImage2D; p4gl_glTexImage2D = xTexImage2D;
    eTexSubImage2D = p4gl_glTexSubImage2D; p4gl_glTexSubImage2D = xTexSubImage2D;
}

/* A diagnostic's switch: off unless the environment variable of that name is "1". Callers read it once. */
int p4gl_gl_opt_in(const char *name)
{
    const char *v = getenv(name);

    return v != NULL && v[0] == '1';
}

/* A renderer optimisation's switch: on unless the environment variable of that name is "0" (for A/B captures and for diagnosing a driver). Callers read it once. */
int p4gl_gl_feature(const char *name)
{
    const char *v = getenv(name);

    return v == NULL || v[0] != '0';
}

/* ---- program binary cache (P4PC_PROGCACHE=0 turns it off; p4gl_progcache.h has the key and the file format) ----
 * A program is linked from source once per driver; its binary goes to <preferences>/shadercache/<driver>-<key>.bin and later runs load it instead of compiling and
 * linking (the first start on a driver, and every start after a driver update, still pay for the compiles). The key covers the driver's identity strings and all source
 * text of both stages, so a changed shader or driver finds no file; a file that fails its checks or that the driver refuses is removed and the program built from source. */
static char sProgDir[600];
static char sProgPrefix[9]; /* the first characters of every file name of this driver */

static SDL_EnumerationResult progcache_prune_entry(void *userdata, const char *dirname, const char *fname)
{
    unsigned *own = (unsigned *)userdata;
    char path[900];

    snprintf(path, sizeof path, "%s%s", dirname, fname);
    if (strncmp(fname, sProgPrefix, 8) != 0) {
        SDL_RemovePath(path); /* another driver's, or an old format's */
    } else {
        (*own)++;
    }
    return SDL_ENUM_CONTINUE;
}

static void progcache_driver_prefix(char out[9])
{
    P4ProgKey id;
    char hex[33];

    p4gl_progkey_init(&id);
    p4gl_progkey_add(&id, sDriverId, strlen(sDriverId));
    p4gl_progkey_hex(&id, hex);
    memcpy(out, hex, 8);
    out[8] = '\0';
}

/* The folder that holds shadercache/: {data}/cache/ when RecompLauncher started the game (RECOMPLAUNCHER_DATA: caches go under {data}/cache), else
 * the player's per-user folder. Freed with SDL_free; NULL when neither is available. */
static char *shader_cache_root(void)
{
    const char *data = SDL_getenv("RECOMPLAUNCHER_DATA");

    if (data != NULL && data[0] != '\0') {
        size_t n = strlen(data);
        char *out = NULL;

        if (SDL_asprintf(&out, "%s%scache/", data, data[n - 1] == '/' || data[n - 1] == '\\' ? "" : "/") < 0) {
            return NULL;
        }
        return out;
    }
    return SDL_GetPrefPath("Orpheus", "Persona3FES");
}

static int progcache_usable(void)
{
    if (sProgCache < 0) {
        char *pref;
        GLint formats = 0;

        sProgCache = 0;
        if (p4gl_gl_feature("P4PC_PROGCACHE") && sBinaryFns && (sCaps & P4GL_CAP_PROGRAM_BINARY) != 0) {
            p4gl_glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
            pref = formats > 0 ? shader_cache_root() : NULL;
            if (pref != NULL) {
                unsigned own = 0;

                snprintf(sProgDir, sizeof sProgDir, "%sshadercache/", pref);
                SDL_free(pref);
                progcache_driver_prefix(sProgPrefix);
                SDL_CreateDirectory(sProgDir);
                SDL_EnumerateDirectory(sProgDir, progcache_prune_entry, &own);
                if (own > 96) { /* shaders edited over many versions: start over */
                    sProgPrefix[0] = '\0'; /* matches no name: every file is removed */
                    SDL_EnumerateDirectory(sProgDir, progcache_prune_entry, &own);
                    progcache_driver_prefix(sProgPrefix);
                }
                sProgCache = 1;
            }
        }
    }
    return sProgCache == 1;
}

static void progcache_key(P4ProgKey *key, const char *vertexBody, const char *fragmentBody)
{
    const GLchar *sources[16];
    GLint n;

    p4gl_progkey_init(key);
    p4gl_progkey_add(key, sDriverId, strlen(sDriverId));
    n = stage_sources(GL_VERTEX_SHADER, vertexBody, sources);
    for (GLint i = 0; i < n; i++) {
        p4gl_progkey_add(key, sources[i], strlen(sources[i]));
    }
    p4gl_progkey_add(key, "|", 1);
    n = stage_sources(GL_FRAGMENT_SHADER, fragmentBody, sources);
    for (GLint i = 0; i < n; i++) {
        p4gl_progkey_add(key, sources[i], strlen(sources[i]));
    }
}

static void progcache_path(char *out, size_t size, const P4ProgKey *key)
{
    char hex[33];

    p4gl_progkey_hex(key, hex);
    snprintf(out, size, "%s%s-%s.bin", sProgDir, sProgPrefix, hex);
}

/* A linked program from the cache, or 0. */
static GLuint progcache_load(const P4ProgKey *key)
{
    char path[900];
    size_t size = 0, length = 0;
    uint32_t format = 0;
    const uint8_t *binary = NULL;
    void *file;
    GLuint program = 0;
    GLint ok = GL_FALSE;

    progcache_path(path, sizeof path, key);
    file = SDL_LoadFile(path, &size);
    if (file == NULL) {
        return 0;
    }
    if (p4gl_progblob_check((const uint8_t *)file, size, key, &format, &binary, &length)) {
        program = p4gl_glCreateProgram();
        p4gl_glProgramBinary(program, (GLenum)format, binary, (GLsizei)length);
        p4gl_glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (ok != GL_TRUE) {
            p4gl_glDeleteProgram(program);
            program = 0;
        }
    }
    SDL_free(file);
    if (program == 0) {
        SDL_RemovePath(path); /* damaged, or a binary this driver no longer accepts */
    }
    return program;
}

static void progcache_store(const P4ProgKey *key, GLuint program)
{
    char path[900], tmp[920];
    GLint length = 0;
    GLsizei got = 0;
    GLenum format = 0;
    uint8_t *file;
    SDL_IOStream *out;

    p4gl_glGetProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &length);
    if (length <= 0 || length > (16 << 20)) {
        return;
    }
    file = (uint8_t *)malloc(P4_PROGBLOB_HEADER + (size_t)length);
    if (file == NULL) {
        return;
    }
    p4gl_glGetProgramBinary(program, length, &got, &format, file + P4_PROGBLOB_HEADER);
    if (got > 0 && got <= length) {
        p4gl_progblob_header(file, key, (uint32_t)format, file + P4_PROGBLOB_HEADER, (size_t)got);
        progcache_path(path, sizeof path, key);
        snprintf(tmp, sizeof tmp, "%s.tmp", path);
        out = SDL_IOFromFile(tmp, "wb");
        if (out != NULL) {
            const size_t total = P4_PROGBLOB_HEADER + (size_t)got;
            const int whole = SDL_WriteIO(out, file, total) == total;

            if (!SDL_CloseIO(out) || !whole || !SDL_RenamePath(tmp, path)) {
                SDL_RemovePath(tmp);
            }
        }
    }
    free(file);
}

/* Not inlined, like p4gl_gl_compile_shader: the CRT guard names the function that holds a host call. */
__attribute__((noinline)) GLuint p4gl_gl_build_program(const char *vertexBody, const char *fragmentBody, const char *what)
{
    const int cache = progcache_usable();
    const Uint64 t0 = SDL_GetTicksNS();
    P4ProgKey key;
    GLuint vs, fs, program;
    GLint ok = GL_FALSE;

    if (cache) {
        progcache_key(&key, vertexBody, fragmentBody);
        program = progcache_load(&key);
        if (program != 0) {
            fprintf(stderr, "p4gl: %s program loaded from the binary cache in %.1f ms\n", what, (double)(SDL_GetTicksNS() - t0) * 1e-6);
            return program;
        }
    }
    vs = p4gl_gl_compile_shader(GL_VERTEX_SHADER, vertexBody, what);
    fs = vs != 0 ? p4gl_gl_compile_shader(GL_FRAGMENT_SHADER, fragmentBody, what) : 0;
    if (vs == 0 || fs == 0) {
        if (vs != 0) {
            p4gl_glDeleteShader(vs);
        }
        return 0;
    }
    program = p4gl_glCreateProgram();
    if (cache) {
        p4gl_glProgramParameteri(program, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
    }
    p4gl_glAttachShader(program, vs);
    p4gl_glAttachShader(program, fs);
    p4gl_glLinkProgram(program);
    p4gl_glGetProgramiv(program, GL_LINK_STATUS, &ok);
    p4gl_glDeleteShader(vs);
    p4gl_glDeleteShader(fs);
    if (ok != GL_TRUE) {
        fprintf(stderr, "p4gl: %s program link failed\n", what);
        p4gl_glDeleteProgram(program);
        return 0;
    }
    if (cache) {
        progcache_store(&key, program);
    }
    fprintf(stderr, "p4gl: %s program built from source in %.1f ms\n", what, (double)(SDL_GetTicksNS() - t0) * 1e-6);
    return program;
}

/* p4gl_gl_build_program with extra pieces of source in front of the fragment body (the program cache keys on them too): one shader text, many programs, no text joined. */
GLuint p4gl_gl_build_program_defs(const char *vertexBody, const char *fragmentBody, const char *what, const char *const *fragmentPieces, int pieceCount)
{
    return p4gl_gl_build_program_vdefs(vertexBody, fragmentBody, what, NULL, 0, fragmentPieces, pieceCount);
}

GLuint p4gl_gl_build_program_vdefs(const char *vertexBody, const char *fragmentBody, const char *what, const char *const *vertexPieces, int vertexPieceCount,
                                   const char *const *fragmentPieces, int fragmentPieceCount)
{
    GLuint program;

    sStageVertexPieces = vertexPieces;
    sStageVertexPieceCount = vertexPieceCount;
    sStagePieces = fragmentPieces;
    sStagePieceCount = fragmentPieceCount;
    program = p4gl_gl_build_program(vertexBody, fragmentBody, what);
    sStageVertexPieces = NULL;
    sStageVertexPieceCount = 0;
    sStagePieces = NULL;
    sStagePieceCount = 0;
    return program;
}

void p4gl_gl_uniform_locations(GLuint program, int n, const char *const *names, GLint *out)
{
    int i;

    if (p4gl_rt_active()) {
        p4gl_rt_uniform_locations(program, (GLsizei)n, (const GLchar *const *)names, out);
        return;
    }
    for (i = 0; i < n; i++) {
        out[i] = p4gl_glGetUniformLocation(program, names[i]);
    }
}

/* Per-frame averages since the last report, with the time the caller spent in the swap and in the whole present. */
void p4gl_gl_stats_report(unsigned frames, double swapMs, double presentMs)
{
    if (!sStatsOn) {
        return;
    }
    fprintf(stderr,
            "p4gl stats: %u frames: per frame %.1f draws, %.1f buffer uploads (%.1f KB), %.1f tex params, %.1f tex uploads, %.1f fb copies, %.1f program switches, %.1f texture binds, %.1f uniforms; swap %.3f ms, present %.3f ms\n",
            frames, (double)sStats.draws / frames, (double)sStats.bufferData / frames, (double)sStats.bufferBytes / 1024.0 / frames,
            (double)sStats.texParam / frames, (double)sStats.texImage / frames, (double)sStats.copyTex / frames,
            (double)sStats.useProgram / frames, (double)sStats.bindTexture / frames, (double)sStats.uniforms / frames, swapMs / frames, presentMs / frames);
    if (sHitchTrace != NULL) fflush(sHitchTrace);
    memset(&sStats, 0, sizeof sStats);
}

/* Redundant-state filter. The 2D and 3D paths set the whole state of a draw (program, uniforms, texture and its four sampler
 * parameters, blend, depth, colour mask) every time, 72 draws and 170 sampler parameters a frame in a menu; a GL driver pays for
 * each call whether or not the state changed (about 40% of the frame time in a menu, measured on a recent NVIDIA GPU: 870 to 1500 flips/s).
 * These wrappers remember what the context holds and pass a call on only when it changes something (program, uniforms, textures,
 * sampler parameters, buffer and vertex array bindings, viewport). The cache starts as "unknown", so the first call always passes.
 * Only state this file's pointers set is tracked: nothing else in the process issues GL calls. Fixed-function state is lazy, below.
 * P4PC_GLCACHE=0 turns the whole layer off.
 *
 * Tried and dropped, no gain on the same measurement: a ring buffer with glBufferSubData instead of glBufferData per draw, and merging
 * consecutive draws of equal state into one (41 draws a frame instead of 72, but the extra vertex copies cost as much as the calls saved). */
enum { C_PROGS = 64, C_LOCS = 48, C_TEXS = 8192, C_UNITS = 4 };
static struct { uint32_t v[4]; unsigned char kind, valid; } sU[C_PROGS][C_LOCS];
static GLuint sProg = 0xFFFFFFFFu, sBoundVao = 0xFFFFFFFFu, sBoundArray = 0xFFFFFFFFu;
static GLuint sTexBound[C_UNITS] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
static unsigned sUnit;
static int sUnitSet; /* sUnit is what the context holds (an ActiveTexture to the unit it already has is not sent) */
static struct { GLint s, t, min, mag; } sTexParams[C_TEXS];
static GLenum sCapName[8];
static GLint sViewport[4];
static int sViewportSet;
static void (P4GL_APIENTRY *kUseProgram)(GLuint), (P4GL_APIENTRY *kBindTexture)(GLenum, GLuint), (P4GL_APIENTRY *kActiveTexture)(GLenum);
static void (P4GL_APIENTRY *kTexParameteri)(GLenum, GLenum, GLint), (P4GL_APIENTRY *kDeleteTextures)(GLsizei, const GLuint *);
static void (P4GL_APIENTRY *kUniform1i)(GLint, GLint), (P4GL_APIENTRY *kUniform1f)(GLint, GLfloat), (P4GL_APIENTRY *kUniform2f)(GLint, GLfloat, GLfloat);
static void (P4GL_APIENTRY *kUniform3f)(GLint, GLfloat, GLfloat, GLfloat), (P4GL_APIENTRY *kUniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
static void (P4GL_APIENTRY *kBindBuffer)(GLenum, GLuint), (P4GL_APIENTRY *kBindVertexArray)(GLuint), (P4GL_APIENTRY *kLinkProgram)(GLuint);
static void (P4GL_APIENTRY *kDeleteBuffers)(GLsizei, const GLuint *);
static void (P4GL_APIENTRY *kEnable)(GLenum), (P4GL_APIENTRY *kDisable)(GLenum), (P4GL_APIENTRY *kBlendFunc)(GLenum, GLenum);
static void (P4GL_APIENTRY *kBlendFuncSeparate)(GLenum, GLenum, GLenum, GLenum), (P4GL_APIENTRY *kBlendEquation)(GLenum);
static void (P4GL_APIENTRY *kDepthFunc)(GLenum), (P4GL_APIENTRY *kDepthMask)(GLboolean), (P4GL_APIENTRY *kCullFace)(GLenum), (P4GL_APIENTRY *kFrontFace)(GLenum);
static void (P4GL_APIENTRY *kColorMask)(GLboolean, GLboolean, GLboolean, GLboolean), (P4GL_APIENTRY *kViewport)(GLint, GLint, GLsizei, GLsizei);

/* True when the uniform at the current program's `loc` already holds these n 32-bit words of this kind (and records them if not). */
static int uniform_same(GLint loc, int kind, const void *words, int n)
{
    uint32_t w[4] = {0, 0, 0, 0};
    unsigned char *kv;

    if (sProg >= C_PROGS || loc < 0 || loc >= C_LOCS) {
        return 0;
    }
    memcpy(w, words, (size_t)n * 4u);
    if (sU[sProg][loc].valid && sU[sProg][loc].kind == kind && memcmp(sU[sProg][loc].v, w, 16) == 0) {
        return 1;
    }
    memcpy(sU[sProg][loc].v, w, 16);
    kv = &sU[sProg][loc].kind;
    *kv = (unsigned char)kind;
    sU[sProg][loc].valid = 1;
    return 0;
}
static void P4GL_APIENTRY wUseProgram(GLuint p) { if (p != sProg) { sProg = p; kUseProgram(p); } }
static void P4GL_APIENTRY wActiveTexture(GLenum u)
{
    if (u >= GL_TEXTURE0 && u < GL_TEXTURE0 + C_UNITS) {
        const unsigned idx = (unsigned)(u - GL_TEXTURE0);

        if (sUnitSet && sUnit == idx) {
            return;
        }
        sUnit = idx;
        sUnitSet = 1;
    } else {
        sUnitSet = 0;
    }
    kActiveTexture(u);
}
static void P4GL_APIENTRY wBindTexture(GLenum target, GLuint tex)
{
    if (target == GL_TEXTURE_2D && sUnit < C_UNITS) {
        if (sTexBound[sUnit] == tex) {
            return;
        }
        sTexBound[sUnit] = tex;
    }
    
    kBindTexture(target, tex);
}
static void P4GL_APIENTRY wDeleteTextures(GLsizei n, const GLuint *tex)
{
    GLsizei i;
    unsigned u;

    
    for (i = 0; i < n; i++) {
        if (tex[i] < C_TEXS) {
            sTexParams[tex[i]].s = sTexParams[tex[i]].t = sTexParams[tex[i]].min = sTexParams[tex[i]].mag = -1;
        }
        for (u = 0; u < C_UNITS; u++) {
            if (sTexBound[u] == tex[i]) {
                sTexBound[u] = 0;
            }
        }
    }
    kDeleteTextures(n, tex);
}
static void P4GL_APIENTRY wTexParameteri(GLenum target, GLenum pname, GLint v)
{
    GLuint tex = sUnit < C_UNITS ? sTexBound[sUnit] : 0xFFFFFFFFu;

    if (target == GL_TEXTURE_2D && tex < C_TEXS) {
        GLint *slot = pname == GL_TEXTURE_WRAP_S ? &sTexParams[tex].s : pname == GL_TEXTURE_WRAP_T ? &sTexParams[tex].t
                    : pname == GL_TEXTURE_MIN_FILTER ? &sTexParams[tex].min : pname == GL_TEXTURE_MAG_FILTER ? &sTexParams[tex].mag : NULL;
        if (slot != NULL) {
            if (*slot == v) {
                return;
            }
            *slot = v;
        }
    }
    
    kTexParameteri(target, pname, v);
}
static void P4GL_APIENTRY wUniform1i(GLint l, GLint a) { if (!uniform_same(l, 1, &a, 1)) { kUniform1i(l, a); } }
static void P4GL_APIENTRY wUniform1f(GLint l, GLfloat a) { if (!uniform_same(l, 2, &a, 1)) { kUniform1f(l, a); } }
static void P4GL_APIENTRY wUniform2f(GLint l, GLfloat a, GLfloat b) { GLfloat v[2] = {a, b}; if (!uniform_same(l, 3, v, 2)) { kUniform2f(l, a, b); } }
static void P4GL_APIENTRY wUniform3f(GLint l, GLfloat a, GLfloat b, GLfloat c) { GLfloat v[3] = {a, b, c}; if (!uniform_same(l, 4, v, 3)) { kUniform3f(l, a, b, c); } }
static void P4GL_APIENTRY wUniform4f(GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d) { GLfloat v[4] = {a, b, c, d}; if (!uniform_same(l, 5, v, 4)) { kUniform4f(l, a, b, c, d); } }
static void P4GL_APIENTRY wLinkProgram(GLuint p)
{
    
    if (p < C_PROGS) {
        memset(sU[p], 0, sizeof sU[p]);
    }
    kLinkProgram(p);
}
static void P4GL_APIENTRY wBindBuffer(GLenum target, GLuint b)
{
    if (target == GL_ARRAY_BUFFER) {
        if (sBoundArray == b) {
            return;
        }
        sBoundArray = b;
    }
    kBindBuffer(target, b);
}
/* Deleting the buffer that is bound unbinds it in the driver; the name may then come back from glGenBuffers, and its bind must not be mistaken for a
 * repeat of the one the cache remembers (the vertex data would go to buffer 0: tests/gl_cache_test.c). */
static void P4GL_APIENTRY wDeleteBuffers(GLsizei n, const GLuint *bufs)
{
    GLsizei i;

    for (i = 0; i < n; i++) {
        if (bufs[i] == sBoundArray) {
            sBoundArray = 0;
        }
    }
    kDeleteBuffers(n, bufs);
}
static void P4GL_APIENTRY wBindVertexArray(GLuint a) { if (a != sBoundVao) { sBoundVao = a; kBindVertexArray(a); } }
/* Fixed-function state is lazy: a call only records what the game wants (the D_ values) and nothing reaches the driver until a draw, a
 * clear or a copy needs it (sync_state, which applies what differs from what the driver holds, the A_ values). The 2D path sets
 * and then restores the depth mask, colour mask, blend and cull state around every single draw, so the eager cache saw 0, 1, 0, 1 and
 * passed every call on; here a restore followed by the same setting never reaches the driver. */
static signed char sCapD[8], sCapA[8];
static GLenum sBlendD[4], sBlendA[4], sBlendEqD, sBlendEqA, sDepthFuncD, sDepthFuncA, sCullD, sCullA, sFrontD, sFrontA;
static int sBlendSet; /* GL_ZERO is 0: sBlendD[0] != 0 cannot tell "no blend recorded yet" from a GL_ZERO source factor */
static signed char sDepthMaskD = -1, sDepthMaskA = -1;
static GLfloat sBlendColorD[4], sBlendColorA[4];
static int sBlendColorSet;
/* 0: the driver holds everything recorded (sync_state has nothing to do). Every writer of a D_ value or of an A_ value sets it. */
static int sStateDirty = 1;
static void (P4GL_APIENTRY *kBlendColor)(GLfloat, GLfloat, GLfloat, GLfloat);
static signed char sColorMaskD[4] = {-1, -1, -1, -1}, sColorMaskA[4] = {-1, -1, -1, -1};
static void cap_set(GLenum cap, int on)
{
    int i;

    for (i = 0; i < 8; i++) {
        if (sCapName[i] == cap || sCapName[i] == 0) {
            if (sCapName[i] == 0) {
                sCapName[i] = cap;
                sCapD[i] = sCapA[i] = -1;
            }
            sCapD[i] = (signed char)on;
            sStateDirty = 1;
            return;
        }
    }
    /* more caps than the table holds: eager */
    (on ? kEnable : kDisable)(cap);
}
static void P4GL_APIENTRY wEnable(GLenum cap) { cap_set(cap, 1); }
static void P4GL_APIENTRY wDisable(GLenum cap) { cap_set(cap, 0); }
static void P4GL_APIENTRY wBlendFunc(GLenum s, GLenum d) { sStateDirty = 1; sBlendSet = 1; sBlendD[0] = s; sBlendD[1] = d; sBlendD[2] = s; sBlendD[3] = d; }
static void P4GL_APIENTRY wBlendFuncSeparate(GLenum a, GLenum b, GLenum c, GLenum d) { sStateDirty = 1; sBlendSet = 1; sBlendD[0] = a; sBlendD[1] = b; sBlendD[2] = c; sBlendD[3] = d; }
static void P4GL_APIENTRY wBlendEquation(GLenum m) { sStateDirty = 1; sBlendEqD = m; }
static void P4GL_APIENTRY wBlendColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
    sStateDirty = 1;
    sBlendColorD[0] = r; sBlendColorD[1] = g; sBlendColorD[2] = b; sBlendColorD[3] = a;
    sBlendColorSet = 1;
}
static void P4GL_APIENTRY wDepthFunc(GLenum f) { sStateDirty = 1; sDepthFuncD = f; }
static void P4GL_APIENTRY wDepthMask(GLboolean f) { sStateDirty = 1; sDepthMaskD = (signed char)f; }
static void P4GL_APIENTRY wCullFace(GLenum m) { sStateDirty = 1; sCullD = m; }
static void P4GL_APIENTRY wFrontFace(GLenum m) { sStateDirty = 1; sFrontD = m; }
static void P4GL_APIENTRY wColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a)
{
    sStateDirty = 1;
    sColorMaskD[0] = (signed char)r; sColorMaskD[1] = (signed char)g; sColorMaskD[2] = (signed char)b; sColorMaskD[3] = (signed char)a;
}
static int state_pending(void)
{
    int i;

    for (i = 0; i < 8; i++) {
        if (sCapName[i] != 0 && sCapD[i] >= 0 && sCapD[i] != sCapA[i]) {
            return 1;
        }
    }
    return (sBlendColorSet == 1 && memcmp(sBlendColorD, sBlendColorA, sizeof sBlendColorD) != 0) ||
           (sBlendSet && memcmp(sBlendD, sBlendA, sizeof sBlendD) != 0) || (sBlendEqD != 0 && sBlendEqD != sBlendEqA) ||
           (sDepthFuncD != 0 && sDepthFuncD != sDepthFuncA) || (sCullD != 0 && sCullD != sCullA) || (sFrontD != 0 && sFrontD != sFrontA) ||
           (sDepthMaskD >= 0 && sDepthMaskD != sDepthMaskA) ||
           (sColorMaskD[0] >= 0 && memcmp(sColorMaskD, sColorMaskA, sizeof sColorMaskD) != 0);
}
/* Applies the recorded fixed-function state that differs from the driver's. */
static void sync_state(void)
{
    int i;

    if (!sStateDirty) {
        return;
    }
    sStateDirty = 0;
    for (i = 0; i < 8; i++) {
        if (sCapName[i] != 0 && sCapD[i] >= 0 && sCapD[i] != sCapA[i]) {
            (sCapD[i] ? kEnable : kDisable)(sCapName[i]);
            sCapA[i] = sCapD[i];
        }
    }
    if (sBlendSet && memcmp(sBlendD, sBlendA, sizeof sBlendD) != 0) {
        kBlendFuncSeparate(sBlendD[0], sBlendD[1], sBlendD[2], sBlendD[3]);
        memcpy(sBlendA, sBlendD, sizeof sBlendD);
    }
    if (sBlendColorSet == 1 && memcmp(sBlendColorD, sBlendColorA, sizeof sBlendColorD) != 0) {
        kBlendColor(sBlendColorD[0], sBlendColorD[1], sBlendColorD[2], sBlendColorD[3]);
        memcpy(sBlendColorA, sBlendColorD, sizeof sBlendColorD);
    }
    if (sBlendEqD != 0 && sBlendEqD != sBlendEqA) { kBlendEquation(sBlendEqD); sBlendEqA = sBlendEqD; }
    if (sDepthFuncD != 0 && sDepthFuncD != sDepthFuncA) { kDepthFunc(sDepthFuncD); sDepthFuncA = sDepthFuncD; }
    if (sCullD != 0 && sCullD != sCullA) { kCullFace(sCullD); sCullA = sCullD; }
    if (sFrontD != 0 && sFrontD != sFrontA) { kFrontFace(sFrontD); sFrontA = sFrontD; }
    if (sDepthMaskD >= 0 && sDepthMaskD != sDepthMaskA) { kDepthMask((GLboolean)sDepthMaskD); sDepthMaskA = sDepthMaskD; }
    if (sColorMaskD[0] >= 0 && memcmp(sColorMaskD, sColorMaskA, sizeof sColorMaskD) != 0) {
        kColorMask((GLboolean)sColorMaskD[0], (GLboolean)sColorMaskD[1], (GLboolean)sColorMaskD[2], (GLboolean)sColorMaskD[3]);
        memcpy(sColorMaskA, sColorMaskD, sizeof sColorMaskD);
    }
}
static void P4GL_APIENTRY wViewport(GLint x, GLint y, GLsizei w, GLsizei h)
{
    if (sViewportSet && sViewport[0] == x && sViewport[1] == y && sViewport[2] == w && sViewport[3] == h) {
        return;
    }
    
    sViewportSet = 1; sViewport[0] = x; sViewport[1] = y; sViewport[2] = w; sViewport[3] = h;
    kViewport(x, y, w, h);
}

int p4gl_gl_viewport(int v[4])
{
    int i;

    if (!sViewportSet) return 0;
    for (i = 0; i < 4; i++) v[i] = (int)sViewport[i];
    return 1;
}

/* A DATE shadow run is consecutive in the state cache's draw stream, not in
 * a particular model's material table. A write, target switch or different
 * snapshot ends the run. An eligible mesh publishes its tag *after* drawing. */
unsigned p4gl_date_stencil_tag;
static int sDateStencil, sWindowStencil;
int p4gl_date_stencil_enabled(void) { return sDateStencil; }
int p4gl_date_window_stencil(void) { return sWindowStencil; }

/* Draws, clears and copies read the fixed-function state, so they apply the recorded state first. */
static void (P4GL_APIENTRY *kDrawArrays)(GLenum, GLint, GLsizei);
static void (P4GL_APIENTRY *kDrawArraysInstanced)(GLenum, GLint, GLsizei, GLsizei);
static void (P4GL_APIENTRY *kDrawElements)(GLenum, GLsizei, GLenum, const void *);
static void (P4GL_APIENTRY *kClear)(GLbitfield);
static void (P4GL_APIENTRY *kCopyTexSubImage2D)(GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei);
static void (P4GL_APIENTRY *kBlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
static void P4GL_APIENTRY wDrawArrays(GLenum mode, GLint first, GLsizei count) { p4gl_date_stencil_tag = 0; sync_state(); kDrawArrays(mode, first, count); }
static void P4GL_APIENTRY wDrawArraysInstanced(GLenum m, GLint f, GLsizei n, GLsizei instances)
{
    p4gl_date_stencil_tag = 0; sync_state(); kDrawArraysInstanced(m, f, n, instances);
}
static void P4GL_APIENTRY wDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices) { p4gl_date_stencil_tag = 0; sync_state(); kDrawElements(mode, count, type, indices); }
static void P4GL_APIENTRY wClear(GLbitfield m) { p4gl_date_stencil_tag = 0; sync_state(); kClear(m); }
static void P4GL_APIENTRY wCopyTexSubImage2D(GLenum t, GLint l, GLint xo, GLint yo, GLint x, GLint y, GLsizei w, GLsizei h) { p4gl_date_stencil_tag = 0; sync_state(); kCopyTexSubImage2D(t, l, xo, yo, x, y, w, h); }
static void P4GL_APIENTRY wBlitFramebuffer(GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield m, GLenum fl) { p4gl_date_stencil_tag = 0; sync_state(); kBlitFramebuffer(a, b, c, d, e, f, g, h, m, fl); }

/* Always inlined into p4gl_gl_load, where the guard's reviewed memset caller is listed (a compiler that kept it apart made a new caller). */
static inline __attribute__((always_inline)) void cache_install(void)
{
    memset(sTexParams, 0xFF, sizeof sTexParams);
    sUnit = 0;
    sUnitSet = 0;
#define WRAP(name) k##name = p4gl_gl##name; p4gl_gl##name = w##name
    WRAP(UseProgram); WRAP(ActiveTexture); WRAP(BindTexture); WRAP(DeleteTextures); WRAP(TexParameteri);
    WRAP(Uniform1i); WRAP(Uniform1f); WRAP(Uniform2f); WRAP(Uniform3f); WRAP(Uniform4f); WRAP(LinkProgram);
    WRAP(BindBuffer); WRAP(DeleteBuffers); WRAP(BindVertexArray); WRAP(Enable); WRAP(Disable); WRAP(BlendFunc); WRAP(BlendFuncSeparate);
    kDrawArrays = p4gl_glDrawArrays; p4gl_glDrawArrays = wDrawArrays;
    kDrawArraysInstanced = p4gl_glDrawArraysInstanced; p4gl_glDrawArraysInstanced = wDrawArraysInstanced;
    kDrawElements = p4gl_glDrawElements; p4gl_glDrawElements = wDrawElements;
    kClear = p4gl_glClear; p4gl_glClear = wClear;
    kCopyTexSubImage2D = p4gl_glCopyTexSubImage2D; p4gl_glCopyTexSubImage2D = wCopyTexSubImage2D;
    kBlitFramebuffer = p4gl_glBlitFramebuffer; p4gl_glBlitFramebuffer = wBlitFramebuffer;
        WRAP(BlendEquation); WRAP(BlendColor); WRAP(DepthFunc); WRAP(DepthMask); WRAP(CullFace); WRAP(FrontFace); WRAP(ColorMask); WRAP(Viewport);
#undef WRAP
}

/* Passes of the layer's own (p4gl_gl.h). Everything saved is the cache's record: the driver already holds what the pass set, and the
 * restored recorded state reaches it at the next draw (sync_state), as for any other change of the game's wishes. */
static struct {
    int active;
    GLenum capName[8];
    signed char capD[8];
    GLenum blendD[4], blendEqD, depthFuncD, cullD, frontD;
    signed char depthMaskD, colorMaskD[4];
    GLfloat blendColorD[4];
    int blendColorSet;
    GLint viewport[4];
    int viewportSet;
    unsigned unit;
    GLuint texBound[C_UNITS], prog, vao;
} sPass;

int p4gl_gl_pass_begin(void)
{
    if (kUseProgram == NULL || sPass.active) {
        return 0; /* no cache (P4PC_GLCACHE=0), or a pass inside a pass */
    }
    memcpy(sPass.capName, sCapName, sizeof sCapName);
    memcpy(sPass.capD, sCapD, sizeof sCapD);
    memcpy(sPass.blendD, sBlendD, sizeof sBlendD);
    sPass.blendEqD = sBlendEqD; sPass.depthFuncD = sDepthFuncD; sPass.cullD = sCullD; sPass.frontD = sFrontD;
    sPass.depthMaskD = sDepthMaskD;
    memcpy(sPass.colorMaskD, sColorMaskD, sizeof sColorMaskD);
    memcpy(sPass.blendColorD, sBlendColorD, sizeof sBlendColorD);
    sPass.blendColorSet = sBlendColorSet;
    memcpy(sPass.viewport, sViewport, sizeof sViewport);
    sPass.viewportSet = sViewportSet;
    sPass.unit = sUnit;
    memcpy(sPass.texBound, sTexBound, sizeof sTexBound);
    sPass.prog = sProg;
    sPass.vao = sBoundVao;
    sPass.active = 1;
    cap_set(GL_BLEND, 0);
    cap_set(GL_DEPTH_TEST, 0);
    cap_set(0x0B44u /* GL_CULL_FACE */, 0);
    cap_set(0x0C11u /* GL_SCISSOR_TEST */, 0);
    wColorMask(1, 1, 1, 1);
    return 1;
}

void p4gl_gl_pass_end(void)
{
    unsigned u;

    if (!sPass.active) {
        return;
    }
    sPass.active = 0;
    sStateDirty = 1;
    memcpy(sCapName, sPass.capName, sizeof sCapName);
    memcpy(sCapD, sPass.capD, sizeof sCapD);
    memcpy(sBlendD, sPass.blendD, sizeof sBlendD);
    sBlendEqD = sPass.blendEqD; sDepthFuncD = sPass.depthFuncD; sCullD = sPass.cullD; sFrontD = sPass.frontD;
    sDepthMaskD = sPass.depthMaskD;
    memcpy(sColorMaskD, sPass.colorMaskD, sizeof sColorMaskD);
    memcpy(sBlendColorD, sPass.blendColorD, sizeof sBlendColorD);
    sBlendColorSet = sPass.blendColorSet;
    if (sPass.viewportSet) {
        wViewport(sPass.viewport[0], sPass.viewport[1], sPass.viewport[2], sPass.viewport[3]);
    }
    for (u = 0; u < C_UNITS; u++) {
        if (sPass.texBound[u] != 0xFFFFFFFFu && sTexBound[u] != sPass.texBound[u]) {
            wActiveTexture(GL_TEXTURE0 + u);
            wBindTexture(GL_TEXTURE_2D, sPass.texBound[u]);
        }
    }
    wActiveTexture(GL_TEXTURE0 + sPass.unit);
    if (sPass.prog != 0xFFFFFFFFu) {
        wUseProgram(sPass.prog);
    }
    if (sPass.vao != 0xFFFFFFFFu) {
        wBindVertexArray(sPass.vao);
    }
}

void p4gl_gl_context_reset(void)
{
    int i;

    memset(sU, 0, sizeof sU);
    sProg = sBoundVao = sBoundArray = 0xFFFFFFFFu;
    for (i = 0; i < C_UNITS; i++) {
        sTexBound[i] = 0xFFFFFFFFu;
    }
    memset(sTexParams, 0xFF, sizeof sTexParams);
    sUnit = 0;
    sUnitSet = 0;
    sViewportSet = 0;
    /* the recorded (D) fixed-function state is what the game asked for and stays; what the new context holds (A) is unknown */
    sStateDirty = 1;
    for (i = 0; i < 8; i++) {
        sCapA[i] = -1;
    }
    memset(sBlendA, 0xFF, sizeof sBlendA);
    memset(sBlendColorA, 0xFF, sizeof sBlendColorA);
    sBlendEqA = sDepthFuncA = sCullA = sFrontA = 0;
    sDepthMaskA = -1;
    memset(sColorMaskA, 0xFF, sizeof sColorMaskA);
}

void p4gl_gl_clear_black(void)
{
    /* the bound framebuffer, whatever colour mask the game has recorded; the recorded mask is applied again at the next draw */
    p4gl_glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    if (kClear != NULL && kColorMask != NULL) {
        kColorMask(1, 1, 1, 1);
        p4gl_date_stencil_tag = 0;
        kClear(GL_COLOR_BUFFER_BIT);
        memset(sColorMaskA, 0xFF, sizeof sColorMaskA);
        sStateDirty = 1;
    } else {
        p4gl_glColorMask(1, 1, 1, 1);
        p4gl_glClear(GL_COLOR_BUFFER_BIT);
    }
}

/* ---- the startup probes' results, kept per driver (P4PC_GLPROBE_CACHE=0 or P4PC_PROGCACHE=0 turns it off) ----
 * The three probes below (the window's sRGB encoding, the colour output's rounding, the edge rule) draw and read back the same few pixels on every start and on
 * every context replaced after a pause, though their results are properties of the driver. The first start on a driver measures them and writes the results to
 * <preferences>/shadercache/<driver>-probes.bin (the program cache's folder and file container: the file belongs to the driver by its name and key, and is removed
 * with that driver's other files when the driver changes); later starts read it and skip the probes. The key covers the driver's identity strings, the context
 * kind and the probes' shader text. Nothing is kept when a probe was forced by its P4PC_ variable, in a CI or gate run (a gate has to measure what it judges), on
 * a software renderer (llvmpipe's rounding follows the thread's MXCSR, not the driver), or when a probe did not complete. */
static const char kRoundVs[] =
    "void main() {\n"
    "    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
    "    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";
static const char kRoundFs[] =
    "out vec4 o;\n"
    "void main() {\n"
    "    o = vec4(vec3(127.6 / 255.0), 1.0);\n"
    "}\n";
static const char kEdgeVs[] =
    "const vec2 kP[6] = vec2[6](vec2(1.0, 1.0), vec2(3.0, 1.0), vec2(1.0, 3.0), vec2(3.0, 1.0), vec2(3.0, 3.0), vec2(1.0, 3.0));\n"
    "void main() {\n"
    "    vec2 p = kP[gl_VertexID];\n"
    "    gl_Position = vec4((p.x + 0.5) / 4.0 * 2.0 - 1.0, 1.0 - (p.y + 0.5) / 4.0 * 2.0, 0.0, 1.0);\n"
    "}\n";
static const char kEdgeFs[] =
    "out vec4 o;\n"
    "void main() {\n"
    "    o = vec4(1.0);\n"
    "}\n";

/* The PTank bias probe (probe_ptank_bias): a 256 x 36 target. Column x is the destination Cd = x (written as (x + 1/4) / 255 by pass 0), row y one of 6 source colours x 6 fragment alphas
 * (the colours and the PTank haze's alphas 2..4 of 128, with 6, 8 and 16 around them), blended by the production bias statement (P4GL_PTANK_BIAS_STMT) over 32 layers under the GL blend
 * (SRC_ALPHA, ONE_MINUS_SRC_ALPHA) the PTank draws use. */
static const char kPtankProbeFs[] =
    "uniform int uPass;\n"
    "out vec4 fragColor;\n"
    "const float kCs[6] = float[6](0.0, 40.0, 100.0, 160.0, 220.0, 255.0);\n"
    "const float kAs[6] = float[6](2.0, 3.0, 4.0, 6.0, 8.0, 16.0);\n"
    "void main() {\n"
    "    ivec2 p = ivec2(gl_FragCoord.xy);\n"
    "    if (uPass == 0) {\n"
    "        fragColor = vec4(vec3((float(p.x) + 0.25) / 255.0), 1.0);\n"
    "        return;\n"
    "    }\n"
    "    vec4 c = vec4(vec3(kCs[p.y / 6] / 255.0), kAs[p.y % 6] / 128.0);\n"
    P4GL_PTANK_BIAS_STMT
    "    fragColor = c;\n"
    "}\n";
enum { P4_PROBE_WINDOW = 1, P4_PROBE_ROUND = 2, P4_PROBE_EDGE = 4, P4_PROBE_PTANK = 8, P4_PROBE_ALL = 15, P4_PROBE_WORDS = 9, P4_PROBE_FORMAT = 0x50524232u };
/* round, tie, window encoded before the switch, window encodes now, the two first readings, GL_FRAMEBUFFER_SRGB switchable, bits of the probes that completed */
static int32_t sProbe[P4_PROBE_WORDS];
static int sProbeUse;                  /* the cache may be read and written for this context */
static int sProbeHit;                  /* the results came from the cache */
static char sProbePath[900];
static P4ProgKey sProbeKey;
static uint64_t sProbeNs;              /* time the probes took, for the log */
static void (P4GL_APIENTRY *sDeleteVertexArrays)(GLsizei n, const GLuint *arrays); /* optional: resolved by p4gl_gl_load, absent from the shared table */

__attribute__((noinline)) static uint64_t probe_now(void)
{
    return SDL_GetTicksNS();
}

/* Decides whether the cache applies to this context and reads it. */
__attribute__((noinline)) static void probe_cache_begin(void)
{
    static const char *const kForced[] = {"P4PC_CI_GL_MODE", "P4PC_CI_HARDWARE_GL", "P4PC_CI_GL_RENDERER", "P4PC_GATE_RENDERER", "P4PC_OUTPUT_ROUNDING", "P4PC_WINDOW_SRGB"};
    static const char *const kSoftware[] = {"llvmpipe", "softpipe", "swiftshader", "warp", "software", "basic render", "gdi generic"};
    char dir[700], prefix[9];
    char *pref;
    size_t i, size = 0, length = 0;
    uint32_t format = 0;
    const uint8_t *binary = NULL;
    void *file;

    sProbeUse = sProbeHit = 0;
    sProbeNs = 0;
    memset(sProbe, 0, sizeof sProbe);
    if (!p4gl_gl_feature("P4PC_PROGCACHE") || !p4gl_gl_feature("P4PC_GLPROBE_CACHE") || sDriverId[0] == '\0') {
        return;
    }
    for (i = 0; i < sizeof kForced / sizeof kForced[0]; i++) {
        if (getenv(kForced[i]) != NULL) {
            return;
        }
    }
    for (i = 0; i < sizeof kSoftware / sizeof kSoftware[0]; i++) {
        if (contains_nocase(sRenderer, kSoftware[i])) {
            return;
        }
    }
    pref = shader_cache_root();
    if (pref == NULL) {
        return;
    }
    snprintf(dir, sizeof dir, "%sshadercache/", pref);
    SDL_free(pref);
    SDL_CreateDirectory(dir);
    progcache_driver_prefix(prefix);
    snprintf(sProbePath, sizeof sProbePath, "%s%s-probes.bin", dir, prefix);
    p4gl_progkey_init(&sProbeKey);
    p4gl_progkey_add(&sProbeKey, sDriverId, strlen(sDriverId));
    p4gl_progkey_add(&sProbeKey, sIsEs ? "es" : "gl", 2);
    p4gl_progkey_add(&sProbeKey, kRoundVs, sizeof kRoundVs);
    p4gl_progkey_add(&sProbeKey, kRoundFs, sizeof kRoundFs);
    p4gl_progkey_add(&sProbeKey, kEdgeVs, sizeof kEdgeVs);
    p4gl_progkey_add(&sProbeKey, kEdgeFs, sizeof kEdgeFs);
    p4gl_progkey_add(&sProbeKey, kPtankProbeFs, sizeof kPtankProbeFs);
    p4gl_progkey_add(&sProbeKey, "ptank-bias-verdict-2", 20); /* the probe's judging rule: raise the number when it changes */
    sProbeUse = 1;
    file = SDL_LoadFile(sProbePath, &size);
    if (file == NULL) {
        return;
    }
    if (p4gl_progblob_check((const uint8_t *)file, size, &sProbeKey, &format, &binary, &length) && format == P4_PROBE_FORMAT && length == sizeof sProbe &&
        p4gl_progblob_get32(binary + 4 * (P4_PROBE_WORDS - 1)) == P4_PROBE_ALL) {
        for (i = 0; i < P4_PROBE_WORDS; i++) {
            sProbe[i] = (int32_t)p4gl_progblob_get32(binary + 4 * i);
        }
        sProbeHit = 1;
    } else {
        SDL_RemovePath(sProbePath); /* damaged or another format */
    }
    SDL_free(file);
}

/* After the probes: logs them and writes what they measured, once, when every one completed. */
__attribute__((noinline)) static void probe_cache_end(void)
{
    uint8_t file[P4_PROGBLOB_HEADER + 4 * P4_PROBE_WORDS];
    char tmp[920];
    SDL_IOStream *out;

    fprintf(stderr, "p4gl: startup probes %s in %u us (round %d, edge %d, window %d, PTank bias %s)\n", sProbeHit ? "from the cache" : "measured", (unsigned)(sProbeNs / 1000u), sProbe[0],
            sProbe[1], sProbe[3], sProbe[7] == 2 ? "not used" : sPtankBiasOk ? "within tolerance" : "off, exact form");
    if (!sProbeUse || sProbeHit || sProbe[P4_PROBE_WORDS - 1] != P4_PROBE_ALL) {
        return;
    }
    for (size_t i = 0; i < P4_PROBE_WORDS; i++) {
        p4gl_progblob_put32(file + P4_PROGBLOB_HEADER + 4 * i, (uint32_t)sProbe[i]);
    }
    p4gl_progblob_header(file, &sProbeKey, P4_PROBE_FORMAT, file + P4_PROGBLOB_HEADER, 4 * P4_PROBE_WORDS);
    snprintf(tmp, sizeof tmp, "%s.tmp", sProbePath);
    out = SDL_IOFromFile(tmp, "wb");
    if (out != NULL) {
        const int whole = SDL_WriteIO(out, file, sizeof file) == sizeof file;

        if (!SDL_CloseIO(out) || !whole || !SDL_RenamePath(tmp, sProbePath)) {
            SDL_RemovePath(tmp);
        }
    }
}

/* The GL objects a probe made go away with it: a context lives for the whole run, and a new one after every pause. Names that were never made are 0. */
static void probe_free(GLuint vs, GLuint fs, GLuint prog, GLuint tex, GLuint fbo, GLuint vao)
{
    p4gl_glUseProgram(0);
    if (vao != 0) {
        p4gl_glBindVertexArray(0);
        if (sDeleteVertexArrays != NULL) {
            sDeleteVertexArrays(1, &vao);
        }
    }
    p4gl_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    p4gl_glBindTexture(GL_TEXTURE_2D, 0);
    if (prog != 0) {
        p4gl_glDeleteProgram(prog);
    }
    if (vs != 0) {
        p4gl_glDeleteShader(vs);
    }
    if (fs != 0) {
        p4gl_glDeleteShader(fs);
    }
    if (fbo != 0) {
        p4gl_glDeleteFramebuffers(1, &fbo);
    }
    if (tex != 0) {
        p4gl_glDeleteTextures(1, &tex);
    }
}

/* Draws a constant 127.6/255 into a 4x4 target and reads it back: 128 is rounding, 127 truncation. P4PC_OUTPUT_ROUNDING=nearest|trunc skips it. Runs on a
 * fresh context (the entry points just loaded, the recorded state not yet applied): the draw bypasses the state cache, and every binding it made is undone. */
static void probe_output_rounding(void)
{
    const char *force = getenv("P4PC_OUTPUT_ROUNDING");
    const uint64_t t0 = probe_now();
    GLuint vs, fs, prog = 0, tex = 0, fbo = 0, vao = 0;
    GLint ok = GL_FALSE, vp[4] = {0, 0, 0, 0};
    unsigned char px[4] = {0, 0, 0, 0};

    sRoundBias = 0;
    if (force != NULL && force[0] != '\0') {
        sRoundBias = strcmp(force, "nearest") == 0;
        return;
    }
    if (sProbeHit) {
        sRoundBias = sProbe[0] != 0;
        return;
    }
    vs = p4gl_gl_compile_shader(GL_VERTEX_SHADER, kRoundVs, "output rounding probe");
    fs = p4gl_gl_compile_shader(GL_FRAGMENT_SHADER, kRoundFs, "output rounding probe");
    if (vs == 0 || fs == 0) {
        probe_free(vs, fs, 0, 0, 0, 0);
        return;
    }
    prog = p4gl_glCreateProgram();
    p4gl_glAttachShader(prog, vs);
    p4gl_glAttachShader(prog, fs);
    p4gl_glLinkProgram(prog);
    p4gl_glGetProgramiv(prog, 0x8B82u /* GL_LINK_STATUS */, &ok);
    if (ok != GL_TRUE) {
        probe_free(vs, fs, prog, 0, 0, 0);
        return;
    }
    p4gl_glGetIntegerv(0x0BA2u /* GL_VIEWPORT */, vp);
    p4gl_glGenTextures(1, &tex);
    p4gl_glBindTexture(GL_TEXTURE_2D, tex);
    p4gl_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    p4gl_glGenFramebuffers(1, &fbo);
    p4gl_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    p4gl_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    if (p4gl_glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        p4gl_glGenVertexArrays(1, &vao);
        p4gl_glBindVertexArray(vao);
        p4gl_glUseProgram(prog);
        p4gl_glViewport(0, 0, 4, 4);
        (kDrawArrays != NULL ? kDrawArrays : p4gl_glDrawArrays)(GL_TRIANGLES, 0, 3);
        p4gl_glReadPixels(1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
        sRoundBias = px[0] >= 128;
        sProbe[0] = sRoundBias;
        sProbe[P4_PROBE_WORDS - 1] |= P4_PROBE_ROUND;
    }
    probe_free(vs, fs, prog, tex, fbo, vao);
    p4gl_glViewport(vp[0], vp[1], vp[2], vp[3]);
    sProbeNs += probe_now() - t0;
    fprintf(stderr, "p4gl: colour output %s (127.6/255 reads back as %u)\n", sRoundBias ? "rounds, shaders truncate as the GS does" : "truncates", (unsigned)px[0]);
}

/* Which side of an edge a pixel centre exactly on it falls on. A quad from (1, 1) to (3, 3) in a 4 x 4 target, mapped as the Im2D shader maps (a vertex at an
 * integer coordinate is a pixel centre), covers the pixels 1 and 2 in each direction under the GS's top-left rule (the centre of pixel 1 is on the quad's top
 * and left edges, that of pixel 3 on its bottom and right ones). Any other coverage turns the vertex shader's bias on. */
static void probe_edge_rule(void)
{
    const uint64_t t0 = probe_now();
    GLuint vs, fs, prog = 0, tex = 0, fbo = 0, vao = 0;
    GLint ok = GL_FALSE, vp[4] = {0, 0, 0, 0};
    unsigned char px[4 * 4 * 4];
    int x;
    int y;
    int mismatch = 0;

    sTieBias = 0;
    if (sProbeHit) {
        sTieBias = sProbe[1] != 0;
        return;
    }
    memset(px, 0, sizeof px);
    vs = p4gl_gl_compile_shader(GL_VERTEX_SHADER, kEdgeVs, "edge rule probe");
    fs = p4gl_gl_compile_shader(GL_FRAGMENT_SHADER, kEdgeFs, "edge rule probe");
    if (vs == 0 || fs == 0) {
        probe_free(vs, fs, 0, 0, 0, 0);
        return;
    }
    prog = p4gl_glCreateProgram();
    p4gl_glAttachShader(prog, vs);
    p4gl_glAttachShader(prog, fs);
    p4gl_glLinkProgram(prog);
    p4gl_glGetProgramiv(prog, 0x8B82u /* GL_LINK_STATUS */, &ok);
    if (ok != GL_TRUE) {
        probe_free(vs, fs, prog, 0, 0, 0);
        return;
    }
    p4gl_glGetIntegerv(0x0BA2u /* GL_VIEWPORT */, vp);
    p4gl_glGenTextures(1, &tex);
    p4gl_glBindTexture(GL_TEXTURE_2D, tex);
    p4gl_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    p4gl_glGenFramebuffers(1, &fbo);
    p4gl_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    p4gl_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    if (p4gl_glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        p4gl_glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        p4gl_glClear(GL_COLOR_BUFFER_BIT);
        p4gl_glGenVertexArrays(1, &vao);
        p4gl_glBindVertexArray(vao);
        p4gl_glUseProgram(prog);
        p4gl_glViewport(0, 0, 4, 4);
        (kDrawArrays != NULL ? kDrawArrays : p4gl_glDrawArrays)(GL_TRIANGLES, 0, 6);
        p4gl_glReadPixels(0, 0, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, px);
        for (y = 0; y < 4; y++) {
            for (x = 0; x < 4; x++) {
                const int covered = px[((3 - y) * 4 + x) * 4] != 0; /* GL's first row is the bottom: image row y is GL row 3 - y */

                mismatch |= covered != (x >= 1 && x <= 2 && y >= 1 && y <= 2);
            }
        }
        sTieBias = mismatch;
        sProbe[1] = sTieBias;
        sProbe[P4_PROBE_WORDS - 1] |= P4_PROBE_EDGE;
        {
            char rows[4][5];

            for (y = 0; y < 4; y++) {
                for (x = 0; x < 4; x++) {
                    rows[y][x] = px[((3 - y) * 4 + x) * 4] != 0 ? '#' : '.';
                }
                rows[y][4] = '\0';
            }
            fprintf(stderr, "p4gl: edge rule probe, image rows top to bottom: %s %s %s %s\n", rows[0], rows[1], rows[2], rows[3]);
        }
    }
    probe_free(vs, fs, prog, tex, fbo, vao);
    p4gl_glViewport(vp[0], vp[1], vp[2], vp[3]);
    sProbeNs += probe_now() - t0;
    fprintf(stderr, "p4gl: a pixel centre on a quad's edge %s\n", sTieBias ? "falls on the other side than the GS's (vertices move 1/128 pixel up and left)" : "falls as the GS's top-left rule has it");
}

/* The window's framebuffer must store what the renderer writes. A driver that gives the window an sRGB-capable pixel format and encodes writes to
 * it (AMD's WGL, whose ES contexts have no GL_FRAMEBUFFER_SRGB switch to find off) turns the present blit's 8-bit picture, which already holds the
 * game's display values, into sRGB a second time: black 25 reads 88 and the whole scene looks washed out, while pure black and white are untouched
 * (a loading screen looks right). The fix has three layers: the attribute requested with the window (p4gl_api.h), GL_FRAMEBUFFER_SRGB switched off
 * here, and the check below, which clears the window to 25/255 and 128/255 and reads back what it stored (88 and 188 when it still encodes).
 * A window that still encodes after the switch gets the present blit through p4gl_gl_present_decoded, which undoes it. P4PC_WINDOW_SRGB=off skips
 * all of it, P4PC_WINDOW_SRGB=decode forces the decoding blit (tests). */
#define P4GL_FRAMEBUFFER_SRGB 0x8DB9u
static int sWindowSrgb;
static int sWindowSrgbWas, sWindowSrgbFirst[2]; /* what the window did before GL_FRAMEBUFFER_SRGB was switched off: encoded, 25/255 and 128/255 as stored (p4gl_gl_load reports) */
static GLuint sPresentProgram, sPresentVao;
static GLint sPresentLoc[4];

int p4gl_gl_window_srgb(void)
{
    return sWindowSrgb;
}

/* 1 when the context may switch window sRGB writes off: always on desktop OpenGL, with EXT_sRGB_write_control on ES. */
static int srgb_write_control(void)
{
    GLint n = 0, i;

    if (!sIsEs) {
        return 1;
    }
    p4gl_glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (i = 0; i < n; i++) {
        const char *e = (const char *)p4gl_glGetStringi(GL_EXTENSIONS, (GLuint)i);

        if (e != NULL && strcmp(e, "GL_EXT_sRGB_write_control") == 0) {
            return 1;
        }
    }
    return 0;
}

/* The red value the window's framebuffer holds after a clear to value/255, -1 when GL reports an error. */
static int window_stored(int value)
{
    unsigned char px[4] = {0, 0, 0, 0};

    p4gl_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    p4gl_glColorMask(1, 1, 1, 1);
    p4gl_glClearColor((float)value / 255.0f, (float)value / 255.0f, (float)value / 255.0f, 1.0f);
    p4gl_glClear(GL_COLOR_BUFFER_BIT);
    p4gl_glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    p4gl_glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    return p4gl_glGetError() == GL_NO_ERROR ? (int)px[0] : -1;
}

static int stored_near(int got, int want)
{
    return got >= want - 4 && got <= want + 4;
}

/* 1 when the window stores sRGB-encoded writes (25 as 88, 128 as 188). Needs the default framebuffer bound. */
static int window_encodes(int *low, int *high)
{
    *low = window_stored(25);
    *high = window_stored(128);
    return stored_near(*low, 88) && stored_near(*high, 188);
}

static void probe_window_srgb(void)
{
    const char *force = getenv("P4PC_WINDOW_SRGB");
    const uint64_t t0 = probe_now();
    int low = 0, high = 0, control;

    sWindowSrgb = 0;
    sWindowSrgbWas = 0;
    sPresentProgram = sPresentVao = 0; /* a new context holds none of the old context's objects */
    if (force != NULL && strcmp(force, "off") == 0) {
        return;
    }
    if (sProbeHit) { /* the driver's answer is known: only what the probe changed in the context is repeated */
        sWindowSrgbWas = sProbe[2];
        sWindowSrgb = sProbe[3];
        sWindowSrgbFirst[0] = sProbe[4];
        sWindowSrgbFirst[1] = sProbe[5];
        if (sProbe[6]) {
            p4gl_glDisable(P4GL_FRAMEBUFFER_SRGB);
            p4gl_glGetError();
        }
        return;
    }
    p4gl_glGetError();
    sWindowSrgbWas = window_encodes(&sWindowSrgbFirst[0], &sWindowSrgbFirst[1]);
    control = srgb_write_control();
    if (control) {
        p4gl_glDisable(P4GL_FRAMEBUFFER_SRGB);
        p4gl_glGetError();
    }
    sWindowSrgb = window_encodes(&low, &high);
    if (force != NULL && strcmp(force, "decode") == 0) {
        sWindowSrgb = 1;
    }
    p4gl_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    sProbe[2] = sWindowSrgbWas;
    sProbe[3] = sWindowSrgb;
    sProbe[4] = sWindowSrgbFirst[0];
    sProbe[5] = sWindowSrgbFirst[1];
    sProbe[6] = control;
    if (sWindowSrgbFirst[0] >= 0 && sWindowSrgbFirst[1] >= 0 && low >= 0 && high >= 0) {
        sProbe[P4_PROBE_WORDS - 1] |= P4_PROBE_WINDOW;
    }
    sProbeNs += probe_now() - t0;
}

/* Measures whether the PTank bias form (P4GL_PTANK_BIAS_STMT: the GL blend with the source lowered by half a step over a) lands on the GS's integer blend, Cd + ((Cs - Cd) * As >> 7) per layer,
 * on this GPU. The form is exact only if the GPU's blend rounds the sum to nearest with a precision finer than a step (an Adreno 650 does: 99.7 % of a rain frame equal to the exact form, 2 levels at
 * most); a blend that quantises the alpha factor to 8 bits, or truncates, drifts a level or more over the dozens of layers the rain stacks, and where one more layer overlaps the drift shows as
 * vertical columns (public issue 34, an Adreno 619 with the bias form on). Only run where the form would be used (ES, frame buffer fetch, a rounding colour output); on a GPU that fails the
 * Im3D PTank draws take the exact form. The bias form's result after 1 and after 32 layers is compared with the integer model for 9,216 (colour, alpha, destination) triples; it passes with
 * no pixel more than 2 levels off and under 1 % more than 1 level off after 32 layers. P4PC_PTANK_PROBE=0 skips it (the form stays), =fail forces the exact form. */
static void probe_ptank_bias(void)
{
    enum { W = 256, H = 36, LAYERS = 32 };
    const char *force = getenv("P4PC_PTANK_PROBE");
    const uint64_t t0 = probe_now();
    static const int kCs[6] = {0, 40, 100, 160, 220, 255};
    static const int kAs[6] = {2, 3, 4, 6, 8, 16};
    static unsigned char px[W * H * 4];
    static int model[W * H]; /* static: a 36 KB local would make an auto-init build call memset, a host symbol the CRT guard has not reviewed */
    GLuint vs, fs, prog = 0, tex = 0, fbo = 0, vao = 0;
    GLint ok = GL_FALSE, vp[4] = {0, 0, 0, 0}, locPass;
    static int aMax[6];
    static unsigned aWrong[6];
    int done = 0, maxErr = 0, firstMax = 0;
    unsigned over1 = 0, wrong = 0, firstWrong = 0, claimed = 0;
    long signedSum = 0;

    sPtankBiasOk = 1;
    if (!(sIsEs && sRoundBias) || !p4gl_gl_feature("P4PC_PTANK_EXACT") || !p4gl_gl_feature("P4PC_PTANK_BIAS")) {
        if (!sProbeHit) { /* the bias form is not used on this context: nothing to measure (2), and the cache of the other probes stays complete */
            sProbe[7] = 2;
            sProbe[P4_PROBE_WORDS - 1] |= P4_PROBE_PTANK;
        }
        return;
    }
    if (force != NULL && force[0] != '\0') {
        sPtankBiasOk = strcmp(force, "fail") != 0;
        return;
    }
    if (sProbeHit && sProbe[7] != 2) {
        sPtankBiasOk = sProbe[7] == 1;
        return;
    }
    vs = p4gl_gl_compile_shader(GL_VERTEX_SHADER, kRoundVs, "PTank bias probe");
    fs = p4gl_gl_compile_shader(GL_FRAGMENT_SHADER, kPtankProbeFs, "PTank bias probe");
    if (vs == 0 || fs == 0) {
        probe_free(vs, fs, 0, 0, 0, 0);
        return;
    }
    prog = p4gl_glCreateProgram();
    p4gl_glAttachShader(prog, vs);
    p4gl_glAttachShader(prog, fs);
    p4gl_glLinkProgram(prog);
    p4gl_glGetProgramiv(prog, 0x8B82u /* GL_LINK_STATUS */, &ok);
    if (ok != GL_TRUE) {
        probe_free(vs, fs, prog, 0, 0, 0);
        return;
    }
    p4gl_glGetIntegerv(0x0BA2u /* GL_VIEWPORT */, vp);
    p4gl_glGenTextures(1, &tex);
    p4gl_glBindTexture(GL_TEXTURE_2D, tex);
    p4gl_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    p4gl_glGenFramebuffers(1, &fbo);
    p4gl_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    p4gl_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    if (p4gl_glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        void (P4GL_APIENTRY *draw)(GLenum, GLint, GLsizei) = p4gl_glDrawArrays; /* the recording draw: the blend set here must reach the driver */

        done = 1;
        p4gl_glGenVertexArrays(1, &vao);
        p4gl_glBindVertexArray(vao);
        p4gl_glViewport(0, 0, W, H);
        p4gl_glUseProgram(prog);
        locPass = p4gl_glGetUniformLocation(prog, "uPass");
        p4gl_glDisable(0x0BE2u /* GL_BLEND */);
        p4gl_glUniform1i(locPass, 0);
        draw(GL_TRIANGLES, 0, 3);
        p4gl_glEnable(0x0BE2u);
        p4gl_glBlendEquation(0x8006u /* GL_FUNC_ADD */);
        p4gl_glBlendFunc(0x0302u /* GL_SRC_ALPHA */, 0x0303u /* GL_ONE_MINUS_SRC_ALPHA */);
        p4gl_glUniform1i(locPass, 1);
        for (int x = 0; x < W; x++) {
            for (int y = 0; y < H; y++) {
                model[y * W + x] = x;
            }
        }
        for (int layer = 1; layer <= LAYERS; layer++) {
            draw(GL_TRIANGLES, 0, 3);
            for (int y = 0; y < H; y++) {
                for (int x = 0; x < W; x++) {
                    const int cs = kCs[y / 6], w = kAs[y % 6], cd = model[y * W + x];
                    const int v = (cs - cd) * w;

                    model[y * W + x] = cd + (v >= 0 ? v >> 7 : -((-v + 127) >> 7)); /* the GS's arithmetic shift: every layer floors */
                }
            }
            if (layer == 1 || layer == LAYERS) {
                int most = 0;
                unsigned bad = 0, far = 0, seen = 0;

                p4gl_glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
                for (int y = 6; y < H; y++) { /* the source colour 0 (rows 0 to 5) is darker than the bias: those layers round as the plain blend by design */
                    const int al = y % 6;

                    for (int x = 0; x < W; x++) {
                        const int d = (int)px[(y * W + x) * 4] - model[y * W + x];
                        const int a = d < 0 ? -d : d;

                        if (layer == LAYERS) {
                            aMax[al] = a > aMax[al] ? a : aMax[al];
                            aWrong[al] += a != 0;
                        }
                        if (al >= 3) {
                            continue; /* alphas 6, 8 and 16 are reported but not judged: the form is built for the haze's 2 to 4 of 128 */
                        }
                        most = a > most ? a : most;
                        bad += a != 0;
                        far += a > 1;
                        seen++;
                        if (layer == LAYERS) {
                            signedSum += d;
                        }
                    }
                }
                if (layer == 1) {
                    firstMax = most;
                    firstWrong = bad;
                } else {
                    maxErr = most;
                    wrong = bad;
                    over1 = far;
                    claimed = seen;
                }
            }
        }
        p4gl_glDisable(0x0BE2u);
        p4gl_glBlendEquation(0x8006u);
        p4gl_glBlendFunc(1, 0 /* GL_ZERO */);
    }
    probe_free(vs, fs, prog, tex, fbo, vao);
    p4gl_glViewport(vp[0], vp[1], vp[2], vp[3]);
    sProbeNs += probe_now() - t0;
    if (!done) {
        return;
    }
    sPtankBiasOk = maxErr <= 2 && over1 * 100u < claimed;
    sProbe[7] = sPtankBiasOk ? 1 : 0;
    if (!sProbeHit) {
        sProbe[P4_PROBE_WORDS - 1] |= P4_PROBE_PTANK;
    }
    fprintf(stderr, "p4gl: PTank bias probe (alphas 2..4 of 128 judged, %u pixels): after 1 layer %u wrong, max %d; after %d layers %u wrong, %u over 1 level, max %d, mean %+.2f -> %s\n", claimed, firstWrong, firstMax,
            LAYERS, wrong, over1, maxErr, (double)signedSum / (double)claimed, sPtankBiasOk ? "the bias form is used" : "off, the PTank draws take the exact form");
    fprintf(stderr, "p4gl: PTank bias probe by alpha (wrong pixels of %d, max level) after %d layers: 2: %u/%d  3: %u/%d  4: %u/%d  6: %u/%d  8: %u/%d  16: %u/%d\n", W * 5, LAYERS, aWrong[0], aMax[0], aWrong[1], aMax[1],
            aWrong[2], aMax[2], aWrong[3], aMax[3], aWrong[4], aMax[4], aWrong[5], aMax[5]);
}

/* 1 when the PTank bias form is within tolerance of the GS's blend on this context (probe_ptank_bias), or was not measured. */
int p4gl_gl_ptank_bias_ok(void)
{
    return sPtankBiasOk;
}


static const char kPresentVertex[] =
    "const vec2 kCorner[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 1.0), vec2(-1.0, 1.0), vec2(1.0, -1.0), vec2(1.0, 1.0));\n"
    "void main() {\n"
    "    gl_Position = vec4(kCorner[gl_VertexID], 0.0, 1.0);\n"
    "}\n";

/* The present blit of a window that encodes sRGB on write: the frame's texels, filtered as glBlitFramebuffer filters them (nearest, or the
 * bilinear mean of the four texels around the sample point), decoded from sRGB, so that the window's encoding stores them as they are. */
static const char kPresentFragment[] =
    "uniform sampler2D uSrc;\n"
    "uniform vec2 uSrcSize;\n"
    "uniform vec4 uRect;\n"
    "uniform int uLinear;\n"
    "out vec4 o;\n"
    "vec4 texel(ivec2 i) {\n"
    "    return texelFetch(uSrc, clamp(i, ivec2(0), ivec2(uSrcSize) - ivec2(1)), 0);\n"
    "}\n"
    "void main() {\n"
    "    vec2 p = (gl_FragCoord.xy - uRect.xy) / uRect.zw * uSrcSize;\n"
    "    vec4 c;\n"
    "    if (uLinear != 0) {\n"
    "        vec2 s = p - vec2(0.5);\n"
    "        ivec2 i = ivec2(floor(s));\n"
    "        vec2 f = s - floor(s);\n"
    "        c = mix(mix(texel(i), texel(i + ivec2(1, 0)), f.x), mix(texel(i + ivec2(0, 1)), texel(i + ivec2(1, 1)), f.x), f.y);\n"
    "    } else {\n"
    "        c = texel(ivec2(floor(p)));\n"
    "    }\n"
    "    vec3 hi = pow((c.rgb + vec3(0.055)) / 1.055, vec3(2.4));\n"
    "    o = vec4(mix(c.rgb / 12.92, hi, step(vec3(0.04045), c.rgb)), c.a);\n"
    "}\n";

int p4gl_gl_present_decoded(unsigned texture, int fw, int fh, int dx, int dy, int dw, int dh, int linear)
{
    if (!sWindowSrgb || texture == 0 || fw <= 0 || fh <= 0 || dw <= 0 || dh <= 0 || !p4gl_gl_pass_begin()) {
        return 0;
    }
    if (sPresentProgram == 0) {
        const GLuint program = p4gl_gl_build_program(kPresentVertex, kPresentFragment, "present decode");

        if (program == 0) {
            p4gl_gl_pass_end();
            return 0;
        }
        sPresentProgram = program;
        sPresentLoc[0] = p4gl_glGetUniformLocation(program, "uSrc");
        sPresentLoc[1] = p4gl_glGetUniformLocation(program, "uSrcSize");
        sPresentLoc[2] = p4gl_glGetUniformLocation(program, "uRect");
        sPresentLoc[3] = p4gl_glGetUniformLocation(program, "uLinear");
        p4gl_glGenVertexArrays(1, &sPresentVao);
    }
    p4gl_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    p4gl_glViewport(dx, dy, dw, dh);
    p4gl_glUseProgram(sPresentProgram);
    p4gl_glActiveTexture(GL_TEXTURE0);
    p4gl_glBindTexture(GL_TEXTURE_2D, texture);
    p4gl_glUniform1i(sPresentLoc[0], 0);
    p4gl_glUniform2f(sPresentLoc[1], (float)fw, (float)fh);
    p4gl_glUniform4f(sPresentLoc[2], (float)dx, (float)dy, (float)dw, (float)dh);
    p4gl_glUniform1i(sPresentLoc[3], linear != 0);
    p4gl_glBindVertexArray(sPresentVao);
    p4gl_glDrawArrays(GL_TRIANGLES, 0, 6);
    p4gl_gl_pass_end();
    return 1;
}

/* The pixel state the GL leaves to the driver, fixed once per context (before any probe renders): GL_DITHER is ON by default in GL 3.3 and ES 3.0, and
 * the spec lets a driver dither any colour buffer it likes (an RGB565/RGBA4 surface, ANGLE's, the default framebuffer), so one GPU adds a pattern the
 * GS never had; GL_MULTISAMPLE (desktop only: ES 3.0 has no such switch) is off so that a driver control panel's forced MSAA cannot resolve edges of
 * the default framebuffer; GL_PACK_ALIGNMENT is 1 so that a readback of any width is tight (RGBA8 rows are 4-byte aligned either way). */
#define P4GL_DITHER 0x0BD0u
#define P4GL_MULTISAMPLE 0x809Du
#define P4GL_PACK_ALIGNMENT 0x0D05u
static void context_fixed_state(void)
{
    p4gl_glGetError();
    p4gl_glDisable(P4GL_DITHER);
    if (!sIsEs) {
        p4gl_glDisable(P4GL_MULTISAMPLE);
    }
    p4gl_glPixelStorei(P4GL_PACK_ALIGNMENT, 1);
    p4gl_glGetError();
}

int p4gl_gl_load(void)
{
    int missing = 0;

    missing |= p4gl_resolve((void **)&p4gl_glGetString, "glGetString");
    missing |= p4gl_resolve((void **)&p4gl_glGetStringi, "glGetStringi");
    missing |= p4gl_resolve((void **)&p4gl_glGetIntegerv, "glGetIntegerv");
    missing |= p4gl_resolve((void **)&p4gl_glGenTextures, "glGenTextures");
    missing |= p4gl_resolve((void **)&p4gl_glDeleteTextures, "glDeleteTextures");
    missing |= p4gl_resolve((void **)&p4gl_glBindTexture, "glBindTexture");
    missing |= p4gl_resolve((void **)&p4gl_glTexImage2D, "glTexImage2D");
    missing |= p4gl_resolve((void **)&p4gl_glTexSubImage2D, "glTexSubImage2D");
    missing |= p4gl_resolve((void **)&p4gl_glCopyTexSubImage2D, "glCopyTexSubImage2D");
    missing |= p4gl_resolve((void **)&p4gl_glActiveTexture, "glActiveTexture");
    missing |= p4gl_resolve((void **)&p4gl_glTexParameteri, "glTexParameteri");
    missing |= p4gl_resolve((void **)&p4gl_glCompressedTexImage2D, "glCompressedTexImage2D");
    missing |= p4gl_resolve((void **)&p4gl_glPixelStorei, "glPixelStorei");
    missing |= p4gl_resolve((void **)&p4gl_glClearColor, "glClearColor");
    missing |= p4gl_resolve((void **)&p4gl_glClear, "glClear");
    missing |= p4gl_resolve((void **)&p4gl_glFlush, "glFlush");
    missing |= p4gl_resolve((void **)&p4gl_glViewport, "glViewport");
    missing |= p4gl_resolve((void **)&p4gl_glGetError, "glGetError");
    missing |= p4gl_resolve((void **)&p4gl_glEnable, "glEnable");
    missing |= p4gl_resolve((void **)&p4gl_glDisable, "glDisable");
    missing |= p4gl_resolve((void **)&p4gl_glBlendFunc, "glBlendFunc");
    missing |= p4gl_resolve((void **)&p4gl_glGenVertexArrays, "glGenVertexArrays");
    missing |= p4gl_resolve((void **)&p4gl_glBindVertexArray, "glBindVertexArray");
    missing |= p4gl_resolve((void **)&p4gl_glGenBuffers, "glGenBuffers");
    missing |= p4gl_resolve((void **)&p4gl_glBindBuffer, "glBindBuffer");
    missing |= p4gl_resolve((void **)&p4gl_glBufferData, "glBufferData");
    missing |= p4gl_resolve((void **)&p4gl_glBindBufferBase, "glBindBufferBase");
    missing |= p4gl_resolve((void **)&p4gl_glBindBufferRange, "glBindBufferRange");
    missing |= p4gl_resolve((void **)&p4gl_glEnableVertexAttribArray, "glEnableVertexAttribArray");
    missing |= p4gl_resolve((void **)&p4gl_glVertexAttribPointer, "glVertexAttribPointer");
    missing |= p4gl_resolve((void **)&p4gl_glVertexAttribDivisor, "glVertexAttribDivisor");
    missing |= p4gl_resolve((void **)&p4gl_glCreateShader, "glCreateShader");
    missing |= p4gl_resolve((void **)&p4gl_glDeleteShader, "glDeleteShader");
    missing |= p4gl_resolve((void **)&p4gl_glShaderSource, "glShaderSource");
    missing |= p4gl_resolve((void **)&p4gl_glCompileShader, "glCompileShader");
    missing |= p4gl_resolve((void **)&p4gl_glGetShaderiv, "glGetShaderiv");
    missing |= p4gl_resolve((void **)&p4gl_glGetShaderInfoLog, "glGetShaderInfoLog");
    missing |= p4gl_resolve((void **)&p4gl_glCreateProgram, "glCreateProgram");
    missing |= p4gl_resolve((void **)&p4gl_glDeleteProgram, "glDeleteProgram");
    missing |= p4gl_resolve((void **)&p4gl_glAttachShader, "glAttachShader");
    missing |= p4gl_resolve((void **)&p4gl_glLinkProgram, "glLinkProgram");
    missing |= p4gl_resolve((void **)&p4gl_glGetProgramiv, "glGetProgramiv");
    missing |= p4gl_resolve((void **)&p4gl_glUseProgram, "glUseProgram");
    missing |= p4gl_resolve((void **)&p4gl_glGetUniformLocation, "glGetUniformLocation");
    missing |= p4gl_resolve((void **)&p4gl_glUniform2f, "glUniform2f");
    missing |= p4gl_resolve((void **)&p4gl_glUniform1i, "glUniform1i");
    missing |= p4gl_resolve((void **)&p4gl_glUniform1f, "glUniform1f");
    missing |= p4gl_resolve((void **)&p4gl_glDrawArrays, "glDrawArrays");
    missing |= p4gl_resolve((void **)&p4gl_glDrawArraysInstanced, "glDrawArraysInstanced");
    missing |= p4gl_resolve((void **)&p4gl_glDrawElements, "glDrawElements");
    missing |= p4gl_resolve((void **)&p4gl_glGenFramebuffers, "glGenFramebuffers");
    missing |= p4gl_resolve((void **)&p4gl_glBindFramebuffer, "glBindFramebuffer");
    missing |= p4gl_resolve((void **)&p4gl_glFramebufferTexture2D, "glFramebufferTexture2D");
    missing |= p4gl_resolve((void **)&p4gl_glCheckFramebufferStatus, "glCheckFramebufferStatus");
    missing |= p4gl_resolve((void **)&p4gl_glReadPixels, "glReadPixels");
    missing |= p4gl_resolve((void **)&p4gl_glGenRenderbuffers, "glGenRenderbuffers");
    missing |= p4gl_resolve((void **)&p4gl_glDeleteFramebuffers, "glDeleteFramebuffers");
    missing |= p4gl_resolve((void **)&p4gl_glDeleteRenderbuffers, "glDeleteRenderbuffers");
    missing |= p4gl_resolve((void **)&p4gl_glBindRenderbuffer, "glBindRenderbuffer");
    missing |= p4gl_resolve((void **)&p4gl_glRenderbufferStorage, "glRenderbufferStorage");
    missing |= p4gl_resolve((void **)&p4gl_glFramebufferRenderbuffer, "glFramebufferRenderbuffer");
    missing |= p4gl_resolve((void **)&p4gl_glDeleteBuffers, "glDeleteBuffers");
    missing |= p4gl_resolve((void **)&p4gl_glDepthFunc, "glDepthFunc");
    missing |= p4gl_resolve((void **)&p4gl_glStencilFunc, "glStencilFunc");
    missing |= p4gl_resolve((void **)&p4gl_glStencilOp, "glStencilOp");
    missing |= p4gl_resolve((void **)&p4gl_glDepthMask, "glDepthMask");
    missing |= p4gl_resolve((void **)&p4gl_glCullFace, "glCullFace");
    missing |= p4gl_resolve((void **)&p4gl_glBlitFramebuffer, "glBlitFramebuffer");
    missing |= p4gl_resolve((void **)&p4gl_glFrontFace, "glFrontFace");
    missing |= p4gl_resolve((void **)&p4gl_glColorMask, "glColorMask");
    missing |= p4gl_resolve((void **)&p4gl_glBlendEquation, "glBlendEquation");
    missing |= p4gl_resolve((void **)&p4gl_glBlendFuncSeparate, "glBlendFuncSeparate");
    missing |= p4gl_resolve((void **)&p4gl_glBlendColor, "glBlendColor");
    missing |= p4gl_resolve((void **)&p4gl_glUniform3f, "glUniform3f");
    missing |= p4gl_resolve((void **)&p4gl_glUniform3fv, "glUniform3fv");
    missing |= p4gl_resolve((void **)&p4gl_glUniform4f, "glUniform4f");
    missing |= p4gl_resolve((void **)&p4gl_glUniform4fv, "glUniform4fv");
    missing |= p4gl_resolve((void **)&p4gl_glUniformMatrix3fv, "glUniformMatrix3fv");
    missing |= p4gl_resolve((void **)&p4gl_glUniformMatrix4fv, "glUniformMatrix4fv");
    sBinaryFns = p4gl_win_proc("glProgramParameteri") != NULL && p4gl_win_proc("glGetProgramBinary") != NULL && p4gl_win_proc("glProgramBinary") != NULL;
    if (sBinaryFns) {
        p4gl_glProgramParameteri = (void (P4GL_APIENTRY *)(GLuint, GLenum, GLint))p4gl_win_proc("glProgramParameteri");
        p4gl_glGetProgramBinary = (void (P4GL_APIENTRY *)(GLuint, GLsizei, GLsizei *, GLenum *, void *))p4gl_win_proc("glGetProgramBinary");
        p4gl_glProgramBinary = (void (P4GL_APIENTRY *)(GLuint, GLenum, const void *, GLsizei))p4gl_win_proc("glProgramBinary");
    }
    sDeleteVertexArrays = (void (P4GL_APIENTRY *)(GLsizei, const GLuint *))p4gl_win_proc("glDeleteVertexArrays");
    if (!missing) {
        context_probe();
        /* Player runs have no CI policy. A CI context is hardware or the nightly
         * software reference, which accepts only Mesa's llvmpipe renderer family.
         * An unset (or empty) mode means the legacy hardware context, P4PC_CI_HARDWARE_GL=1,
         * which every caller before the explicit modes sets (a land runner checks a tip with
         * its own older tools). It never admits a software renderer: the software reference
         * exists only by naming P4PC_CI_GL_MODE=software-reference, and any other mode is refused. */
        const char *mode = getenv("P4PC_CI_GL_MODE");
        const char *hardware = getenv("P4PC_CI_HARDWARE_GL");
        const char *ciRenderer = getenv("P4PC_CI_GL_RENDERER");
        const int legacyHardware = (mode == NULL || mode[0] == '\0') &&
                                   hardware != NULL && str_is(hardware, "1");
        if (mode != NULL && mode[0] == '\0' && !legacyHardware)
            mode = NULL;
        if (mode == NULL && hardware == NULL && ciRenderer == NULL) {
            /* Ordinary player context. */
        } else if (mode != NULL && str_is(mode, "software-reference") &&
                   (hardware == NULL || !str_is(hardware, "1")) &&
                   (ciRenderer == NULL || ciRenderer[0] == '\0') &&
                   (str_is(sRenderer, "llvmpipe") || str_starts(sRenderer, "llvmpipe ("))) {
            /* Reviewed software reference, not a hardware result. */
        } else if ((legacyHardware || (mode != NULL && str_is(mode, "hardware"))) &&
                   hardware != NULL && str_is(hardware, "1") &&
                   sRenderer[0] != '\0' && !contains_nocase(sRenderer, "llvmpipe") &&
                   !contains_nocase(sRenderer, "softpipe") && !contains_nocase(sRenderer, "swiftshader") &&
                   !contains_nocase(sRenderer, "warp") && !contains_nocase(sRenderer, "software") &&
                   !contains_nocase(sRenderer, "basic render") && !contains_nocase(sRenderer, "gdi generic") &&
                   (ciRenderer == NULL || ciRenderer[0] == '\0' || contains_nocase(sRenderer, ciRenderer))) {
            /* Hardware CI context; optional renderer identity remains enforced. */
        } else {
            fprintf(stderr, "p4gl: CI requires hardware renderer or exact llvmpipe software-reference mode; got '%s' (mode '%s')\n",
                    sRenderer, mode != NULL ? mode : "unset");
            exit(EXIT_FAILURE);
        }
        /* Port-frame goldens are scoped to the renderer which produced them.
         * Do not judge another GPU's colour quantization against that image.
         * Ordinary player runs and unscoped retail gates are unchanged. */
        const char *required = getenv("P4PC_GATE_RENDERER");
        if (required != NULL && required[0] != '\0' && sRenderer[0] == '\0') {
            fprintf(stderr, "p4gl: reference scope requires a valid loaded GL renderer\n");
            return 1;
        }
        if (required != NULL && required[0] != '\0' && !renderer_listed(required, sRenderer)) {
            fprintf(stderr, "p4gl: reference renderer mismatch: requires '%s', got '%s'; skipped\n",
                    required, sRenderer);
            exit(77);
        }
    }
    if (!missing) {
        context_fixed_state();
        probe_cache_begin();
        probe_window_srgb();
        if (sWindowSrgbWas || sWindowSrgb) {
            fprintf(stderr, "p4gl: the window framebuffer encoded sRGB on write (25/255 stored as %d, 128/255 as %d); %s\n", sWindowSrgbFirst[0], sWindowSrgbFirst[1],
                    sWindowSrgb ? "it still does after GL_FRAMEBUFFER_SRGB was switched off, the present blit decodes" :
                                  "GL_FRAMEBUFFER_SRGB is off now (25/255 stored as it is)");
        }
    }
    sDateStencil = sWindowStencil = 0;
    p4gl_date_stencil_tag = 0;
    if (!missing) p4gl_profile_init(sIsEs);
    if (!missing) {
        p4gl_rt_install(); /* the render thread's recorders go under the state cache (p4gl_rt.h); pass-through until it starts */
    }
    if (!missing && (getenv("P4PC_GLSTATS") != NULL || getenv("P4PC_GL_HITCH_TRACE") != NULL || getenv("P4PC_GPU_TRACE") != NULL)) {
        stats_install();
    }
    if (!missing && (getenv("P4PC_GLCACHE") == NULL || getenv("P4PC_GLCACHE")[0] != '0')) {
        cache_install();
        if (p4gl_api_date_stencil_wanted()) { /* on by default but on Android (p4gl_api.h) */
            int bits = 0, alpha = 0;
            sDateStencil = 1;
            sWindowStencil = SDL_GL_GetAttribute(SDL_GL_STENCIL_SIZE, &bits) && bits >= 8 &&
                             SDL_GL_GetAttribute(SDL_GL_ALPHA_SIZE, &alpha) && alpha == 8;
            fprintf(stderr, "p4gl: DATE shadow stencil enabled (window S%d A%d)\n", bits, alpha);
        }
    }
    if (!missing) {
        probe_output_rounding();
        probe_edge_rule();
        probe_ptank_bias();
        probe_cache_end();
    }
    if (!missing && getenv("P4PC_GLERR") != NULL) {
        errcheck_install();
    }
    return missing ? 1 : 0;
}

/* P4PC_GL_SHADERCHECK=1 (tools/p3/tests/gl_shadercheck.sh): every program the renderer can ask for, with this context's GLSL compiler,
 * in every form of the header (the output rounding and edge rule corrections a driver can need, and textureGather where it has it). */
int p4gl_gl_shadercheck(void)
{
    const int tie = sTieBias, rounding = sRoundBias, gather = sTexGather;
    int built = 0, failed = 0;

    for (int g = 0; g <= ((sCaps & P4GL_CAP_GATHER) != 0); g++) {
        for (int form = 0; form < 4; form++) {
            sTexGather = g;
            sTieBias = form & 1;
            sRoundBias = (form >> 1) & 1;
            p4gl_atomic_shadercheck(&built, &failed);
            p4gl_im2d_shadercheck(&built, &failed);
            p4gl_im3d_shadercheck(&built, &failed);
            p4gl_yuv_shadercheck(&built, &failed);
        }
    }
    sTieBias = tie, sRoundBias = rounding, sTexGather = gather;
    fprintf(stderr, "p4gl: shader check: %d programs built, %d refused (%s, %s)\n", built, failed, sIsEs ? "OpenGL ES" : "OpenGL",
            (sCaps & P4GL_CAP_GATHER) != 0 ? "with and without textureGather" : "no textureGather");
    return failed;
}
