/* The environment-map lookup (src/render/p4gl_envuv.h) against the PS2: vertices of Nyx Avatar's skirt and body in a PCSX2 dump, their normals along
 * the camera's right and up rows, and the S and T the GS got. The PS2 holds a normal in signed bytes, hence the tolerance.
 *
 * Build and run (from the repository root): clang -Isrc/render tools/p3/tests/env_uv_test.c -o env_uv_test -lm && ./env_uv_test */
#include <math.h>
#include <stdio.h>

#include "p4gl_envuv.h"

int main(void)
{
    static const float kCase[][4] = {
        {-0.1293f, -0.6503f, 0.5617f, 0.8191f}, {-0.5002f, 0.3132f, 0.7464f, 0.3448f}, {-0.9209f, -0.0273f, 0.9537f, 0.5145f},
        {0.7158f, -0.4417f, 0.1471f, 0.7181f},  {0.5765f, 0.7448f, 0.2164f, 0.1315f},  {0.8010f, -0.5469f, 0.1053f, 0.7706f},
    };
    int bad = 0;

    for (unsigned i = 0; i < sizeof kCase / sizeof kCase[0]; i++) {
        const float uv[2] = {P4GL_ENV_UV(kCase[i][0], kCase[i][1])};
        if (fabsf(uv[0] - kCase[i][2]) > 0.01f || fabsf(uv[1] - kCase[i][3]) > 0.01f) {
            printf("env_uv: case %u: %.4f %.4f, GS %.4f %.4f\n", i, uv[0], uv[1], kCase[i][2], kCase[i][3]);
            bad = 1;
        }
    }
    printf("%s env_uv\n", bad ? "FAIL" : "PASS");
    return bad;
}
