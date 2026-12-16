/* The packet build's context (P3_RENDER=packet): no window, no GL. The device opens the frame rasters as the GL context does, render
 * targets are the guest's own sizes, and present needs nothing: RASTERSHOWRASTER (p4rw_camera.c) has already handed the flip's packets
 * to the sink (sink_count.c) through p4pkt_rec_present. Shots cannot exist, so a capture request reports that and writes nothing. */
#include <stdint.h>
#include <stdio.h>

#include "p4gl.h"
#include "p4rw_raster.h"
#include "packet/p4pkt.h"
#ifdef __vita__
#include "gxm/gxm.h"
#endif
#include "p4pc/gmem.h"
#include "p4pc/settings.h"

#define P4_FRAME_W 640
#define P4_FRAME_H 448

int p4gl_context_open(void)
{
    p4gl_frame_rasters_open();
    return 0;
}

void p4gl_context_open_device(void)
{
    p4gl_context_open();
}

void p4gl_context_close(void) {}

void p4gl_context_present(void) {}

int p4gl_context_apply_settings(void)
{
    return 0;
}

void p4gl_context_capture_next(const char *path)
{
#ifdef __vita__
    p3gxm_shot_request(path);
    return;
#endif
    static int said;
    if (!said) fprintf(stderr, "p4pc: no pixels in a packet-only build, shot %s not written\n", path);
    said = 1;
}

int p4gl_context_capture_written(void)
{
#ifdef __vita__
    return p3gxm_shot_written();
#endif
    return 0;
}

void p4gl_context_draw_between(unsigned delay, unsigned count)
{
    (void)delay;
    (void)count;
}

int p4gl_target_size(int *width, int *height)
{
    *width = P4_FRAME_W;
    *height = P4_FRAME_H;
    return 1;
}

/* The fit of screen-space EPL models to a wider screen; the packet build has the 4:3 frame only. */
float p4gl_layout_model_scale(void)
{
    return 1.0f;
}

int p4gl_raster_target_begin(P4RwRaster *r, int *w, int *h)
{
    *w = r->width;
    *h = r->height;
    return 1;
}

void p4gl_camera_target_return(P4RwRaster *left, P4RwRaster *enclosing)
{
    (void)left;
    (void)enclosing;
}

void p4gl_camera_clear(P4RwRaster *fb, uint32_t mode, const float rgba[4])
{
    (void)fb;
    (void)mode;
    (void)rgba;
}

/* The raster's GL side: none. The guest-side slot (p4rw_raster.c) is the whole raster here. */
void p4gl_raster_claimed(P4RwSlot *s)
{
    (void)s;
}

void p4gl_raster_release(const P4RwRaster *r, P4RwSlot *s)
{
    (void)s;
#ifdef __vita__
    p3gxm_movie_released(P4_H2G(r));
#endif
    p4pkt_raster_released(r);
}

int p4gl_raster_upload(P4RwRaster *r, P4RwSlot *s)
{
    (void)s;
    p4pkt_raster_changed(r);
    return 0;
}

void p4gl_frame_mask_apply(void) {}

void p4gl_frame_mask_restore(void) {}

void p4gl_im2d_flush(void) {}

/* movie_upload.c uploads a picture only when this says the flip is drawn. The Vita draws every flip; elsewhere the packet build draws none. */
int p4gl_gl_draw_enabled(void)
{
#ifdef __vita__
    return 1;
#endif
    return 0;
}

int p4gl_raster_set_rgba(P4RwRaster *raster, const uint8_t *rgba, int32_t width, int32_t height)
{
    (void)raster; (void)rgba; (void)width; (void)height;
    return -1;
}

/* The movie picture's planes go to the GXM back half as they are: its sampler converts them (gxm.c p3gxm_movie_picture). */
int p4gl_raster_set_yuv420(P4RwRaster *raster, const uint8_t *const plane[3], const int32_t stride[3], int32_t width, int32_t height)
{
#ifdef __vita__
    return p3gxm_movie_picture(P4_H2G(raster), raster->width, raster->height, plane, stride, width, height);
#endif
    (void)raster; (void)plane; (void)stride; (void)width; (void)height;
    return -1;
}

int p4gl_raster_set_yuv420_scaled(P4RwRaster *raster, const uint8_t *const plane[3], const int32_t stride[3], int32_t srcw, int32_t srch,
                                  int matrix, int full_range)
{
    (void)raster; (void)plane; (void)stride; (void)srcw; (void)srch; (void)matrix; (void)full_range;
    return -1;
}

/* Texture packs are not part of the packet build: no texture-pack command line. */
int p4gl_texpack_cli(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return -1;
}

/* The latency diagnostic's render-thread stage hook (src/platform/diag/p4latency_install.c): the packet build has no render thread,
 * so nothing calls it. */
void (*p4gl_rt_stage_hook)(int stage, uint64_t a, uint64_t b);
