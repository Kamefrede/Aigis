/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_reads_test.c -lm -o gxm_reads_test && ./gxm_reads_test
 * cover.h gxm_reads_add: the boxes a draw writing alpha alone is drawn over hold every pixel read, in whole tiles, and no wide gap. */
#include <assert.h>
#include <stdio.h>
#include "../../../src/render/gxm/cover.h"

static int area(const uint16_t b[4]) { return (b[2] - b[0]) * (b[3] - b[1]); }

static int total(const GxmReads *r)
{
    int sum = 0;
    for (unsigned i = 0; i < r->count; i++) sum += area(r->box[i]);
    return sum;
}

static int holds(const GxmReads *r, const uint16_t b[4])
{
    static uint8_t tile[17][30];
    memset(tile, 0, sizeof tile);
    for (unsigned i = 0; i < r->count; i++)
        for (int y = r->box[i][1] / 32; y < r->box[i][3] / 32; y++)
            for (int x = r->box[i][0] / 32; x < r->box[i][2] / 32; x++) tile[y][x] = 1;
    for (int y = b[1]; y < b[3]; y++)
        for (int x = b[0]; x < b[2]; x++)
            if (!tile[y / 32][x / 32]) return 0;
    return 1;
}

int main(void)
{
    /* blocks-5080's three shadows: a union of 960 x 338 pixels, 324,480 of them. */
    const uint16_t shadows[][4] = {{420, 206, 474, 280}, {481, 303, 841, 359}, {862, 339, 960, 357}, {692, 311, 933, 342}, {0, 351, 374, 544}, {0, 474, 141, 544}};
    GxmReads r = {.count = 0};
    for (unsigned i = 0; i < 6; i++) gxm_reads_add(&r, shadows[i]);
    for (unsigned i = 0; i < 6; i++) assert(holds(&r, shadows[i]));
    assert(r.count == 3 && total(&r) < 150000);

    /* Nothing to read, and a box of one pixel. */
    r.count = 0;
    gxm_reads_add(&r, (const uint16_t[4]){40, 40, 40, 90});
    gxm_reads_add(&r, (const uint16_t[4]){40, 40, 90, 40});
    assert(r.count == 0);
    gxm_reads_add(&r, (const uint16_t[4]){95, 31, 96, 32});
    assert(r.count == 1 && r.box[0][0] == 64 && r.box[0][1] == 0 && r.box[0][2] == 96 && r.box[0][3] == 32);

    /* Neighbours a tile apart are one draw; two in opposite corners are two; one across both joins them. */
    gxm_reads_add(&r, (const uint16_t[4]){130, 2, 150, 20});
    assert(r.count == 1 && r.box[0][2] == 160);
    gxm_reads_add(&r, (const uint16_t[4]){900, 500, 960, 544});
    assert(r.count == 2 && total(&r) == 96 * 32 + 64 * 64);
    gxm_reads_add(&r, (const uint16_t[4]){0, 0, 960, 544});
    assert(r.count == 1 && area(r.box[0]) == 960 * 544);

    /* Random sets: every pixel held, whole tiles, never more than GXM_READS boxes nor more pixels than the union. */
    unsigned seed = 1, full = 0;
    for (int run = 0; run < 3000; run++) {
        uint16_t added[24][4], whole[4] = {960, 544, 0, 0};
        const unsigned count = 1 + run % 24;
        r.count = 0;
        for (unsigned i = 0; i < count; i++) {
            for (int k = 0; k < 2; k++) {
                seed = seed * 1103515245u + 12345u;
                const unsigned size = k == 0 ? 960 : 544, at = (seed >> 8) % size;
                seed = seed * 1103515245u + 12345u;
                const unsigned end = at + 1 + (seed >> 8) % 60;
                added[i][k] = (uint16_t)at;
                added[i][k + 2] = (uint16_t)(end < size ? end : size);
                if (at / 32 * 32 < whole[k]) whole[k] = (uint16_t)(at / 32 * 32);
                if ((added[i][k + 2] + 31) / 32 * 32 > whole[k + 2]) whole[k + 2] = (uint16_t)((added[i][k + 2] + 31) / 32 * 32);
            }
            gxm_reads_add(&r, added[i]);
            assert(r.count <= GXM_READS);
            full += r.count == GXM_READS;
        }
        for (unsigned i = 0; i < count; i++) assert(holds(&r, added[i]));
        for (unsigned i = 0; i < r.count; i++)
            for (int k = 0; k < 4; k++) assert(r.box[i][k] % 32 == 0);
        assert(r.count > 1 || total(&r) <= area(whole));
    }
    assert(full > 100);
    puts("gxm_reads_test: ok");
    return 0;
}
