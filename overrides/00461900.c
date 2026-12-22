/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* func_00461900 (retail 0x00461900): calls a collision callback for every triangle of a geometry that a line hits, in the triangles' order,
 * until the callback returns 0. Written by hand from the retail code; the float operations keep retail's order, so the hits and distances keep
 * their bits. A geometry without a collision tree is tested triangle by triangle, about 200 a call and 116 calls in a flip of Kyoto's inn. */

#include "p4pc/ee_game.h"

typedef struct {
    float x, y, z;
} P4Vec3_00461900;

typedef struct {
    P4Vec3_00461900 normal;
    P4Vec3_00461900 point;
    int32_t index;
    uint32_t vertices[3];
} P4HitTriangle_00461900;

typedef int32_t (*P4HitFn_00461900)(int32_t intersection, void *triangle, int32_t data, float distance);

static inline P4Vec3_00461900 p4_sub_00461900(P4Vec3_00461900 a, P4Vec3_00461900 b)
{
    return (P4Vec3_00461900){a.x - b.x, a.y - b.y, a.z - b.z};
}

static inline P4Vec3_00461900 p4_cross_00461900(P4Vec3_00461900 a, P4Vec3_00461900 b)
{
    return (P4Vec3_00461900){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

static inline float p4_dot_00461900(P4Vec3_00461900 a, P4Vec3_00461900 b)
{
    return a.y * b.y + a.x * b.x + a.z * b.z;
}

int32_t func_00461900(void * arg0, void * arg1, int32_t arg2, int32_t arg3, int32_t arg4)
{
    const uint8_t *geometry = arg0;
    const P4Vec3_00461900 *line = arg1;
    const int32_t count = *(const int32_t *)(geometry + 16);
    const uint8_t *morphTarget = P4_G2H(*(const uint32_t *)(geometry + 92));
    const uint16_t *triangle = P4_G2H(*(const uint32_t *)(geometry + 44));
    const uint32_t vertexBase = *(const uint32_t *)(morphTarget + 20);
    const P4Vec3_00461900 *vertices = P4_G2H(vertexBase);
    const P4Vec3_00461900 origin = line[0];
    const P4Vec3_00461900 direction = p4_sub_00461900(line[1], line[0]);
    const float smallest = ee_float(0x322bcc77u);
    const float tolerance = ee_float(0x3727c5acu);
    int32_t result = 0;

    for (int32_t i = 0; i < count; i++, triangle += 4) {
        const P4Vec3_00461900 corner = vertices[triangle[0]];
        const P4Vec3_00461900 edge1 = p4_sub_00461900(vertices[triangle[1]], corner);
        const P4Vec3_00461900 edge2 = p4_sub_00461900(vertices[triangle[2]], corner);
        const P4Vec3_00461900 p = p4_cross_00461900(direction, edge2);
        const float det = p4_dot_00461900(edge1, p);

        if (det <= smallest) continue;

        const float low = tolerance * -det;
        const float high = det - low;
        const P4Vec3_00461900 toOrigin = p4_sub_00461900(origin, corner);
        const float u = p4_dot_00461900(toOrigin, p);

        if (u < low || !(u <= high)) continue;

        const P4Vec3_00461900 q = p4_cross_00461900(toOrigin, edge1);
        const float v = p4_dot_00461900(direction, q);

        if (v < low || !(u + v <= high)) continue;

        const float distance = p4_dot_00461900(edge2, q);

        if (distance < low || !(distance <= high)) continue;

        const P4Vec3_00461900 normal = p4_cross_00461900(edge1, edge2);
        const float length = __builtin_sqrtf(normal.y * normal.y + normal.x * normal.x + normal.z * normal.z);
        const float scale = length <= 0.0f ? length : 1.0f / length;
        P4HitTriangle_00461900 hit __attribute__((aligned(16))) = {
            {normal.x * scale, normal.y * scale, normal.z * scale},
            corner,
            i,
            {vertexBase + triangle[0] * 12u, vertexBase + triangle[1] * 12u, vertexBase + triangle[2] * 12u},
        };

        result = ((P4HitFn_00461900)P4_FN_G2H((uint32_t)arg3))(arg2, &hit, arg4, distance / det);
        if (result == 0) break;
    }
    return result;
}
