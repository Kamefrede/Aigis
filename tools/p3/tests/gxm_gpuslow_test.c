/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_gpuslow_test.c -o gxm_gpuslow_test && ./gxm_gpuslow_test */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../../src/render/gxm/gpuslow.h"

int main(void)
{
    /* The bins' edges belong to the bin above; the budget itself is slow. */
    assert(gxm_gpu_bin(0.0) == 0u && gxm_gpu_bin(16.69) == 0u && gxm_gpu_bin(16.7) == 1u);
    assert(gxm_gpu_bin(33.29) == 1u && gxm_gpu_bin(GXM_GPU_SLOW_MS) == 2u && gxm_gpu_bin(66.7) == 5u && gxm_gpu_bin(500.0) == 5u);

    /* A boss-like run: the slow frames are the ones logged, and every frame is binned. */
    GxmGpuHist h = {0};
    const double ms[] = {12.0, 30.5, 33.29, 33.3, 37.7, 40.1, 54.5, 54.5, 80.25};
    int logged = 0;
    for (unsigned i = 0; i < sizeof ms / sizeof *ms; i++) logged += gxm_gpu_hist_add(&h, ms[i]);
    assert(logged == 6 && h.slow == 6u && h.frames == 9u && h.maxMs == 80.25);
    char line[256];
    gxm_gpu_hist_line(&h, line, sizeof line);
    const char *want = "p3gxm: gpuslow summary frames=9 slow=6 (>=33.3ms) max=80.25ms <16.7:1 16.7-33.3:2 33.3-40:2 40-50:1 50-66.7:2 >=66.7:1";
    if (strcmp(line, want) != 0) {
        printf("got  %s\nwant %s\n", line, want);
        return 1;
    }

    /* A short buffer truncates the line and stays inside it. */
    char shortLine[40];
    gxm_gpu_hist_line(&h, shortLine, sizeof shortLine);
    assert(strlen(shortLine) == sizeof shortLine - 1 && strncmp(shortLine, want, sizeof shortLine - 1) == 0);
    puts("gxm_gpuslow_test: ok");
    return 0;
}
