/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_indices_test.c -o gxm_indices_test && ./gxm_indices_test */
#include <assert.h>
#include <stdio.h>
#include "../../../src/render/gxm/indices.h"

static uint32_t sSeed = 1;
static uint32_t pick(uint32_t n)
{
    sSeed = sSeed * 1664525u + 1013904223u;
    return (uint32_t)(((uint64_t)sSeed * n) >> 32);
}

/* Tipsify as gxm_tipsify must match it, triangle for triangle: over the whole geometry's vertices, every emitted vertex on the stack. */
static void reference(const uint16_t *tri, uint32_t count, uint32_t vertexCount, uint16_t *out)
{
    const uint32_t corners = count * 3u, cache = GXM_VERTEX_CACHE;
    uint32_t *live = calloc(vertexCount, sizeof *live), *start = malloc((vertexCount + 1u) * sizeof *start);
    uint32_t *adjacent = malloc(corners * sizeof *adjacent), *stamp = calloc(vertexCount, sizeof *stamp);
    uint16_t *dead = malloc(corners * sizeof *dead);
    uint8_t *emitted = calloc(count, 1);
    for (uint32_t i = 0; i < corners; i++) live[tri[i]]++;
    start[0] = 0;
    for (uint32_t v = 0; v < vertexCount; v++) start[v + 1] = start[v] + live[v];
    for (uint32_t i = 0; i < corners; i++) adjacent[start[tri[i]] + stamp[tri[i]]++] = i / 3u;
    memset(stamp, 0, vertexCount * sizeof *stamp);
    uint32_t written = 0, top = 0, cursor = 0, now = cache + 1u;
    int32_t fan = tri[0];
    while (fan >= 0) {
        const uint32_t first = top;
        for (uint32_t a = start[fan]; a < start[fan + 1]; a++) {
            const uint32_t t = adjacent[a];
            if (emitted[t]) continue;
            emitted[t] = 1;
            for (uint32_t k = 0; k < 3; k++) {
                const uint16_t v = tri[t * 3u + k];
                out[written++] = v;
                dead[top++] = v;
                live[v]--;
                if (now - stamp[v] > cache) stamp[v] = now++;
            }
        }
        fan = -1;
        int64_t best = -1;
        for (uint32_t i = first; i < top; i++) {
            const uint16_t v = dead[i];
            if (live[v] == 0) continue;
            const uint32_t age = now - stamp[v];
            const int64_t priority = age + 2u * live[v] <= cache ? age : 0;
            if (priority > best) best = priority, fan = v;
        }
        while (fan < 0 && top > 0) {
            const uint16_t v = dead[--top];
            if (live[v] > 0) fan = v;
        }
        while (fan < 0 && cursor < count) {
            if (!emitted[cursor]) fan = tri[cursor * 3u];
            else cursor++;
        }
    }
    assert(written == corners);
    free(live), free(start), free(adjacent), free(stamp), free(dead), free(emitted);
}

static void check_tipsify(const uint16_t *tri, uint32_t count, uint32_t vertexCount)
{
    uint16_t *want = malloc(count * 3u * sizeof *want), *got = malloc(count * 3u * sizeof *got);
    reference(tri, count, vertexCount, want);
    gxm_tipsify(tri, count, got);
    assert(memcmp(want, got, count * 3u * sizeof *want) == 0);
    free(want), free(got);
}

/* The buckets' ends against a count of each material's triangles, in order or not. */
static void check_order(void)
{
    for (uint32_t round = 0; round < 4000; round++) {
        static uint16_t tri[300 * 4];
        const uint32_t count = 1u + pick(300), materials = 1u + pick(5);
        uint32_t end[6], want[6] = {0}, material = 0, inOrder = 1;
        for (uint32_t t = 0; t < count; t++) {
            if (pick(20) == 0 && material < materials) material++;
            const uint32_t stray = round % 3u == 0 && pick(100) == 0 ? pick(materials) : material;
            tri[t * 4] = tri[t * 4 + 1] = tri[t * 4 + 2] = (uint16_t)pick(50), tri[t * 4 + 3] = (uint16_t)stray;
            inOrder &= t == 0 || tri[t * 4 - 1] <= stray;
            for (uint32_t b = stray; b <= materials; b++) want[b] += 3;
        }
        assert(gxm_buckets_in_order(tri, count, materials, 50, end) == (int)inOrder);
        assert(!inOrder || memcmp(end, want, (materials + 1u) * sizeof *end) == 0);
    }
}

