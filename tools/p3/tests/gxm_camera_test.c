/* gxm_camera_test: camera.h against p4gl_camera_object_matrix's formula, written out per point, whose clear a recorded clear is,
 * and which rasters are targets.
 *   cc -std=c11 -O2 -Isrc/render/packet tools/p3/tests/gxm_camera_test.c -lm -o /tmp/t && /tmp/t */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../../src/render/gxm/camera.h"

static int failures;

#define WIDTH 640.0f
#define HEIGHT 448.0f

static void near_to(const char *what, float got, float want)
{
    if (fabsf(got - want) <= 1e-4f * (1.0f + fabsf(want))) return;
    printf("%s: %g, not %g\n", what, got, want);
    failures++;
}

/* A camera at (10, 20, 30), turned a quarter: right is world z, up world y, at world -x. The fourth words are not floats. */
static P4PktCamera camera(uint32_t projection)
{
    P4PktCamera c = {.projection = projection, .viewWindow = {2.0f, 4.0f}, .nearPlane = 1.0f, .farPlane = 101.0f};
    const float ltm[16] = {0, 0, 1, NAN, 0, 1, 0, NAN, -1, 0, 0, NAN, 10, 20, 30, NAN};
    memcpy(c.frameLtm, ltm, sizeof ltm);
    return c;
}

/* The clip coordinates of the point x right, y up and z ahead of the camera. */
static void place(const P4PktCamera *cam, float x, float y, float z, float out[4])
{
    float rows[16];
    const float world[3] = {10.0f - z, 20.0f + y, 30.0f + x};
    gxm_camera_matrix(cam, WIDTH, HEIGHT, rows);
    for (int r = 0; r < 4; r++) out[r] = rows[r * 4] * world[0] + rows[r * 4 + 1] * world[1] + rows[r * 4 + 2] * world[2] + rows[r * 4 + 3];
}

static const float kPoints[][3] = {{0, 0, 1}, {0, 0, 101}, {2, 4, 51}, {-2, -4, 7}, {1, -3, 80}};
#define POINTS (sizeof kPoints / sizeof *kPoints)

static void parallel(void)
{
    P4PktCamera cam = camera(2u);
    cam.viewOffset[0] = 9.0f; /* p4rw_camera.c moves perspective cameras alone */
    for (unsigned i = 0; i < POINTS; i++) {
        const float *p = kPoints[i];
        float c[4];
        place(&cam, p[0], p[1], p[2], c);
        near_to("parallel x", c[0], -p[0] / 2.0f + 1.0f / WIDTH);
        near_to("parallel y", c[1], p[1] / 4.0f - 1.0f / HEIGHT);
        near_to("parallel z", c[2], 2.0f * (p[2] - 1.0f) / 100.0f - 1.0f);
        near_to("parallel w", c[3], 1.0f);
    }
}

static void perspective(float offsetX, float offsetY)
{
    P4PktCamera cam = camera(1u);
    cam.viewOffset[0] = offsetX;
    cam.viewOffset[1] = offsetY;
    for (unsigned i = 0; i < POINTS; i++) {
        const float *p = kPoints[i];
        float c[4];
        place(&cam, p[0], p[1], p[2], c);
        near_to("perspective x", c[0], (-p[0] + offsetX * (p[2] - 1.0f)) / 2.0f + p[2] / WIDTH);
        near_to("perspective y", c[1], (p[1] + offsetY * (p[2] - 1.0f)) / 4.0f - p[2] / HEIGHT);
        near_to("perspective z", c[2], (102.0f * p[2] - 202.0f) / 100.0f);
        near_to("perspective w", c[3], p[2]);
    }
}

/* The depth at the height ndcY of the picture's middle column of a level plane `below` the camera, which looks down 3 in 5. A point z ahead
 * and y up on it: 0.8 y - 0.6 z = -below. */
static float plane_depth(const float rows[16], const P4PktCamera *cam, float below, float ndcY)
{
    float near = cam->nearPlane, far = cam->farPlane;
    for (int i = 0; i < 60; i++) { /* farther along the plane is higher in the picture */
        const float z = (near + far) / 2.0f, y = (0.6f * z - below) / 0.8f;
        const float up = (rows[4] * 0.0f + rows[5] * y + rows[6] * z + rows[7]) / (rows[13] * y + rows[14] * z + rows[15]);
        if (up < ndcY) near = z;
        else far = z;
    }
    return (rows[10] * near + rows[11]) / near;
}

/* A shadow just over a floor's upper layer is an Im3D plane, whose recorded vertices p4gl_camera_object_matrix places (written out here), and
 * the layer a mesh. Seen at a slant, half a pixel between the two is more depth than lies between them. The numbers are the dorm hallway's. */
