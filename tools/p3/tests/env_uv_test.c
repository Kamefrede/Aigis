/* The environment-map lookup (src/render/p4gl_envuv.h along p4rw_env_rows, src/render/p4rw_atomic.c) against the PS2: vertices of Nyx Avatar's skirt
 * and body in a PCSX2 dump, their normals along the camera's right and up rows, and the S and T the GS got. The PS2 holds a normal in signed bytes,
 * hence the tolerance. Then a turned atomic at several scales, also one that differs by axis: it looks up as the unscaled one does.
 *
 * Build and run (from the repository root):
 *   d=third_party/izanagi-rwclean/src/rwclean; clang -m32 -O1 -ffunction-sections -Wl,--gc-sections -DP4_PC=1 -Iinclude -Isrc -Isrc/render -include p4pc/compat.h \
 *     tools/p3/tests/env_uv_test.c src/render/p4rw_atomic.c $d/rwc_matrix.c $d/rwc_vector.c -o env_uv_test -lm && ./env_uv_test */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "p4gl.h"
#include "p4gl_envuv.h"
#include "p4rw_atomic.h"
#include "p4rw_raster.h"
#include "packet/p4pkt.h"

typedef struct RwMatrix RwMatrix;
RwMatrix *RwMatrixOrthoNormalize(RwMatrix *dst, const RwMatrix *src);

static uint32_t atomic[48], camera[2], atomicFrame[40], cameraFrame[40];

void *func_004c2fb0(void *dst, const void *src) { return RwMatrixOrthoNormalize(dst, src); }
float p4pc_ee_sqrt(float a) { return sqrtf(a); }
/* What the rest of the files links against; nothing here runs it. */
void p4pkt_material(const P4PktMaterial *m) { (void)m; }
P4RwSlot *p4rw_slot_find(const P4RwRaster *key) { (void)key; return NULL; }
const void *p4gl_camera_current(void) { return NULL; }
void *func_004912b0(void *a) { return a; }
void *kwlnGetAmbientLight(void) { return NULL; }
void *kwlnGetDirectionalLight(void) { return NULL; }
void *kwlnGetSecondaryLight(void) { return NULL; }

static void turned(float m[3][3], float yaw, float pitch)
{
    const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    const float rows[3][3] = {{cy, 0.0f, -sy}, {sy * sp, cp, cy * sp}, {sy * cp, -sp, cy * cp}};

    memcpy(m, rows, sizeof rows);
}

/* The S and T of a model's normal, taken to the world by the frame's LTM as both renderers take it. */
static void look_up(const float scale[3], const float normal[3], float uv[2])
{
    float *ltm = (float *)((uint8_t *)atomicFrame + P4_FRAME_LTM);
    float model[3][3], world[3] = {0.0f}, rows[2][3], along[2] = {0.0f};

    turned(model, 0.7f, -0.4f);
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 3; k++) {
            ltm[4 * i + k] = scale[i] * model[i][k];
            world[k] += normal[i] * ltm[4 * i + k];
        }
    }
    p4rw_env_rows(atomic, camera, rows);
    for (int r = 0; r < 2; r++) {
        for (int k = 0; k < 3; k++) along[r] += world[k] * rows[r][k];
    }
    const float looked[2] = {P4GL_ENV_UV(along[0], along[1])};
    memcpy(uv, looked, sizeof looked);
}

int main(void)
{
    static const float kCase[][4] = {
        {-0.1293f, -0.6503f, 0.5617f, 0.8191f}, {-0.5002f, 0.3132f, 0.7464f, 0.3448f}, {-0.9209f, -0.0273f, 0.9537f, 0.5145f},
        {0.7158f, -0.4417f, 0.1471f, 0.7181f},  {0.5765f, 0.7448f, 0.2164f, 0.1315f},  {0.8010f, -0.5469f, 0.1053f, 0.7706f},
    };
    static const float kScale[][3] = {{1.0f, 1.0f, 1.0f}, {0.5f, 0.5f, 0.5f}, {1.7f, 1.7f, 1.7f}, {0.622f, 1.0f, 0.622f}};
    static const float kNormal[][3] = {{0.6f, 0.0f, 0.8f}, {-0.48f, 0.6f, 0.64f}, {0.0f, -1.0f, 0.0f}};
    int bad = 0;

    for (unsigned i = 0; i < sizeof kCase / sizeof kCase[0]; i++) {
        const float uv[2] = {P4GL_ENV_UV(kCase[i][0], kCase[i][1])};
        if (fabsf(uv[0] - kCase[i][2]) > 0.01f || fabsf(uv[1] - kCase[i][3]) > 0.01f) {
            printf("env_uv: case %u: %.4f %.4f, GS %.4f %.4f\n", i, uv[0], uv[1], kCase[i][2], kCase[i][3]);
            bad = 1;
        }
    }

    float view[3][3];
    turned(view, -1.1f, 0.3f);
    for (int i = 0; i < 3; i++) memcpy((uint8_t *)cameraFrame + P4_FRAME_LTM + 16 * i, view[i], sizeof view[i]);
    *(uint8_t *)atomic = P4_OBJECT_ATOMIC;
    atomic[P4_ATOMIC_PARENT / 4] = P4_H2G(atomicFrame);
    camera[P4_CAMERA_PARENT / 4] = P4_H2G(cameraFrame);
    for (unsigned n = 0; n < sizeof kNormal / sizeof kNormal[0]; n++) {
        float unscaled[2];
        look_up(kScale[0], kNormal[n], unscaled);
        for (unsigned s = 1; s < sizeof kScale / sizeof kScale[0]; s++) {
            float uv[2];
            look_up(kScale[s], kNormal[n], uv);
            if (fabsf(uv[0] - unscaled[0]) > 1e-4f || fabsf(uv[1] - unscaled[1]) > 1e-4f) {
                printf("env_uv: normal %u at scale %.3f %.3f %.3f: %.4f %.4f, unscaled %.4f %.4f\n", n, kScale[s][0], kScale[s][1], kScale[s][2],
                       uv[0], uv[1], unscaled[0], unscaled[1]);
                bad = 1;
            }
        }
    }
    printf("%s env_uv\n", bad ? "FAIL" : "PASS");
    return bad;
}
