/* RenderWare camera handlers (stdFunc slots 1, 10, 21) and the camera matrices. No GL here: the renderer's target
 * calls (p4gl_raster_target_*, p4gl_camera_target_return, p4gl_camera_clear) do the drawing side. RASTERSHOWRASTER (stdFunc 20)
 * runs the per-flip hooks and presents through p4gl_context_present.
 * Updates nest: camera textures keep their guest dimensions while physical storage and
 * viewports follow rendering density, then the enclosing camera and target are restored. */
#include "p4pc/dt.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

#include "p4gl.h"
#include "packet/p4pkt.h"
void p4pkt_rec_camera_begin(void);
void p4pkt_rec_present(void);
#include "p4pc/platform.h"
#include "p4pc/capture_state.h"
#include "p4pc/battle_live.h"
#include "../platform/config/p4cfg.h"
#include "p4pc/p3_widescreen.h"
#if defined(P4_MOD_GAME_BINDINGS) && defined(P4_MOD_LUAU)
#include "p4pc/mod_services.h"
#endif

/* RwCameraClearMode bits (rwcore.h:4584-4585). */
#define P4_CAMERA_CLEAR_IMAGE 0x1u
#define P4_CAMERA_CLEAR_Z 0x2u

/* RwCamera fields (retail layout; decomp rwcore.h). */
#define P4_CAMERA_PROJECTION 20   /* RwObjectHasFrame (including sync callback) is 20 bytes */
#define P4_PROJECTION_PARALLEL 2u    /* RwCameraProjection rwPARALLEL; rwPERSPECTIVE is 1 */
#define P4_CAMERA_VIEWWINDOW 104   /* RwCamera.viewWindow (RwV2d) */
#define P4_CAMERA_VIEWOFFSET 120   /* RwCamera.viewOffset (RwV2d), after recipViewWindow at 112 */
#define P4_CAMERA_NEAR 128         /* RwCamera.nearPlane */
#define P4_CAMERA_FAR 132          /* RwCamera.farPlane */
#define P4_CAMERA_FOGPLANE 136     /* RwCamera.fogPlane */

/* Mirror of RwRGBA: four bytes, r g b a. */
typedef struct P4RwRGBA {
    uint8_t red;
    uint8_t green;
    uint8_t blue;
    uint8_t alpha;
} P4RwRGBA;

/* Camera between BEGIN and END; NULL outside an update. */
static const void *sCurrentCamera;
/* The camera-texture raster the open update renders into (RwCamera.frameBuffer of the field's shadow camera); NULL for the main target. */
static P4RwRaster *sTextureTarget;
#define P4_CAMERA_STACK 8
static struct {
    const void *camera;
    P4RwRaster *target;
} sStack[P4_CAMERA_STACK];
static int sDepth;
#define P4_CAMERA_FRAMEBUFFER 96   /* RwCamera.frameBuffer */
#define P4_RASTER_TYPE_MASK 0x0Fu
#define P4_RASTER_TYPE_CAMERATEXTURE 5

static float sAspectWidth = 1.0f;
static uint32_t sAspectNativeWidth = 640;
static struct {
    void *camera;
    float viewX, recipX;
    int changed;
} sAspectStack[P4_CAMERA_STACK];
static unsigned sAspectDepth;

void p4gl_aspect_set(float relativeWidth)
{
    sAspectWidth = relativeWidth;
    const uint32_t width = (uint32_t)(640.0f * relativeWidth + 0.5f);
    sAspectNativeWidth = width ? width : 1u;
}

float p4gl_aspect_width(void)
{
    return sAspectWidth;
}

uint32_t p4gl_aspect_native_width(void)
{
    return sAspectNativeWidth;
}

/* P4PC_SCENE_FOV_LOG=1: one stderr line per change of an event camera's FOV (the widescreen scene-FOV gate reads them). */
static __attribute__((noinline)) void scene_fov_log(float fov, float out, float aspect)
{
    static int enabled = -1;
    static float lastIn, lastOut;
    const char *value;

    if (enabled < 0) {
        value = getenv("P4PC_SCENE_FOV_LOG");
        enabled = value != NULL && *value != '\0' && *value != '0';
    }
    if (!enabled || (fov == lastIn && out == lastOut)) return;
    lastIn = fov;
    lastOut = out;
    fprintf(stderr, "p4gl: event camera fov %.4f -> %.4f (aspect %.4f)\n", fov, out, aspect);
}

