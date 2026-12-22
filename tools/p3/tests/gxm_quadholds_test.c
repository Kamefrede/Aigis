/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_quadholds_test.c -lm -o gxm_quadholds_test && ./gxm_quadholds_test
 * cover.h gxm_quad_holds: a box it says a turned quad holds has every pixel centre in one of the quad's triangles, over random quads. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/render/gxm/cover.h"

#define W 96
#define H 64
static float sPos[6][4];

static void place(int k, float x, float y)
{
    const float pos[4] = {x / W * 2.0f - 1.0f, 1.0f - y / H * 2.0f, 0.0f, 1.0f};
    memcpy(sPos[k], pos, sizeof pos);
}

static int holds(const int order[6], const uint16_t box[4])
{
    const float *p[6];
    for (int k = 0; k < 6; k++) p[k] = sPos[order[k]];
    return gxm_quad_holds(p, W, H, box);
}

static int inside(const int t[3], double x, double y)
{
    int above = 0, below = 0;
    for (int k = 0; k < 3; k++) {
        const float *a = sPos[t[k]], *b = sPos[t[(k + 1) % 3]];
        const double ax = (a[0] + 1.0) * 0.5 * W, ay = (1.0 - a[1]) * 0.5 * H, bx = (b[0] + 1.0) * 0.5 * W, by = (1.0 - b[1]) * 0.5 * H;
        const double cross = (bx - ax) * (y - ay) - (by - ay) * (x - ax);
        above |= cross > 1e-3, below |= cross < -1e-3;
    }
    return !(above && below);
}

static void expect(int got, int want, const char *what)
{
    if (got == want) return;
    printf("gxm_quadholds_test: %s: %d\n", what, got);
    exit(1);
}

int main(void)
{
    static const int orders[4][6] = {{0, 1, 2, 2, 1, 3}, {2, 0, 1, 1, 3, 2}, {1, 2, 0, 3, 2, 1}, {0, 2, 1, 3, 1, 2}};
    const uint16_t whole[4] = {0, 0, W, H};
    place(0, 48, -60), place(1, 150, 32), place(2, -54, 32), place(3, 48, 124); /* a diamond past every corner */
    for (int o = 0; o < 4; o++) expect(holds(orders[o], whole), 1, "a turned quad past the screen");
    static const int twice[6] = {0, 1, 2, 0, 1, 2};
    expect(holds(twice, whole), 0, "one triangle twice");
    place(4, 900, 900), place(5, 950, 900);
    static const int apart[6] = {1, 2, 0, 4, 5, 3};
    expect(holds(apart, whole), 0, "two triangles apart");
    for (int k = 0; k < 16; k++) sPos[k / 4][k % 4] = -sPos[k / 4][k % 4];
    expect(holds(orders[0], whole), 0, "a corner behind the eye");
    place(0, 0, 0), place(1, W, 0), place(2, 0, H), place(3, W, H);
    expect(holds(orders[0], whole), 0, "an edge on the box's own");
    place(0, 0, 0), place(1, 0, 0), place(2, 0, 0), place(3, 0, 0);
    expect(holds(orders[0], whole), 0, "no area");
    srand(1);
    unsigned held = 0;
    for (int n = 0; n < 200000; n++) {
        for (int k = 0; k < 4; k++) place(k, (float)(rand() % 300 - 100) + (float)(rand() % 16) / 16.0f, (float)(rand() % 260 - 100) + (float)(rand() % 16) / 16.0f);
        const int x = rand() % (W - 1), y = rand() % (H - 1);
        const uint16_t box[4] = {(uint16_t)x, (uint16_t)y, (uint16_t)(x + 1 + rand() % (W - x)), (uint16_t)(y + 1 + rand() % (H - y))};
        const int *order = orders[n & 3];
        if (!holds(order, box)) continue;
        held++;
        for (int j = box[1]; j < box[3]; j++)
            for (int i = box[0]; i < box[2]; i++)
                if (!inside(order, i + 0.5, j + 0.5) && !inside(order + 3, i + 0.5, j + 0.5)) expect(1, 0, "a pixel outside the quad");
    }
    expect(held > 5000, 1, "too few quads held their box");
    printf("gxm_quadholds_test: ok, %u held\n", held);
    return 0;
}
