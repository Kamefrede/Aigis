/* p4gl_yuv: the movie picture's colour conversion on the GPU, exactly.
 *
 * The game draws the movie from a texture holding the picture as RGBA8. The CPU converter (src/movie/mpeg2_dec.c,
 * p4mpeg2_frame_to_rgba_ipu: libswscale with the IPU's matrix and rounding) costs a conversion, a copy and an upload of a megabyte per
 * frame. Here the picture's three planes go to the GPU (a third of the bytes) and a fragment shader turns them into the raster's texture.
 *
 * The integer shader reproduces the pinned converter exactly; movie_colour_test checks all 2^24 triples.
 * Chroma is replicated 4:2:0. Unqualified native CPU backends retain CPU conversion.
 *
 * The pass runs in the middle of a frame, between draws that set their state only when the game's render state changes: p4gl_gl_pass_begin
 * and p4gl_gl_pass_end (p4gl_gl.c) save and restore what it touches. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4gl.h"
#include "p4gl_gl.h"
#include "p4gl_profile.h"
#include "p4gl_readback.h"
#include "p4gl_yuv_shader.h"
#include "p4gl_yuv_scale.h"
#include "p4gl_startfail.h"

#ifndef GL_R8
#define GL_R8 0x8229
#endif
#ifndef GL_RED
#define GL_RED 0x1903
#endif

#define MAX_PICTURE_SIZE 4096

static int sFailed;                 /* a setup step failed: the CPU converts */
static GLuint sProgram, sVao, sFbo; /* the pass, built at the first picture */
static GLuint sPlane[3];            /* Y, Cb, Cr as R8 textures of the picture's size */
static int32_t sPlaneW, sPlaneH;
static int sFboChecked;

static const char kVertex[] =
    "const vec2 kCorner[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 1.0), vec2(-1.0, 1.0), vec2(1.0, -1.0), vec2(1.0, 1.0));\n"
    "void main() {\n"
    "    gl_Position = vec4(kCorner[gl_VertexID], 0.0, 1.0);\n"
    "}\n";

static void nearest(void)
{
    p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    p4gl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}


/* Inside a pass: the program, the empty vertex array, the framebuffer. The two triangles cover the viewport exactly: one big triangle
 * would reach outside it, and rasterisers that do not clip to the viewport (llvmpipe) would write the texture's padding. */
static int passSetup(void)
{
    if (sProgram != 0) {
        return 1;
    }
    sProgram = p4gl_gl_build_program(kVertex, kP4YuvIntegerFragment, "movie colour");
    if (sProgram == 0) {
        p4gl_core_program_failed("movie colour");
        return 0;
    }
    p4gl_glUseProgram(sProgram);
    p4gl_glUniform1i(p4gl_glGetUniformLocation(sProgram, "uY"), 0);
    p4gl_glUniform1i(p4gl_glGetUniformLocation(sProgram, "uU"), 1);
    p4gl_glUniform1i(p4gl_glGetUniformLocation(sProgram, "uV"), 2);
    p4gl_glGenVertexArrays(1, &sVao);
    p4gl_glGenFramebuffers(1, &sFbo);
    return 1;
}

static void planeTexture(int i, int32_t w, int32_t h, int32_t stride, const uint8_t *data, int create)
{
    p4gl_glActiveTexture(GL_TEXTURE0 + (unsigned)i);
    if (sPlane[i] == 0) {
        p4gl_glGenTextures(1, &sPlane[i]);
        create = 1;
    }
    p4gl_glBindTexture(GL_TEXTURE_2D, sPlane[i]);
    if (create) {
        nearest();
        p4gl_glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, NULL);
    }
    p4gl_glPixelStorei(GL_UNPACK_ROW_LENGTH, stride);
    p4gl_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RED, GL_UNSIGNED_BYTE, data);
    p4gl_glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