/* The retail float libm cores that include/p4pc/libc_rename.h binds tanf and atanf to: a camera value the game reads must not
 * come from the host's libm (tools/crt_guard.py). */
extern float func_0052e930(float x); /* tanf */
extern float func_0052e408(float x); /* atanf */

static float scene_fov(float fov);

/* The event camera's field of view (degrees) for the wide picture. Event scenes were staged for a 4:3 frame: the game parks
 * characters just outside it, and a wider camera shows them walking in place. PCSX2's widescreen patch (SLUS-21782
 * "zoom fix", 0x0026c620..0x0026c658) divides the FOV that MT_Scene_UpdateCameraResource (0x0026c310) passes to
 * K_View_SetFov by 1.2578125 (0x3fa10000) at 16:9, where the camera is Hor+ (aspect 16/9): the sides show 1.02..1.05 times the 4:3
 * width, the top and bottom are cropped. The same width is kept at every other aspect A: the vertical half-extent (tan of half
 * the FOV) is scaled by (16/9)/A, so 16:10 crops less and 21:9 / 32:9 more; a scene is never made wider than its own FOV
 * (aspects below about 1.39 are plain Hor+), nor changed at 4:3. Field and battle cameras do not come through here.
 * video.cutscene_fov = wide leaves event cameras as every other camera. */
float p4gl_scene_fov(float fov)
{
    const float out = scene_fov(fov);

    scene_fov_log(fov, out, sAspectWidth * (4.0f / 3.0f));
    return out;
}

static float scene_fov(float fov)
{
    const float divisor = 1.2578125f;
    const float aspect = sAspectWidth * (4.0f / 3.0f);
    const float patchAspect = 16.0f / 9.0f;
    float half, extent, patched;

    if (sAspectWidth <= 1.0f || fov <= 0.0f || fov >= 170.0f || !p4cfg_video()->cutsceneFov) return fov;
    half = fov * (3.14159265358979f / 360.0f);
    if (fabsf(aspect - patchAspect) < 1.0e-3f) return fov / divisor;
    extent = func_0052e930(half);
    patched = func_0052e930(half / divisor) * (patchAspect / aspect);
    if (patched >= extent) return fov;
    return func_0052e408(patched) * (360.0f / 3.14159265358979f);
}

static void camera_dirty(void *camera)
{
    uint32_t frame;
    extern void *func_004cb270(void *);

    memcpy(&frame, (uint8_t *)camera + 4, sizeof frame);
    if (frame != 0) {
        func_004cb270(P4_G2H(frame));
    }
}

/* Run before RenderWare synchronises the frame, not at the device BEGIN slot:
 * that slot is too late to rebuild the CPU frustum. Preserve the retail window
 * outside Begin/End, so camera setup and repeated FOV queries never accumulate
 * the aspect multiplier. The view matrix, clip planes, corners and bounding box
 * are all built by the unchanged RW synchronisation from this wider window. */
void p4gl_aspect_camera_begin(void *camera)
{
    uint32_t frameBuffer, projection;
    P4RwRaster *raster;
    float x;

#if defined(P4_MOD_GAME_BINDINGS) && defined(P4_MOD_LUAU)
    /* A mod camera lease replaces the view first; the Hor+ window below then
     * widens the leased view like any other. Restored in reverse at END. */
    if (p4_mod_camera_override) p4_mod_camera_view(camera, 1);
#endif
    /* The 16:9 layout of Persona 3 (docs/p3/WIDESCREEN.md): the game builds a 16:9 view window itself (gAspectRatio, K_View_SetFov), the camera is not widened again */
    if (sAspectWidth == 1.0f || p3ws_active()) return;
    if (sAspectDepth == P4_CAMERA_STACK) {
        fprintf(stderr, "p4gl: widescreen camera nesting exceeds device stack\n");
        abort();
    }
    sAspectStack[sAspectDepth].camera = camera;
    sAspectStack[sAspectDepth].changed = 0;
    memcpy(&frameBuffer, (uint8_t *)camera + P4_CAMERA_FRAMEBUFFER, sizeof frameBuffer);
    memcpy(&projection, (uint8_t *)camera + P4_CAMERA_PROJECTION, sizeof projection);
    raster = P4_G2H(frameBuffer);
    if (projection == 1 && (raster == NULL || (raster->cType & 7u) != P4_RASTER_TYPE_CAMERATEXTURE)) {
        memcpy(&sAspectStack[sAspectDepth].viewX, (uint8_t *)camera + 104, sizeof(float));
        memcpy(&sAspectStack[sAspectDepth].recipX, (uint8_t *)camera + 112, sizeof(float));
        x = sAspectStack[sAspectDepth].viewX * sAspectWidth;
        memcpy((uint8_t *)camera + 104, &x, sizeof x);
        x = 1.0f / x;
        memcpy((uint8_t *)camera + 112, &x, sizeof x);
        sAspectStack[sAspectDepth].changed = 1;
        camera_dirty(camera);
    }
    sAspectDepth++;
}

