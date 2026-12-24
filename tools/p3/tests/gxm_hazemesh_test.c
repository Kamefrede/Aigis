/* cc -std=gnu11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_hazemesh_test.c -lm -o gxm_hazemesh_test && ./gxm_hazemesh_test
 * hazemesh.h: a flash over the whole screen, and only that; hazejoin.h gxm_haze_ended: a run not worth its meshes. gxm_hazemesh_broken.sh breaks them. */
#include <assert.h>
#include <stdio.h>
#include "../../../src/render/gxm/hazejoin.h"
#include "../../../src/render/gxm/hazemesh.h"

static void quad(GxmImVertex v[4], float x0, float y0, float x1, float y1, float light, float alpha)
{
    for (int k = 0; k < 4; k++) v[k] = (GxmImVertex){.pos = {k & 1 ? x1 : x0, k & 2 ? y1 : y0, 0.0f, 1.0f}, .col = {light, light, light, alpha}};
}

int main(void)
{
    static const uint16_t halves[6] = {0, 1, 2, 2, 1, 3}, other[6] = {0, 1, 3, 0, 3, 2}, twice[6] = {0, 1, 2, 2, 1, 0}, bow[6] = {0, 1, 2, 0, 1, 3};
    GxmImVertex v[4];
    quad(v, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f, 0.92f);
    assert(gxm_haze_washes(v, halves) && gxm_haze_washes(v, other));
    assert(!gxm_haze_washes(v, twice)); /* half the screen, twice, and two halves that lap */
    assert(!gxm_haze_washes(v, bow));
    quad(v, -1.1f, -1.0f, 1.0f, 1.2f, 1.0f, 0.92f);
    assert(gxm_haze_washes(v, halves));
    /* a side short of the screen's */
    const float side[4][4] = {{-0.99f, -1, 1, 1}, {-1, -0.99f, 1, 1}, {-1, -1, 0.99f, 1}, {-1, -1, 1, 0.99f}};
    for (int k = 0; k < 4; k++) {
        quad(v, side[k][0], side[k][1], side[k][2], side[k][3], 1.0f, 1.0f);
        assert(!gxm_haze_washes(v, halves));
    }
    /* light and alpha count together, in every channel at every corner, and no more than whole */
    quad(v, -1, -1, 1, 1, 0.94f, 0.94f);
    assert(!gxm_haze_washes(v, halves));
    quad(v, -1, -1, 1, 1, 4.0f, 0.5f);
    assert(!gxm_haze_washes(v, halves));
    for (int k = 0; k < 4; k++)
        for (int c = 0; c < 4; c++) {
            quad(v, -1, -1, 1, 1, 1.0f, 1.0f);
            v[k].col[c] = 0.8f;
            assert(!gxm_haze_washes(v, halves));
        }
    /* a corner pulled in, and one at a depth of its own */
    quad(v, -1, -1, 1, 1, 1.0f, 1.0f);
    v[3].pos[0] = 0.5f;
    assert(!gxm_haze_washes(v, halves));
    for (int i = 0; i < 2; i++) {
        quad(v, -1, -1, 1, 1, 1.0f, 1.0f);
        v[0].pos[i] = -0.5f;
        assert(!gxm_haze_washes(v, halves));
    }
    quad(v, -1, -1, 1, 1, 1.0f, 1.0f);
    v[1].pos[3] = 2.0f;
    assert(!gxm_haze_washes(v, halves));

    assert(gxm_haze_ended(0, 1, 0) == GXM_HAZE_TAKEN && gxm_haze_ended(0, 0, 0) == GXM_HAZE_LEFT);
    assert(gxm_haze_ended(2, 1, 1) == GXM_HAZE_TAKEN && gxm_haze_ended(2, 1, 0) == GXM_HAZE_AGAIN && gxm_haze_ended(2, 0, 1) == GXM_HAZE_AGAIN);
    puts("gxm_hazemesh_test: ok");
    return 0;
}