int p4gl_raster_set_yuv420(P4RwRaster *r, const uint8_t *const plane[3], const int32_t stride[3], int32_t w, int32_t h)
{
    const int32_t cw = (w + 1) / 2;
    const int32_t ch = (h + 1) / 2;
    GLuint dst;
    int resized;

    if (!P4GL_YUV_INTEGER_SUPPORTED) return -1;
    if (sFailed || r == NULL || plane == NULL || w != r->width || h != r->height || w <= 0 || h <= 0 || w > MAX_PICTURE_SIZE || h > MAX_PICTURE_SIZE) {
        return -1;
    }
    dst = p4gl_raster_image_texture(r);
    if (dst == 0 || !p4gl_gl_pass_begin()) {
        return -1;
    }
    if (p4gl_profile_pass != NULL) p4gl_profile_pass(P4GL_PROFILE_MOVIE);
    if (!passSetup()) {
        sFailed = 1;
        p4gl_gl_pass_end();
        return -1;
    }
    p4gl_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    resized = sPlaneW != w || sPlaneH != h;
    planeTexture(0, w, h, stride[0], plane[0], resized);
    planeTexture(1, cw, ch, stride[1], plane[1], resized);
    planeTexture(2, cw, ch, stride[2], plane[2], resized);
    sPlaneW = w;
    sPlaneH = h;

    p4gl_glBindFramebuffer(GL_FRAMEBUFFER, sFbo);
    p4gl_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst, 0);
    if (!sFboChecked) {
        sFboChecked = 1;
        if (p4gl_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            fprintf(stderr, "p4gl: movie colour framebuffer incomplete\n");
            sFailed = 1;
        }
    }
    if (!sFailed) {
        p4gl_glViewport(0, 0, w, h);
        p4gl_glUseProgram(sProgram);
        p4gl_glBindVertexArray(sVao);
        p4gl_glDrawArrays(GL_TRIANGLES, 0, 6);
    }
    p4gl_glBindFramebuffer(GL_FRAMEBUFFER, p4gl_readback_framebuffer());
    p4gl_gl_pass_end();
    return sFailed ? -1 : 0;
}

static int sScaleFailed;
static GLuint sScaleProgram;
static P4YuvScaleLocs sScaleLocs;

int p4gl_raster_set_yuv420_scaled(P4RwRaster *r, const uint8_t *const plane[3], const int32_t stride[3], int32_t srcw, int32_t srch, int matrix, int full_range)
{
    const int32_t cw = (srcw + 1) / 2;
    const int32_t ch = (srch + 1) / 2;
    const int32_t outw = r != NULL ? r->width : 0;
    const int32_t outh = r != NULL ? r->height : 0;
    GLuint dst;
    int resized;

    if (sScaleFailed || r == NULL || plane == NULL || srcw <= 0 || srch <= 0 || srcw > MAX_PICTURE_SIZE || srch > MAX_PICTURE_SIZE || outw <= 0 || outh <= 0 ||
        matrix < 0 || matrix > 2) {
        return -1;
    }
    /* the kernels grow with the reduction: a source more than 8 times the raster is left to libswscale */
    if (srcw > 8 * outw || srch > 8 * outh) {
        return -1;
    }
    dst = p4gl_raster_image_texture(r);
    if (dst == 0 || !p4gl_gl_pass_begin()) {
        return -1;
    }
    if (p4gl_profile_pass != NULL) p4gl_profile_pass(P4GL_PROFILE_MOVIE);
    if (sScaleProgram == 0) {
        sScaleProgram = p4gl_gl_build_program(kVertex, kP4YuvScaleFragment, "movie scale");
        if (sScaleProgram == 0) {
            sScaleFailed = 1;
            p4gl_gl_pass_end();
            return -1;
        }
        p4gl_glUseProgram(sScaleProgram);
        p4gl_yuv_scale_locate(sScaleProgram, &sScaleLocs);
        if (sVao == 0) p4gl_glGenVertexArrays(1, &sVao);
        if (sFbo == 0) p4gl_glGenFramebuffers(1, &sFbo);
    }
    p4gl_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    resized = sPlaneW != srcw || sPlaneH != srch;
    planeTexture(0, srcw, srch, stride[0], plane[0], resized);
    planeTexture(1, cw, ch, stride[1], plane[1], resized);
    planeTexture(2, cw, ch, stride[2], plane[2], resized);
    sPlaneW = srcw;
    sPlaneH = srch;

    p4gl_glBindFramebuffer(GL_FRAMEBUFFER, sFbo);
    p4gl_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst, 0);
    if (!sFboChecked) {
        sFboChecked = 1;
        if (p4gl_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            sFailed = 1;
            sScaleFailed = 1;
        }
    }
    if (!sScaleFailed) {
        p4gl_glViewport(0, 0, outw, outh);
        p4gl_glUseProgram(sScaleProgram);
        p4gl_yuv_scale_apply(&sScaleLocs, srcw, srch, outw, outh, matrix, full_range);
        p4gl_glBindVertexArray(sVao);
        p4gl_glDrawArrays(GL_TRIANGLES, 0, 6);
    }
    p4gl_glBindFramebuffer(GL_FRAMEBUFFER, p4gl_readback_framebuffer());
    p4gl_gl_pass_end();
    return sScaleFailed ? -1 : 0;
}

/* P4PC_GL_SHADERCHECK (p4gl_gl.c): the movie's two programs. */
void p4gl_yuv_shadercheck(int *built, int *failed)
{
    const char *const fragments[] = {kP4YuvIntegerFragment, kP4YuvScaleFragment};

    for (int i = 0; i < 2; i++) {
        const GLuint program = p4gl_gl_build_program(kVertex, fragments[i], "movie check");

        if (program != 0) {
            (*built)++;
            p4gl_glDeleteProgram(program);
        } else {
            (*failed)++;
        }
    }
}