void p4gl_aspect_camera_end(void *camera)
{
    if (sAspectWidth != 1.0f && !p3ws_active()) {
        if (sAspectDepth == 0 || sAspectStack[sAspectDepth - 1].camera != camera) {
            fprintf(stderr, "p4gl: unbalanced widescreen camera update\n");
            abort();
        }
        sAspectDepth--;
        if (sAspectStack[sAspectDepth].changed) {
            memcpy((uint8_t *)camera + 104, &sAspectStack[sAspectDepth].viewX, sizeof(float));
            memcpy((uint8_t *)camera + 112, &sAspectStack[sAspectDepth].recipX, sizeof(float));
            camera_dirty(camera);
        }
    }
#if defined(P4_MOD_GAME_BINDINGS) && defined(P4_MOD_LUAU)
    if (p4_mod_camera_override) p4_mod_camera_view(camera, 0);
#endif
}

/* The camera whose update is open (src/render/p4gl_atomic.c reads its view matrix). */
const void *p4gl_camera_current(void)
{
    return sCurrentCamera;
}

/* RwMatrix element at (row, col): row 0 right, 1 up, 2 at, 3 pos; column c at byte 4c. A NULL
 * matrix is the identity. */
static float camera_f32(const void *camera, size_t off)
{
    float value;

    memcpy(&value, (const uint8_t *)camera + off, sizeof value);
    return value;
}

/* The view window and view offset an open camera update projects with. RenderWare builds the camera's view matrix from them when the update begins; a
 * RwCameraSetViewWindow / RwCameraSetViewOffset from inside the update only marks the frame dirty, and the matrix is rebuilt at the next update. The game
 * does exactly that around its 3D Persona model (y_fclModel.c fclModelBeginDraw sets FOV 40 and the model's view offset, fclModelRestoreDrawState puts the
 * FOV back and never the offset): in the retail frame of the Compendium's description page the model is drawn with the camera's own 55 degrees, 1.43 times
 * smaller than the 40 the callback sets, and with the offset set by the update before. Reading the fields at draw time instead gave 40 degrees at once.
 * A camera outside an update (the viewer, a mod lease) reads its fields live. */
static struct {
    const void *camera;
    float view[2];
    float offset[2];
} sUpdateView[P4_CAMERA_STACK];

static void camera_update_view(const void *camera, float view[2], float offset[2])
{
    for (unsigned i = (unsigned)sDepth; i != 0; ) {
        --i;
        if (sUpdateView[i].camera == camera) {
            view[0] = sUpdateView[i].view[0];
            view[1] = sUpdateView[i].view[1];
            offset[0] = sUpdateView[i].offset[0];
            offset[1] = sUpdateView[i].offset[1];
            return;
        }
    }
    view[0] = camera_f32(camera, P4_CAMERA_VIEWWINDOW);
    view[1] = camera_f32(camera, P4_CAMERA_VIEWWINDOW + 4);
    offset[0] = camera_f32(camera, P4_CAMERA_VIEWOFFSET);
    offset[1] = camera_f32(camera, P4_CAMERA_VIEWOFFSET + 4);
}

/* RwCamera.projectionType: rwPERSPECTIVE (1) or rwPARALLEL (2). */
static uint32_t camera_projection(const void *camera)
{
    uint32_t projection;

    memcpy(&projection, (const uint8_t *)camera + P4_CAMERA_PROJECTION, sizeof projection);
    return projection;
}

/* PSC's 2D panel matrix normalises pixel aspect from viewWindow.y/x.
 * The live camera must stay Hor+ for projection and culling, but this layout
 * calculation needs the retail X or it squashes card heights by the width. */
float p4gl_camera_retail_view_x(const void *camera)
{
    for (unsigned i = sAspectDepth; i != 0; ) {
        --i;
        if (sAspectStack[i].camera == camera && sAspectStack[i].changed)
            return sAspectStack[i].viewX;
    }
    return camera_f32(camera, P4_CAMERA_VIEWWINDOW);
}

