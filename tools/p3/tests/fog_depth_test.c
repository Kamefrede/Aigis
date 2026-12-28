/* fog_depth_test: the fog factor the vertex programs work out from a clip position and p4gl_fog_planes is RenderWare's, linear in the camera
 * depth from the fog plane to the far plane, in a perspective and in a parallel camera, through the matrix the GXM renderer draws with.
 *   cc -std=c11 -O2 -ffp-contract=off -Isrc/render/packet tools/p3/tests/fog_depth_test.c -lm -o /tmp/t && /tmp/t */
#include <math.h>
#include <stdio.h>

#include "../../../src/render/gxm/camera.h"
#include "../../../src/render/p4gl_fogdepth.h"

static int failures;

static float clamped(float x) { return fminf(fmaxf(x, 0.0f), 1.0f); }

/* As the vertex programs write it. */
static float factor(const float clip[4], const float fog[3])
{
    return clamped((fog[1] - (clip[3] + clip[2] * fog[2])) / fmaxf(fog[1] - fog[0], 1e-3f));
}

/* The clip position of the point z ahead of a camera at the origin that looks along +z. */
static void place(const P4PktCamera *cam, float z, float clip[4])
{
    float rows[16];
    gxm_camera_matrix(cam, 128.0f, 128.0f, rows);
    for (int r = 0; r < 4; r++) clip[r] = rows[r * 4 + 2] * z + rows[r * 4 + 3];
}

static void check(uint32_t projection, float nearPlane, float farPlane, float fogPlane)
{
    const P4PktCamera cam = {.projection = projection, .viewWindow = {1.0f, 1.0f}, .nearPlane = nearPlane, .farPlane = farPlane, .fogPlane = fogPlane,
                             .frameLtm = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}};
    float fog[3];
    p4gl_fog_planes(projection == 2u, nearPlane, farPlane, fogPlane, farPlane, fog);
    for (int i = 0; i <= 32; i++) {
        const float z = nearPlane + (farPlane - nearPlane) * (float)i / 32.0f;
        const float want = clamped((farPlane - z) / (farPlane - fogPlane));
        float clip[4];
        place(&cam, z, clip);
        const float got = factor(clip, fog);
        if (fabsf(got - want) > 1e-3f) {
            printf("projection %u, planes %g to %g, fog from %g, depth %g: factor %g, not %g\n", (unsigned)projection, nearPlane, farPlane, fogPlane, z, got, want);
            failures++;
        }
        if (projection == 1u && got != clamped((farPlane - clip[3]) / fmaxf(farPlane - fogPlane, 1e-3f))) {
            printf("a perspective camera's factor at depth %g moved\n", z);
            failures++;
        }
    }
}

int main(void)
{
    check(2u, 0.19f, 1900.0f, 5.0f); /* a person's shadow camera: RenderWare's own fog plane, the person half way to the far plane */
    check(2u, 1.0f, 101.0f, 60.0f);
    check(1u, 10.0f, 10000.0f, 0.1f);
    check(1u, 1.0f, 101.0f, 60.0f);
    if (failures == 0) printf("fog_depth_test: ok\n");
    return failures != 0;
}
