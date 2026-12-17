#ifndef P4GL_YUV_SCALE_H
#define P4GL_YUV_SCALE_H
/* The GPU scaler/converter for Golden's movie picture (p4gl_raster_set_yuv420_scaled in p4gl_yuv.c, and the movie_colour_test --scale oracle). */
#include "p4gl_gl.h"

/* ---- Golden's movie picture: scaled and converted like libswscale's SWS_BILINEAR to RGBA ----------------------------------------------
 * Golden's HD picture (src/platform/golden/golden_movie.c) is drawn into the movie's 640x448 raster. libswscale does that scaling on the CPU
 * (p4_golden_movie_rgba): 14 ms to 25 ms a picture on a Cortex-A55. This pass does it from the same three planes with the same kernels, which were
 * measured from libswscale 7.1.1 by impulse responses rather than assumed:
 *   - luma and the vertical chroma: a triangle of radius max(source/output, 1) source samples, centred on (o + 0.5) * ratio - 0.5, edge samples
 *     repeated, weights normalised;
 *   - horizontal chroma: libswscale scales it to HALF the output width and the converter repeats each sample for two output pixels (the
 *     default for RGB output without SWS_FULL_CHR_H_INT), so the horizontal chroma kernel works on that half-width grid;
 *   - the matrix (BT.601, BT.709 or BT.2020 non-constant) and the stream's range (limited or full) as in sws_setColorspaceDetails, full range out.
 * It is not bit-exact with libswscale (its 14-bit/12-bit fixed point and rounding): measured max difference 3 levels, mean 0.6 (docs/movie_player.md). */
static const char kP4YuvScaleFragment[] =
    "uniform sampler2D uY;\n"
    "uniform sampler2D uU;\n"
    "uniform sampler2D uV;\n"
    "uniform vec4 uSizes;\n"   /* luma width, luma height, chroma width, chroma height */
    "uniform vec4 uRatios;\n"  /* luma source/output x, y; chroma source/(output chroma grid) x, y */
    "uniform vec4 uCoef;\n"    /* Cr to R, Cb to G, Cr to G, Cb to B (for unit-range chroma) */
    "uniform vec3 uRange;\n"   /* luma offset, luma scale, chroma scale */
    "out vec4 oColor;\n"
    "float filtered(sampler2D t, vec2 c, vec2 rad, ivec2 last) {\n"
    "    ivec2 lo = ivec2(floor(c - rad)) + 1;\n"
    "    ivec2 hi = ivec2(ceil(c + rad)) - 1;\n"
    "    float acc = 0.0, sum = 0.0;\n"
    "    for (int j = lo.y; j <= hi.y; ++j) {\n"
    "        float wy = max(0.0, 1.0 - abs(float(j) - c.y) / rad.y);\n"
    "        int jj = clamp(j, 0, last.y);\n"
    "        for (int i = lo.x; i <= hi.x; ++i) {\n"
    "            float w = wy * max(0.0, 1.0 - abs(float(i) - c.x) / rad.x);\n"
    "            acc += w * texelFetch(t, ivec2(clamp(i, 0, last.x), jj), 0).r;\n"
    "            sum += w;\n"
    "        }\n"
    "    }\n"
    "    return acc / sum * 255.0;\n"
    "}\n"
    "void main() {\n"
    "    ivec2 p = ivec2(gl_FragCoord.xy);\n"
    "    vec2 lc = (vec2(p) + 0.5) * uRatios.xy - 0.5;\n"
    "    vec2 cc = vec2((float(p.x >> 1) + 0.5) * uRatios.z, (float(p.y) + 0.5) * uRatios.w) - 0.5;\n"
    "    float y = (filtered(uY, lc, max(uRatios.xy, vec2(1.0)), ivec2(uSizes.xy) - 1) - uRange.x) * uRange.y;\n"
    "    ivec2 clast = ivec2(uSizes.zw) - 1;\n"
    "    vec2 crad = max(uRatios.zw, vec2(1.0));\n"
    "    float cb = (filtered(uU, cc, crad, clast) - 128.0) * uRange.z;\n"
    "    float cr = (filtered(uV, cc, crad, clast) - 128.0) * uRange.z;\n"
    "    vec3 rgb = vec3(y + uCoef.x * cr, y - uCoef.y * cb - uCoef.z * cr, y + uCoef.w * cb);\n"
    "    /* a whole 8-bit step (rounded half up) written a quarter step above it: round to nearest and round toward zero both store that step */\n"
    "    oColor = vec4((floor(clamp(rgb, 0.0, 255.0) + 0.5) + 0.25) * (1.0 / 255.0), 1.0);\n"
    "}\n";


typedef struct {
    GLint sizes, ratios, coef, range;
} P4YuvScaleLocs;

/* After glUseProgram: the sampler units and the uniform locations. */
static inline void p4gl_yuv_scale_locate(GLuint program, P4YuvScaleLocs *l)
{
    p4gl_glUniform1i(p4gl_glGetUniformLocation(program, "uY"), 0);
    p4gl_glUniform1i(p4gl_glGetUniformLocation(program, "uU"), 1);
    p4gl_glUniform1i(p4gl_glGetUniformLocation(program, "uV"), 2);
    l->sizes = p4gl_glGetUniformLocation(program, "uSizes");
    l->ratios = p4gl_glGetUniformLocation(program, "uRatios");
    l->coef = p4gl_glGetUniformLocation(program, "uCoef");
    l->range = p4gl_glGetUniformLocation(program, "uRange");
}

/* srcw x srch luma (the display crop), outw x outh output, matrix 0 BT.601 / 1 BT.709 / 2 BT.2020 non-constant, full_range of the source. */
static inline void p4gl_yuv_scale_apply(const P4YuvScaleLocs *l, int srcw, int srch, int outw, int outh, int matrix, int full_range)
{
    static const float kCoef[3][4] = {{1.402f, 0.344136f, 0.714136f, 1.772f}, {1.5748f, 0.187324f, 0.468124f, 1.8556f}, {1.4746f, 0.164553f, 0.571353f, 1.8814f}};
    const int cw = (srcw + 1) / 2, ch = (srch + 1) / 2;
    const float chromaGrid = (float)((outw + 1) / 2);

    p4gl_glUniform4f(l->sizes, (float)srcw, (float)srch, (float)cw, (float)ch);
    p4gl_glUniform4f(l->ratios, (float)srcw / (float)outw, (float)srch / (float)outh, (float)cw / chromaGrid, (float)ch / (float)outh);
    p4gl_glUniform4f(l->coef, kCoef[matrix][0], kCoef[matrix][1], kCoef[matrix][2], kCoef[matrix][3]);
    if (full_range) {
        p4gl_glUniform3f(l->range, 0.0f, 1.0f, 1.0f);
    } else {
        p4gl_glUniform3f(l->range, 16.0f, 255.0f / 219.0f, 255.0f / 224.0f);
    }
}
#endif
