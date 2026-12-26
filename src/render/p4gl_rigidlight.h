/* The directional lights of a rigid mesh as the PS2 has them. func_004a06c0 takes a light's at vector into the mesh's space with the inverse I of the frame's LTM and
 * scales it by 1 / |I's at row| (1 for a matrix flagged orthonormal, whose inverse is its transpose); the VU then takes N.L with the normal as the geometry holds it,
 * normalised nowhere. A normal n over the LTM's rows R against X = (at I I^T) / |I's at row| is the same N.L, so the shaders turn the normal by the LTM, do not
 * normalise it, and get X for the light's direction. With an even scale that is the unit normal against `at`; with an uneven one it is not: the art room's cloth, scaled
 * 0.73, 1, 0.73, is lit 20 levels darker than by the unit normal (tools/p3/tests/rigid_light_test.c). Not for skins, whose normals the shaders do normalise. */
#ifndef P4PC_RENDER_P4GL_RIGIDLIGHT_H
#define P4PC_RENDER_P4GL_RIGIDLIGHT_H

#include <math.h>
#include <stdint.h>
#include <string.h>

/* ltm: an RwMatrix (right, up, at, pos; the flags in the fourth word). */
static inline void p4gl_rigid_lights(const float ltm[16], const float at[2][3], float out[2][3])
{
    const float *r = ltm, *u = ltm + 4, *a = ltm + 8;
    /* The inverse's columns times the determinant. */
    const float column[3][3] = {{u[1] * a[2] - u[2] * a[1], u[2] * a[0] - u[0] * a[2], u[0] * a[1] - u[1] * a[0]},
                                {a[1] * r[2] - a[2] * r[1], a[2] * r[0] - a[0] * r[2], a[0] * r[1] - a[1] * r[0]},
                                {r[1] * u[2] - r[2] * u[1], r[2] * u[0] - r[0] * u[2], r[0] * u[1] - r[1] * u[0]}};
    const float determinant = fabsf(r[0] * column[0][0] + r[1] * column[0][1] + r[2] * column[0][2]);
    const float atRow = sqrtf(column[0][2] * column[0][2] + column[1][2] * column[1][2] + column[2][2] * column[2][2]);
    uint32_t flags;
    int l, k, i;

    memcpy(&flags, &ltm[3], sizeof flags);
    memcpy(out, at, 2 * sizeof at[0]);
    if ((flags & 3u) == 3u || !(determinant * atRow > 0.0f)) { /* a mesh scaled flat has no inverse */
        return;
    }
    for (l = 0; l < 2; l++) {
        float x[3] = {0.0f, 0.0f, 0.0f};

        for (k = 0; k < 3; k++) {
            const float along = (at[l][0] * column[k][0] + at[l][1] * column[k][1] + at[l][2] * column[k][2]) / (determinant * atRow);

            for (i = 0; i < 3; i++) {
                x[i] += along * column[k][i];
            }
        }
        memcpy(out[l], x, sizeof x);
    }
}

/* A world sector's normal, whose three bytes make it a little off a unit: the shaders no longer make it one. */
static inline void p4gl_unit_normal(float n[3])
{
    const float square = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
    const float scale = square > 0.0f ? 1.0f / sqrtf(square) : 0.0f;
    int i;

    for (i = 0; i < 3; i++) {
        n[i] *= scale;
    }
}

#endif