static void shadow_over_mesh(void)
{
    P4PktCamera cam = {.projection = 1u, .viewWindow = {0.7f, 0.5f}, .nearPlane = 150.0f, .farPlane = 9000.0f};
    const float ltm[16] = {1, 0, 0, NAN, 0, 1, 0, NAN, 0, 0, 1, NAN, 0, 0, 0, NAN};
    memcpy(cam.frameLtm, ltm, sizeof ltm);
    const float n = cam.nearPlane, f = cam.farPlane;
    const float recorded[16] = {-1.0f / 0.7f, 0, 1.0f / WIDTH, 0, 0, 1.0f / 0.5f, -1.0f / HEIGHT, 0, 0, 0, (f + n) / (f - n), -2.0f * f * n / (f - n), 0, 0, 1, 0};
    float mesh[16];
    gxm_camera_matrix(&cam, WIDTH, HEIGHT, mesh);
    for (float ndcY = -0.6f; ndcY < 0.3f; ndcY += 0.1f) {
        const float shadow = plane_depth(recorded, &cam, 600.0f, ndcY), carpet = plane_depth(mesh, &cam, 601.0f, ndcY);
        if (shadow < carpet) continue;
        printf("a shadow over a mesh at height %g: depth %.7f, behind the mesh's %.7f\n", ndcY, shadow, carpet);
        failures++;
    }
}

static void clears(void)
{
    const P4PktClear map = {3u, 0u, 1.0f}, screen = {3u, 0xf5f5ffu, 1.0f}, inside = {2u, 0u, 1.0f};
    GxmClears c = {0};
#define CHECK(x) do { if (!(x)) { printf("clears: not %s\n", #x); failures++; } } while (0)
    CHECK(!gxm_clear_is_current(&c, &map)); /* before the map's pass: never the pass that ended last, the screen's */
    CHECK(gxm_clears_begin(&c) == &map);
    CHECK(gxm_clear_is_current(&c, &inside));
    gxm_clears_end(&c);
    CHECK(!gxm_clear_is_current(&c, &screen));
    CHECK(gxm_clears_begin(&c) == &screen);
    gxm_clears_end(&c);
    CHECK(gxm_clears_begin(&c) == NULL); /* a clear serves one pass */
}

static void targets(void)
{
    static const struct { const char *what; P4PktRaster raster; GxmTargetKind kind; } kRasters[] = {
        {"a cut's crossfade", {.width = 512, .height = 256, .depth = 16, .stride = 1024, .type = 5, .format = 1, .pixelBytes = 512 * 256 * 2}, GXM_TARGET_EMPTY},
        {"a crossfade with no pixels", {.width = 512, .height = 256, .depth = 16, .stride = 1024, .type = 0x85, .format = 1}, GXM_TARGET_EMPTY},
        {"a 16-bit texture", {.width = 512, .height = 256, .depth = 16, .stride = 1024, .type = 4, .format = 1, .pixelBytes = 512 * 256 * 2}, GXM_TARGET_NONE},
        {"a shadow map", {.width = 128, .height = 128, .depth = 32, .stride = 512, .type = 5, .format = 5, .pixelBytes = 128 * 128 * 4}, GXM_TARGET_PIXELS},
        {"a shadow map with no pixels", {.width = 128, .height = 128, .depth = 32, .stride = 512, .type = 5, .format = 5}, GXM_TARGET_EMPTY},
        {"a 32-bit texture", {.width = 64, .height = 64, .depth = 32, .stride = 256, .type = 4, .format = 5, .pixelBytes = 64 * 64 * 4}, GXM_TARGET_PIXELS},
        {"the shown frame", {.width = 640, .height = 448, .depth = 32, .stride = 2560, .type = 2, .format = 5}, GXM_TARGET_NONE},
        {"a palettised camera texture", {.width = 128, .height = 128, .depth = 8, .stride = 128, .type = 5, .format = 0x25, .pixelBytes = 128 * 128}, GXM_TARGET_NONE},
        {"a raster wider than the screen", {.width = 1024, .height = 256, .depth = 16, .stride = 2048, .type = 5, .format = 1}, GXM_TARGET_NONE},
        {"a raster cut short", {.width = 128, .height = 128, .depth = 32, .stride = 512, .type = 5, .format = 5, .pixelBytes = 512}, GXM_TARGET_NONE},
    };
    for (unsigned i = 0; i < sizeof kRasters / sizeof *kRasters; i++) {
        const GxmTargetKind kind = gxm_target_kind(&kRasters[i].raster, 960, 544);
        if (kind == kRasters[i].kind) continue;
        printf("%s: target kind %d, not %d\n", kRasters[i].what, (int)kind, (int)kRasters[i].kind);
        failures++;
    }
}

int main(void)
{
    parallel();
    perspective(0.0f, 0.0f);
    perspective(0.5f, -0.25f);
    shadow_over_mesh();
    clears();
    targets();
    printf(failures ? "gxm_camera_test: %d failed\n" : "gxm_camera_test: ok\n", failures);
    return failures != 0;
}
