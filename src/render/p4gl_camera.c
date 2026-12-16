/* The OpenGL side of the RenderWare camera: the viewport and clear of a camera update (p4rw_camera.c keeps the camera
 * itself). */
#include <stdint.h>

#include "p4gl.h"
#include "p4gl_gl.h"

/* RwCameraClearMode bits (rwcore.h:4584-4585). */
#define P4_CAMERA_CLEAR_IMAGE 0x1u
#define P4_CAMERA_CLEAR_Z 0x2u

/* Leaves the camera-texture target `left` and draws into the enclosing update's target, or the main target when it has none. */
void p4gl_camera_target_return(P4RwRaster *left, P4RwRaster *enclosing)
{
    int w = 0;
    int h = 0;

    p4gl_target_override(0, 0, 0, 0);
    p4gl_raster_target_end(left);
    if ((enclosing == NULL || !p4gl_raster_target_begin(enclosing, &w, &h)) &&
        p4gl_target_pixel_size(&w, &h)) {
        p4gl_glViewport(0, 0, w, h);
    }
}

/* Clears the image and/or depth (P4_CAMERA_CLEAR_* in mode) of the camera-texture target fb, or of the main target when fb is NULL. */
void p4gl_camera_clear(P4RwRaster *fb, uint32_t mode, const float rgba[4])
{
    GLbitfield bits = 0;

    if (mode & P4_CAMERA_CLEAR_IMAGE) {
        bits |= GL_COLOR_BUFFER_BIT;
    }
    if (mode & P4_CAMERA_CLEAR_Z) {
        bits |= GL_DEPTH_BUFFER_BIT;
    }
    if (fb != NULL) {
        p4gl_raster_target_clear(fb, bits, rgba);   /* a camera-texture camera clears its own target */
        return;
    }
    p4gl_im2d_flush();
    if (bits & GL_COLOR_BUFFER_BIT) {
        p4gl_glClearColor(rgba[0], rgba[1], rgba[2], rgba[3]);
    }
    p4gl_glClear(bits);
}