/* A wall as town's: triangles of three alphas each, solid when all three are 254 or 255. */
static void check_solid(void)
{
    static uint16_t tri[600 * 3], out[600 * 3];
    static uint8_t prelit[1800 * 4];
    const uint8_t alphas[] = {255, 255, 255, 255, 254, 253, 128, 0};
    uint32_t mixed = 0;
    for (uint32_t round = 0; round < 4000; round++) {
        const uint32_t count = 1u + pick(40), vertices = 3u + pick(60), few = round % 4u == 0 ? 4u : 8u;
        for (uint32_t v = 0; v < vertices; v++) {
            prelit[v * 4] = prelit[v * 4 + 1] = prelit[v * 4 + 2] = (uint8_t)pick(256);
            prelit[v * 4 + 3] = alphas[pick(few)];
        }
        for (uint32_t i = 0; i < count * 3u; i++) tri[i] = (uint16_t)pick(vertices);
        uint8_t range[4], spans[4] = {0};
        const GxmBucketAlpha a = gxm_bucket_colours(tri, count, 0, vertices - 1u, prelit, range), alone = gxm_bucket_colours(tri, count, 0, vertices - 1u, prelit, NULL);
        assert(memcmp(&a, &alone, sizeof a) == 0);
        for (uint32_t i = 0; i < count * 3u; i++)
            for (uint32_t k = i / 3u * 3u, c = 0; c < 12u; c++) {
                const int apart = prelit[tri[i] * 4u + c % 4u] - prelit[tri[k + c / 4u] * 4u + c % 4u];
                if (apart > spans[c % 4u]) spans[c % 4u] = (uint8_t)apart;
            }
        assert(memcmp(range, spans, sizeof range) == 0);
        uint32_t solid = 0, least = 255, most = 0, othersMost = 0;
        for (uint32_t t = 0; t < count; t++) {
            uint32_t low = 255, high = 0;
            for (uint32_t k = 0; k < 3; k++) {
                const uint32_t alpha = prelit[tri[t * 3u + k] * 4u + 3u];
                if (alpha < low) low = alpha;
                if (alpha > high) high = alpha;
            }
            if (low >= 254) low = high = 255; /* taken as 1 */
            solid += low == 255;
            if (low < least) least = low;
            if (high > most) most = high;
            if (low < 254 && high > othersMost) othersMost = high;
        }
        assert(a.solid == solid && a.least == least && a.most == most && a.mixed == (solid > 0 && solid < count));
        assert(gxm_reorderable(&a, count) == (solid > 0 ? solid : count));
        if (!a.mixed) continue;
        mixed++;
        assert(a.othersMost == othersMost);
        gxm_solid_first(tri, count, prelit, a.solid, out);
        /* each part holds its triangles, whole and in their order */
        uint32_t s = 0, o = a.solid;
        for (uint32_t t = 0; t < count; t++) {
            const uint16_t *v = tri + t * 3u;
            const int isSolid = prelit[v[0] * 4u + 3u] >= 254 && prelit[v[1] * 4u + 3u] >= 254 && prelit[v[2] * 4u + 3u] >= 254;
            assert(memcmp(out + (isSolid ? s++ : o++) * 3u, v, 3 * sizeof *v) == 0);
        }
        assert(s == a.solid && o == count);
    }
    assert(mixed > 1000);
    const GxmBucketAlpha none = gxm_bucket_colours(tri, 7, 0, 0, NULL, NULL);
    const uint8_t faded[12] = {[3] = 90, [7] = 200, [11] = 254};
    const GxmBucketAlpha noSolid = gxm_bucket_colours((const uint16_t[6]){0, 1, 2, 2, 1, 0}, 2, 0, 2, faded, NULL);
    assert(noSolid.solid == 0 && !noSolid.mixed && gxm_reorderable(&noSolid, 2) == 2 && gxm_reorderable(&none, 7) == 7);
    assert(none.least == 255 && none.most == 255 && !none.mixed && none.solid == 7);
}

