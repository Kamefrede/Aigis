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

typedef struct { int target, row, drawn, reads; } Pass; /* reads: the target its draws sample, -1 for none */

/* What a pass leaves in its target: its number mixed with what the target it samples holds then. */
static uint32_t leaves(const Pass *p, const uint32_t *texels) { return (uint32_t)p->drawn * 2654435761u ^ (p->reads >= 0 ? texels[p->reads] * 31u + 7u : 0u); }

/* Scenes as the GPU runs them: each stores every row it spans, tile by tile, so what its own draws sample of those rows is unknown. */
static int joins(void)
{
    enum { ROWS = GXM_MAP_ROWS, ALL = ROWS + 2, PASSES = 7 }; /* two targets are not maps */
    long saved = 0;
    for (int f = 0; f < FRAMES; f++) {
        uint32_t apart[ALL], stored[ALL];
        Pass pass[PASSES];
        GxmMapPass map[PASSES];
        const int count = 1 + below(PASSES), first = below(ROWS), inOrder = below(2);
        for (int t = 0; t < ALL; t++) apart[t] = stored[t] = (uint32_t)t + 1000u;
        for (int i = 0; i < count; i++) {
            const int t = below(8) == 0 ? ROWS + below(2) : inOrder ? (first + i) % ROWS : below(ROWS);
            pass[i] = (Pass){t, t < ROWS ? t : -1, f * PASSES + i, below(6) == 0 ? below(ALL) : -1};
            if (pass[i].reads == t) pass[i].reads = -1;
            map[i] = (GxmMapPass){pass[i].row, pass[i].reads >= 0 && pass[i].reads < ROWS ? 1u << pass[i].reads : 0u};
            apart[t] = leaves(&pass[i], apart);
        }
        for (int i = 0; i < count;) {
            int top = -2;
            const int joined = (int)gxm_maps_joined(&map[i], (unsigned)(count - i), &top);
            if (joined < 1 || joined > count - i || joined > GXM_MAPS_JOINED) return printf("frame %d: %d joined of %d\n", f, joined, count - i), 0;
            uint32_t tiles[ALL];
            for (int t = 0; t < ALL; t++) tiles[t] = 0xdeadu; /* a tile no draw reaches */
            for (int k = i; k < i + joined; k++) {
                if (joined > 1 && (pass[k].row < top || pass[k].row >= top + joined)) return printf("frame %d: row %d outside %d + %d\n", f, pass[k].row, top, joined), 0;
                const int own = joined > 1 && pass[k].reads >= top && pass[k].reads < top + joined;
                tiles[pass[k].target] = own ? 0xbadu : leaves(&pass[k], stored);
            }
            if (joined == 1) stored[pass[i].target] = tiles[pass[i].target];
            else for (int row = top; row < top + joined; row++) stored[row] = tiles[row];
            i += joined;
            saved += joined - 1;
        }
        if (memcmp(apart, stored, sizeof apart) != 0) return printf("frame %d: the joined scenes leave other maps\n", f), 0;
    }
    const GxmMapPass hall[5] = {{0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}}, turned[3] = {{4, 0}, {6, 0}, {5, 0}}, gap[2] = {{0, 0}, {2, 0}};
    int top[3];
    const unsigned n = gxm_maps_joined(hall, 5, &top[0]), m = gxm_maps_joined(turned, 3, &top[1]), g = gxm_maps_joined(gap, 2, &top[2]);
    if (n != 4 || top[0] != 0 || m != 3 || top[1] != 4 || g != 1) return printf("joined %u from %d, %u from %d, %u\n", n, top[0], m, top[1], g), 0;
    return saved > 0;
}

int main(void)
{
    srand(1);
    if (!skips() || !joins()) return 1;
    puts("maps: ok");
    return 0;
}
