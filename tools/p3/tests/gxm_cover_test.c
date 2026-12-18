/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_cover_test.c -o gxm_cover_test && ./gxm_cover_test */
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

    puts("gxm_cover_test: ok");
    return 0;
}