int main(void)
{
    check_solid();
    check_order();
    static uint16_t tri[3000 * 3], list[3000 * 4], out[3000 * 3];
    for (int round = 0; round < 4000; round++) {
        /* A soup of any indices (degenerate triangles too), or a grid, whose vertices are shared as a mesh's are. */
        const uint32_t base = pick(2) ? pick(65536u - 1100u) : 0;
        uint32_t count = 0, vertices;
        if (round % 2 == 0) {
            count = 1u + pick(200);
            vertices = 1u + pick(120);
            for (uint32_t i = 0; i < count * 3u; i++) tri[i] = (uint16_t)(base + pick(vertices));
        } else {
            const uint32_t w = 1u + pick(30), h = 1u + pick(30);
            vertices = (w + 1u) * (h + 1u);
            for (uint32_t y = 0; y < h; y++)
                for (uint32_t x = 0; x < w; x++) {
                    const uint32_t a = base + y * (w + 1u) + x, b = a + w + 1u;
                    const uint16_t quad[6] = {(uint16_t)a, (uint16_t)b, (uint16_t)(a + 1u), (uint16_t)(a + 1u), (uint16_t)b, (uint16_t)(b + 1u)};
                    memcpy(tri + count * 3u, quad, sizeof quad);
                    count += 2;
                }
        }
        check_tipsify(tri, count, base + vertices);
    }
    const uint16_t ends[6] = {0, 65535, 0, 65535, 0, 65535};
    check_tipsify(ends, 2, 65536);

    /* Buckets: triangles in material order, some material numbers past the materials (0xffff is RW's -1). */
    unsigned inOrder = 0, turnedDown = 0;
    for (int round = 0; round < 20000; round++) {
        const uint32_t count = pick(60), materials = pick(6), vertices = 1u + pick(500);
        uint32_t end[7], want[7] = {0}, material = 0;
        for (uint32_t t = 0; t < count; t++) {
            for (uint32_t k = 0; k < 3; k++) list[t * 4u + k] = (uint16_t)pick(vertices);
            if (material < materials && pick(8) == 0) material += 1u + pick(2);
            list[t * 4u + 3u] = (uint16_t)(material < materials ? material : pick(2) ? 0xffffu : materials + pick(3));
        }
        if (count > 0 && pick(4) == 0) list[pick(count) * 4u + 3u] = (uint16_t)pick(materials + 1u);
        if (count > 0 && pick(8) == 0) list[pick(count) * 4u + pick(3)] = (uint16_t)(vertices + pick(3));
        int ordered = 1;
        uint32_t before = 0;
        for (uint32_t t = 0; t < count; t++) {
            const uint32_t m = list[t * 4u + 3u], bucket = m < materials ? m : materials;
            for (uint32_t k = 0; k < 3; k++) ordered &= list[t * 4u + k] < vertices;
            ordered &= bucket >= before;
            before = bucket;
            for (uint32_t b = bucket; b <= materials; b++) want[b] += 3;
        }
        assert(gxm_buckets_in_order(list, count, materials, vertices, end) == ordered);
        if (!ordered) {
            turnedDown++;
            continue;
        }
        inOrder++;
        assert(memcmp(end, want, (materials + 1u) * sizeof *end) == 0);
        gxm_triangle_indices(list, count, out);
        for (uint32_t i = 0; i < count * 3u; i++) assert(out[i] == list[i / 3u * 4u + i % 3u]);
    }
    assert(inOrder > 1000 && turnedDown > 1000);
    printf("gxm_indices_test: ok, %u geometries in order, %u not\n", inOrder, turnedDown);
    return 0;
}
