/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_maps_test.c -o gxm_maps_test && ./gxm_maps_test
 * Random frames of camera-texture passes through maps.h as gxm.c replay_frame runs them, over a model of the targets' texels: every target
 * must hold what drawing each pass in its own scene leaves. gxm_maps_broken.sh: the variants it must catch. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../src/render/gxm/maps.h"

enum { TARGETS = 4, FRAMES = 200000 };

static const float kColours[3][4] = {{0, 0, 0, 0}, {0, 0, 0, 1}, {1, 0, 0, 0}};

static int below(int n) { return rand() % n; }

static int skips(void)
{
    GxmTargetHeld held[TARGETS] = {0};
    int wanted[TARGETS] = {0}, texels[TARGETS] = {0}; /* a colour's index, or a drawing's number from 3 on */
    int drawings = 3, scenes = 0, passes = 0;
    for (int f = 0; f < FRAMES; f++) {
        const int t = below(TARGETS), what = below(8);
        if (what == 0) { /* new texels in the slot: the game's own */
            wanted[t] = texels[t] = drawings++;
            held[t] = (GxmTargetHeld){0};
            continue;
        }
        const int colour = what < 6 ? (what < 4 ? 0 : what - 3) : -1;
        passes++;
        wanted[t] = colour >= 0 ? colour : drawings++;
        if (gxm_target_needs_scene(&held[t], colour >= 0 ? kColours[colour] : NULL)) {
            texels[t] = wanted[t];
            scenes++;
        }
        if (texels[t] != wanted[t]) return printf("frame %d: target %d holds %d, not %d\n", f, t, texels[t], wanted[t]), 0;
    }
    GxmTargetHeld map = {0};
    int first = 0, later = 0;
    for (int f = 0; f < 300; f++) *(f == 0 ? &first : &later) += gxm_target_needs_scene(&map, kColours[0]);
    if (first != 1 || later != 0) return printf("a map without a caster: %d scenes in its first frame, %d in the next 299\n", first, later), 0;
    return scenes < passes;
}

int main(void)
{
    srand(1);
    if (!skips()) return 1;
    puts("maps: ok");
    return 0;
}
