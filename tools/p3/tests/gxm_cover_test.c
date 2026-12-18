/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_cover_test.c -lm -o gxm_cover_test && ./gxm_cover_test */
#include <assert.h>
#include <stdio.h>
#include "../../../src/render/gxm/cover.h"

static int corner(float x0, float y0, float x1, float y1, float x2, float y2, GxmCornerTriangle *out)
{
    const float a[4] = {x0, y0, 0.0f, 1.0f}, b[4] = {x1, y1, 0.0f, 1.0f}, c[4] = {x2, y2, 0.0f, 1.0f};
    const float *const p[3] = {a, b, c};
    return gxm_corner_triangle(p, out);
}

int main(void)
{
    /* Two halves of a full-target quad, in two draws: together they cover it, alone neither does. */
    GxmCornerTriangle upper, lower, other;
    assert(corner(-1, 1, 1, 1, 1, -1, &upper) && upper.missing == 0u);
    assert(corner(-1, 1, 1, -1, -1, -1, &lower) && lower.missing == 3u);
    assert(gxm_corner_triangles_cover(&upper, &lower) && gxm_corner_triangles_cover(&lower, &upper));
    assert(!gxm_corner_triangles_cover(&upper, &upper));

    /* Vertices past the corners still cover; a diagonal that is not shared vertex for vertex may leave a sliver. */
    assert(corner(-1.5f, 1.5f, 1.5f, 1.5f, 1.5f, -1.5f, &other) && other.missing == 0u);
    assert(!gxm_corner_triangles_cover(&other, &lower));
    assert(corner(-1.5f, 1.5f, 1.5f, -1.5f, -1.5f, -1.5f, &other) && gxm_corner_triangles_cover(&upper, &other) == 0);

    /* The other diagonal, and halves that miss neighbouring corners (they overlap and leave a corner bare). */
    GxmCornerTriangle a, b;
    assert(corner(-1, -1, 1, -1, 1, 1, &a) && a.missing == 2u);
    assert(corner(-1, -1, 1, 1, -1, 1, &b) && b.missing == 1u);
    assert(gxm_corner_triangles_cover(&a, &b));
    assert(!gxm_corner_triangles_cover(&a, &upper));

    /* Not corner triangles: a vertex inside the target on either axis, a w other than 1, two vertices at one corner. */
    assert(!corner(0.5f, 1, 1, 1, 1, -1, &other));
    assert(!corner(-1, 0.0f, 1, 1, 1, -1, &other));
    assert(!corner(1, 1, 1.5f, 1.5f, -1, -1, &other));
    const float w2[4] = {-2, 2, 0, 2}, b2[4] = {1, 1, 0, 1}, c2[4] = {1, -1, 0, 1};
    const float *const q[3] = {w2, b2, c2};
    assert(!gxm_corner_triangle(q, &other));

    /* A box placed by a world translation, seen through a plain clip matrix (x, y, z, w = z): beyond +x, beyond -y, and straddling. */
    const float clip[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0};
    const float lo[3] = {-1, -1, -1}, hi[3] = {1, 1, 1};
    const float right[12] = {1, 0, 0, 30, 0, 1, 0, 0, 0, 0, 1, 10};  /* x 29..31 at z 9..11: past w everywhere */
    const float below[12] = {1, 0, 0, 0, 0, 1, 0, -30, 0, 0, 1, 10};
    const float ahead[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 10};
    const float edge[12] = {1, 0, 0, 10, 0, 1, 0, 0, 0, 0, 1, 10};   /* x 9..11 at z 9..11: a corner at x = w */
    assert(gxm_box_outside(lo, hi, right, clip));
    assert(gxm_box_outside(lo, hi, below, clip));
    assert(!gxm_box_outside(lo, hi, ahead, clip));
    assert(!gxm_box_outside(lo, hi, edge, clip));
    /* Behind the camera (w < 0) with x > w at every corner: still beyond the x = w plane, as homogeneous clipping sees it. */
    const float behind[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -10};
    assert(gxm_box_outside(lo, hi, behind, clip));

    /* A skinned bucket: the cube's eight corners on bone 0 (weight 1), and a vertex on bone 1 that only the second bucket names. Bone 2
     * past the skin's two bones counts as weight 0. */
    const float corners[9 * 3] = {-1, -1, -1, 1, -1, -1, -1, 1, -1, 1, 1, -1, -1, -1, 1, 1, -1, 1, -1, 1, 1, 1, 1, 1, 0, 0, 0};
    uint8_t boneIndex[9 * 4] = {0};
    float boneWeight[9 * 4] = {0};
    for (int v = 0; v < 8; v++) boneWeight[v * 4] = 1.0f, boneIndex[v * 4 + 1] = 2, boneWeight[v * 4 + 1] = 5.0f;
    boneIndex[8 * 4] = 1, boneWeight[8 * 4] = 1.0f;
    const uint16_t cube[8] = {0, 1, 2, 3, 4, 5, 6, 7}, withBone1[9] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
    GxmBucketBones bones = gxm_bucket_bones(corners, boneIndex, boneWeight, 2, cube, 8);
    assert(bones.count == 1 && bones.sphere[0].bone == 0 && bones.weightMin == 1.0f && bones.weightMax == 1.0f);
    assert(bones.sphere[0].radius >= sqrtf(3.0f));
    float palette[24] = {0};
    memcpy(palette, right, sizeof right);
    assert(gxm_spheres_outside(&bones, palette, clip));
    memcpy(palette, below, sizeof below);
    assert(gxm_spheres_outside(&bones, palette, clip));
    memcpy(palette, ahead, sizeof ahead);
    assert(!gxm_spheres_outside(&bones, palette, clip));
    memcpy(palette, edge, sizeof edge);
    assert(!gxm_spheres_outside(&bones, palette, clip));
    /* Bone 1 not carried (zero rows) puts its vertex at the world origin, w 0: on every side plane, so never past one. */
    GxmBucketBones both = gxm_bucket_bones(corners, boneIndex, boneWeight, 2, withBone1, 9);
    assert(both.count == 2);
    memcpy(palette, right, sizeof right);
    assert(!gxm_spheres_outside(&both, palette, clip));

    /* A weight sum below 1 pulls a vertex toward the world origin: through clip x = 2x - 10, w = z, the cube at (12, 0, 10) lies past +x at
     * weight 1 (x 12..16, w 9..11) and not at weight 0.5 (x 1..3, w 4.5..5.5). */
    const float scaled[16] = {2, 0, 0, -10, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0};
    const float far[12] = {1, 0, 0, 12, 0, 1, 0, 0, 0, 0, 1, 10};
    memcpy(palette, far, sizeof far);
    assert(gxm_spheres_outside(&bones, palette, scaled));
    boneWeight[0] = 0.5f;
    GxmBucketBones half = gxm_bucket_bones(corners, boneIndex, boneWeight, 2, cube, 8);
    assert(half.weightMin == 0.5f && half.weightMax == 1.0f);
    assert(!gxm_spheres_outside(&half, palette, scaled));
    /* A negative weight: no bound. */
    boneWeight[0] = -0.5f;
    GxmBucketBones negative = gxm_bucket_bones(corners, boneIndex, boneWeight, 2, cube, 8);
    memcpy(palette, right, sizeof right);
    assert(negative.weightMin < 0.0f && !gxm_spheres_outside(&negative, palette, clip));
    free(bones.sphere);
    free(both.sphere);
    free(half.sphere);
    free(negative.sphere);

    puts("gxm_cover_test: ok");
    return 0;
}