/* The factor p4gl_aspect_camera_begin applies to the view window of this camera inside its update: the aspect multiplier for the main perspective camera, 1 for a
 * parallel camera or a camera texture. Game code that sizes something from the view window OUTSIDE an update (the field rain's columns) reads the retail window,
 * because the update's end restores it; this is the factor to the window the same camera is drawn with. */
float p4gl_camera_wide_scale(const void *camera)
{
    uint32_t frameBuffer;
    const P4RwRaster *raster;

    if (camera == NULL || camera_projection(camera) != 1u || p3ws_active()) return 1.0f;
    memcpy(&frameBuffer, (const uint8_t *)camera + P4_CAMERA_FRAMEBUFFER, sizeof frameBuffer);
    raster = P4_G2H(frameBuffer);
    if (raster != NULL && (raster->cType & 7u) == P4_RASTER_TYPE_CAMERATEXTURE) return 1.0f;
    return sAspectWidth;
}

/* RwCamera.object.parent: the camera's RwFrame; RwFrame.ltm (RwMatrix) sits at +80. */
#define P4_CAMERA_FRAME 4
#define P4_FRAME_LTM_OFFSET 80

/* The rows (right, up, at, pos) of an RwMatrix; a NULL one is the identity. */
static void rw_mat_rows(const void *m, float rows[4][3])
{
    static const float identity[4][3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
    int r;

    if (m == NULL) {
        memcpy(rows, identity, sizeof identity);
        return;
    }
    for (r = 0; r < 4; r++) {
        memcpy(rows[r], (const uint8_t *)m + r * 16, sizeof rows[r]);
    }
}

/* Column-vector object-to-camera matrix m[row][col] (x right, y up, z along the view) from the
 * row-vector object frame LTM and the camera's own frame LTM (a NULL camera frame is the
 * identity): a world point is p * L.B + L.pos, and a camera coordinate is that point minus the
 * camera position dotted with the camera's right, up and at. The camera's viewMatrix field is not
 * used: RenderWare's RwCameraBeginUpdate stores in it the view matrix already scaled by the view
 * window and mapped to the unit square (right.x = -0.5 / viewWindow.x, at.x = 0.5, ...). */
static void object_to_camera(const void *ltm, const void *camera, float m[4][4])
{
    const void *frame;
    uint32_t frameAddr;
    const void *cam = NULL;
    float object[4][3];
    float eye[4][3];
    float dx;
    float dy;
    float dz;
    int i;
    int j;

    memcpy(&frameAddr, (const uint8_t *)camera + P4_CAMERA_FRAME, sizeof frameAddr);
    frame = P4_G2H(frameAddr);
    if (frame != NULL) {
        cam = (const uint8_t *)frame + P4_FRAME_LTM_OFFSET;
    }
    rw_mat_rows(ltm, object);
    rw_mat_rows(cam, eye);
    dx = object[3][0] - eye[3][0];
    dy = object[3][1] - eye[3][1];
    dz = object[3][2] - eye[3][2];
    for (j = 0; j < 3; j++) {
        const float x = eye[j][0];
        const float y = eye[j][1];
        const float z = eye[j][2];

        for (i = 0; i < 3; i++) {
            m[j][i] = object[i][0] * x + object[i][1] * y + object[i][2] * z;
        }
        m[j][3] = dx * x + dy * y + dz * z;
    }
    m[3][0] = 0.0f;
    m[3][1] = 0.0f;
    m[3][2] = 0.0f;
    m[3][3] = 1.0f;
}

/* A camera the projection cannot divide by. Only the first is logged: the 4/8 school event draws ~45 a flip through a 0 x 0 view window, and on
 * the Vita each stderr line is an unbuffered write to orpheus.log on ux0 that held the game thread ~6 ms (the flips of that stretch took 300 ms). */
static int camera_degenerate(float vwX, float vwY, float nearPlane, float farPlane)
{
    static int logged;

    if (vwX > 0.0f && vwY > 0.0f && nearPlane > 0.0f && farPlane > nearPlane) {
        return 0;
    }
    if (!logged) {
        logged = 1;
        fprintf(stderr, "p4gl_camera: degenerate camera (view window %g x %g, near %g, far %g); later ones are not logged\n", (double)vwX, (double)vwY,
                (double)nearPlane, (double)farPlane);
    }
    return 1;
}

/* Object-to-camera matrix m (for normals and lighting) and the column-major clip matrix
 * mvpCol = P * M, with P the RenderWare perspective from viewWindow and the near/far planes
 * (camera +z is the view direction; GL clip depth). RenderWare maps a camera-space point to the
 * screen as x = 0.5 - 0.5 * cx / (viewWindow.x * cz) and y = 0.5 - 0.5 * cy / (viewWindow.y * cz) in
 * the unit square with y down (RwCameraBeginUpdate, bacamera.c), so camera +x is the screen's LEFT:
 * the clip x here is -cx / viewWindow.x and the image is the mirror of a right-handed one. A NULL ltm
 * is the identity. Returns 0 for a degenerate camera. */
int p4gl_camera_object_matrix(const void *ltm, const void *camera, float m[4][4], float mvpCol[16])
{
    float view[2];
    float offset[2];
    float vwX;
    float vwY;
    float nearPlane = camera_f32(camera, P4_CAMERA_NEAR);
    float farPlane = camera_f32(camera, P4_CAMERA_FAR);
    float mvp[4][4];
    float a;
    float b;
    float bigA;
    float bigB;
    float fit;
    int r;
    int c;

    camera_update_view(camera, view, offset);
    vwX = view[0];
    vwY = view[1];
    if (camera_degenerate(vwX, vwY, nearPlane, farPlane)) {
        return 0;
    }

    object_to_camera(ltm, camera, m);

    a = -1.0f / vwX;
    b = 1.0f / vwY;
    fit = p4gl_layout_model_scale();
    if (fit != 1.0f) {
        a *= fit;
        b *= fit;
    }
    if (camera_projection(camera) == P4_PROJECTION_PARALLEL) {
        /* A parallel camera (the field's shadow camera: k_shadow.c FldShadow_CreateCaster, RwCameraSetProjectionType(camera, 2)) does not divide
         * by depth: x and y are the camera-space coordinates over the view window, w stays 1 and depth is linear from the near to the far plane.
         * Through the perspective rows below, the camera half a far plane from the player shrank the whole 128x128 shadow map to one texel. */
        const float depthScale = 2.0f / (farPlane - nearPlane);
        const float depthShift = -(farPlane + nearPlane) / (farPlane - nearPlane);

        for (c = 0; c < 4; c++) {
            mvp[0][c] = a * m[0][c];
            mvp[1][c] = b * m[1][c];
            mvp[2][c] = depthScale * m[2][c] + depthShift * m[3][c];
            mvp[3][c] = m[3][c];
        }
    } else {
        bigA = (farPlane + nearPlane) / (farPlane - nearPlane);
        bigB = -2.0f * farPlane * nearPlane / (farPlane - nearPlane);
        for (c = 0; c < 4; c++) {
            mvp[0][c] = a * m[0][c];
            mvp[1][c] = b * m[1][c];
            mvp[2][c] = bigA * m[2][c] + bigB * m[3][c];
            mvp[3][c] = m[2][c];
        }
        /* RwCamera.viewOffset moves the apex of the view volume sideways while the view window keeps its edges (bacamera.c, the "offset eye" matrix of
         * RwCameraBeginUpdate): the eye is shifted by the offset at depth 1, so the clip coordinates gain (offset / viewWindow) * (z - 1) in x and in y
         * (from the view matrix RwCameraBeginUpdate builds: at.x = 0.5 + 0.5 * offX / viewWindow.x, at.y = 0.5 - 0.5 * offY / viewWindow.y). The
         * Compendium and fusion pages stand their 3D Persona model right of the text box with it (y_fclModel.c, the model table's 200, -30 of 640x448). */
        if (offset[0] != 0.0f || offset[1] != 0.0f) {
            const float kx = fit * offset[0] / vwX;
            const float ky = fit * offset[1] / vwY;

            for (c = 0; c < 4; c++) {
                mvp[0][c] += kx * (m[2][c] - m[3][c]);
                mvp[1][c] += ky * (m[2][c] - m[3][c]);
            }
        }
    }
    {
        int width = 0;
        int height = 0;

        /* GS pixel centres are at integer coordinates, GL's at +0.5: the same coordinates land half a pixel
         * further right and down here. */
        if (p4gl_target_size(&width, &height)) {
            /* Kept at every internal resolution, as is Im2D's: the picture at N x is the 1x picture's geometry on a finer grid, not a shifted one (a polygon
             * lands half a pixel, of the logical size, right and down of where its coordinates say; docs/platform/video_presentation.md "Rendering resolution"). */
            for (c = 0; c < 4; c++) {
                mvp[0][c] += mvp[3][c] / (float)width;
                mvp[1][c] -= mvp[3][c] / (float)height;
            }
        }
    }
    for (c = 0; c < 4; c++) {
        for (r = 0; r < 4; r++) {
            mvpCol[c * 4 + r] = mvp[r][c];
        }
    }
    return 1;
}

/* The projection constants that turn a camera-space point (x, y, z) into clip space: clip =
 * (x * out[0] + z * out[4] + out[6], y * out[1] + z * out[5] + out[7], z * out[2] + out[3], z). The same perspective
 * as the matrix above: out[0] = -1 / viewWindow.x (camera +x is the screen's left), out[1] =
 * 1 / viewWindow.y, out[2], out[3] map the near and far planes to GL depth, and out[4], out[5] are
 * the half-pixel GS-centre shift (right and down, as in p4gl_camera_object_matrix). A camera with a view
 * offset (the Compendium and fusion pages stand their 3D Persona right of the text box with it) also has
 * (offset / viewWindow) * (z - 1) in x and y, as the matrix has: out[4], out[5] gain the slope and out[6],
 * out[7] hold the constant, so that billboards (PTank: the Persona's fire, sparks) land where the model does.
 * Returns 0 for a degenerate camera. */
int p4gl_camera_projection(const void *camera, float out[8])
{
    float view[2];
    float offset[2];
    float vwX;
    float vwY;
    float nearPlane = camera_f32(camera, P4_CAMERA_NEAR);
    float farPlane = camera_f32(camera, P4_CAMERA_FAR);

    camera_update_view(camera, view, offset);
    vwX = view[0];
    vwY = view[1];

    if (camera_degenerate(vwX, vwY, nearPlane, farPlane)) {
        return 0;
    }
    out[0] = -1.0f / vwX;
    out[1] = 1.0f / vwY;
    {
        const float fit = p4gl_layout_model_scale();
        if (fit != 1.0f) {
            out[0] *= fit;
            out[1] *= fit;
        }
    }
    out[2] = (farPlane + nearPlane) / (farPlane - nearPlane);
    out[3] = -2.0f * farPlane * nearPlane / (farPlane - nearPlane);
    out[4] = out[5] = out[6] = out[7] = 0.0f;
    {
        int width = 0;
        int height = 0;

        if (p4gl_target_size(&width, &height)) {
            out[4] = 1.0f / (float)width;
            out[5] = -1.0f / (float)height;
        }
    }
    if (camera_projection(camera) != P4_PROJECTION_PARALLEL && (offset[0] != 0.0f || offset[1] != 0.0f)) {
        const float fit = p4gl_layout_model_scale();
        const float kx = fit * offset[0] / vwX;
        const float ky = fit * offset[1] / vwY;

        out[4] += kx;
        out[5] += ky;
        out[6] = -kx;
        out[7] = -ky;
    }
    return 1;
}

/* A camera texture's clear made before the flip's packet stream: the stream starts at the flip's first camera update, and the game clears a
 * shadow map just before it begins the map's update. */
static struct {
    const void *camera;
    uint32_t mode, colour;
} sEarlyClear;

/* CAMERABEGINUPDATE (stdFunc 1): RwCameraBeginUpdate(camera) calls (NULL, camera, 0).
 * The GL context is current from OPEN. */
int32_t func_004d84c0(void *pOut, void *pInOut, int32_t nI)
{
    P4RwRaster *fb;
    uint32_t fbAddr;
    int w = 0;
    int h = 0;

    (void)pOut;
    (void)nI;
    if (pInOut == NULL || sDepth >= P4_CAMERA_STACK) {
        return 0;
    }
    memcpy(&fbAddr, (const uint8_t *)pInOut + P4_CAMERA_FRAMEBUFFER, sizeof fbAddr);
    fb = (P4RwRaster *)P4_G2H(fbAddr);
    if (fb != NULL && (fb->cType & P4_RASTER_TYPE_MASK) == P4_RASTER_TYPE_CAMERATEXTURE) {
        /* A failed scaled target must not become a successful main-target
         * draw or consume a camera-stack entry. Prepare preserves prior state. */
        if (!p4gl_raster_target_begin(fb, &w, &h)) return 0;
    } else {
        fb = NULL;
    }
    /* Updates nest: retain the enclosing camera/target only after preparation succeeds. */
    sStack[sDepth].camera = sCurrentCamera;
    sStack[sDepth].target = sTextureTarget;
    sDepth++;
    sCurrentCamera = pInOut;
    sTextureTarget = fb;
    sUpdateView[sDepth - 1].camera = pInOut;
    memcpy(sUpdateView[sDepth - 1].view, (const uint8_t *)pInOut + P4_CAMERA_VIEWWINDOW, sizeof sUpdateView[0].view);
    memcpy(sUpdateView[sDepth - 1].offset, (const uint8_t *)pInOut + P4_CAMERA_VIEWOFFSET, sizeof sUpdateView[0].offset);
    const int streamBegan = !p4pkt_active();
    p4pkt_rec_camera_begin();
    if (streamBegan && sEarlyClear.camera == pInOut) p4pkt_clear(sEarlyClear.mode, sEarlyClear.colour, 1.0f);
    sEarlyClear.camera = NULL;
    if (p4pkt_active()) {
        P4PktCamera packet = {0};
        packet.camera = (uint32_t)(uintptr_t)pInOut;
        packet.projection = camera_projection(pInOut);
        packet.nearPlane = camera_f32(pInOut, P4_CAMERA_NEAR);
        packet.farPlane = camera_f32(pInOut, P4_CAMERA_FAR);
        packet.fogPlane = camera_f32(pInOut, P4_CAMERA_FOGPLANE);
        {
            uint32_t frameAddr;
            memcpy(&frameAddr, (const uint8_t *)pInOut + P4_CAMERA_FRAME, sizeof frameAddr);
            if (frameAddr != 0) memcpy(packet.frameLtm, (const uint8_t *)P4_G2H(frameAddr) + P4_FRAME_LTM_OFFSET, sizeof packet.frameLtm);
        }
        memcpy(packet.viewWindow, sUpdateView[sDepth - 1].view, sizeof packet.viewWindow);
        memcpy(packet.viewOffset, sUpdateView[sDepth - 1].offset, sizeof packet.viewOffset);
        p4pkt_target_begin(fb != NULL ? fbAddr : 0u, packet.camera);
        p4pkt_camera(&packet);
    }
    return 1;
}

/* CAMERAENDUPDATE (stdFunc 10): calls (NULL, camera, 0). Leaves the render target of a camera-texture camera and returns to
 * the enclosing update's camera and target. */
int32_t func_004d8e80(void *pOut, void *pInOut, int32_t nI)
{
    P4RwRaster *left;

    (void)pOut;
    (void)nI;
    if (pInOut == NULL || sDepth == 0) {
        return 0;
    }
    left = sTextureTarget;
    p4pkt_target_end(0u, (uint32_t)(uintptr_t)pInOut);
    sDepth--;
    sCurrentCamera = sStack[sDepth].camera;
    sTextureTarget = sStack[sDepth].target;
    if (left != NULL) {
        p4gl_camera_target_return(left, sTextureTarget);
    }
    return 1;
}

/* CAMERACLEAR (stdFunc 21): called as (camera, color, clearMode). Clears the default
 * framebuffer, or the render target of a camera whose frame buffer is a camera-texture raster. */
int32_t func_004d8f40(void *pOut, void *pInOut, int32_t nI)
{
    const P4RwRGBA *color = pInOut;
    uint32_t mode = (uint32_t)nI;
    uint32_t fbAddr;
    P4RwRaster *fb;
    float rgba[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

    if (pOut == NULL) {
        return 0;
    }
    const uint32_t packed = color != NULL ? ((uint32_t)color->red | (uint32_t)color->green << 8 | (uint32_t)color->blue << 16 | (uint32_t)color->alpha << 24) : 0u;
    p4pkt_clear(mode, packed, 1.0f);
    mode &= P4_CAMERA_CLEAR_IMAGE | P4_CAMERA_CLEAR_Z;
    if (mode == 0) {
        return 1;
    }
    if ((mode & P4_CAMERA_CLEAR_IMAGE) && color != NULL) {
        rgba[0] = color->red / 255.0f;
        rgba[1] = color->green / 255.0f;
        rgba[2] = color->blue / 255.0f;
        rgba[3] = color->alpha / 255.0f;
    }
    memcpy(&fbAddr, (const uint8_t *)pOut + P4_CAMERA_FRAMEBUFFER, sizeof fbAddr);
    fb = (P4RwRaster *)P4_G2H(fbAddr);
    if (fb == NULL || (fb->cType & P4_RASTER_TYPE_MASK) != P4_RASTER_TYPE_CAMERATEXTURE) {
        fb = NULL;
    }
    if (fb != NULL && !p4pkt_active()) {
        sEarlyClear.camera = pOut;
        sEarlyClear.mode = mode;
        sEarlyClear.colour = packed;
    }
    p4gl_camera_clear(fb, mode, rgba);
    return 1;
}

void p4pc_heap_verify(void);                      /* src/platform/kernel_heap.c, P4PC_HEAP_CHECK */
void p4pc_battle_harness_frame(unsigned frame);   /* src/platform/battle_harness.c */
void p4pc_menu_harness_frame(unsigned frame);     /* src/platform/menu_harness.c */
void p4pc_newgame_gate_frame(unsigned frame);     /* src/platform/newgame_gate.c */
void p4pc_title_driver_frame(unsigned frame);     /* src/platform/title_driver.c, P4PC_AUTOPRESS_NEWGAME */
void p4pc_battle_driver_frame(unsigned frame);    /* src/platform/battle_driver.c, P4PC_BATTLE_DRIVER */
void p4pc_profile_flip(unsigned frame);           /* src/platform/profile.c, P4PC_PROFILE */
void p4pc_state_dump_flip(unsigned frame);        /* src/platform/state_dump.c, P4PC_DUMP_RAM_AT */
void p4pc_state_dump_request(unsigned frame);
void p4pc_lockstep_frame(void (*capture)(const char *));
void p4pc_lockstep_presented(void);
void p4gl_context_capture_next(const char *path);
/* RASTERSHOWRASTER (stdFunc 20): called as (raster, dev, flags). Presents the window, then waits for the next
 * 60 Hz tick like the retail flip waits for the GS vsync: the game loop (kwlnMainLoop) never blocks anywhere else, so
 * this is where its worker threads (async model and file loads) get the CPU. */
void p4pc_heap_verify(void);                      /* src/platform/kernel_heap.c, P4PC_HEAP_CHECK */
void p4pc_battle_harness_frame(unsigned frame);   /* src/platform/battle_harness.c */
void p4pc_menu_harness_frame(unsigned frame);     /* src/platform/menu_harness.c */
void p4pc_newgame_gate_frame(unsigned frame);     /* src/platform/newgame_gate.c */
void p4pc_title_driver_frame(unsigned frame);     /* src/platform/title_driver.c, P4PC_AUTOPRESS_NEWGAME */
void p4pc_battle_driver_frame(unsigned frame);    /* src/platform/battle_driver.c, P4PC_BATTLE_DRIVER */
void p4pc_profile_flip(unsigned frame);           /* src/platform/profile.c, P4PC_PROFILE */
void p4pc_state_dump_flip(unsigned frame);        /* src/platform/state_dump.c, P4PC_DUMP_RAM_AT */
void p4pc_state_dump_request(unsigned frame);
void p4pc_lockstep_frame(void (*capture)(const char *));
void p4pc_lockstep_presented(void);
void p4gl_context_capture_next(const char *path);
int32_t func_004d9460(void *pOut, void *pInOut, int32_t nI)
{
    (void)pOut;
    (void)pInOut;
    (void)nI;
    static unsigned flips;
    if (p4dt_sub_update()) { /* a sub-tick update of the 60 Hz mode (src/platform/dt.c): present and wait, none of the per-flip harness hooks (the flip counter counts ticks) */
        p4gl_context_present();
        p4pc_vsync_wait();
        return 1;
    }
    if (p4_battle_live_active) p4_battle_live_before_present();

    p4pc_heap_verify();
    p4pc_battle_harness_frame(++flips);
    p4pc_menu_harness_frame(flips);
    p4pc_title_driver_frame(flips);
    p4pc_battle_driver_frame(flips);
    p4pc_capture_state_flip(flips);
    if (p4pc_capture_state_wanted(flips)) p4pc_state_dump_request(flips);
    p4pc_newgame_gate_frame(flips);
    p4pc_profile_flip(flips);
    p4pc_state_dump_flip(flips);
    p4pc_lockstep_frame(p4gl_context_capture_next);
    p4pkt_rec_present();
    p4gl_context_present();
    p4pc_lockstep_presented();
    p4pc_vsync_wait();
    return 1;
}
