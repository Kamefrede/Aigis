/* ring.h: a frame's copies in its ring, the ones that do not fit refused, and an Im draw's copy cut to the vertices its indices name.
 *   cc -std=c11 -fsanitize=address,undefined tools/p3/tests/gxm_ring_test.c -o test && ./test */
#include <stdio.h>
#include <string.h>

#include "../../../src/render/gxm/ring.h"

static int sFailed;
static void check(int ok, const char *what)
{
    if (ok) return;
    printf("FAIL %s\n", what);
    sFailed = 1;
}

/* A frame that needs more than its ring: every copy given lies inside it and apart from the others, and what is refused takes nothing. */
static void test_full_frame(void)
{
    enum { SIZE = 256 };
    static _Alignas(16) uint8_t memory[SIZE + 64];
    static const uint32_t ask[] = {40, 100, 200, 60, 1, 17, 16};
    static const uint32_t at[] = {0, 48, 0, 160, 224, 0, 240};
    static const int fits[] = {1, 1, 0, 1, 1, 0, 1};
    uint32_t used = 0;
    memset(memory, 0xee, sizeof memory);
    for (unsigned i = 0; i < sizeof ask / sizeof *ask; i++) {
        const uint32_t before = used;
        uint8_t *copy = gxm_ring_reserve(memory, SIZE, &used, ask[i]);
        check((copy != NULL) == fits[i], "a copy fits exactly when the ring has room for it");
        check(copy == NULL || copy == memory + at[i], "a copy starts at the next 16 bytes");
        check(copy != NULL || used == before, "a refused copy takes nothing, so a smaller one after it fits");
        if (copy != NULL) memset(copy, (int)i, ask[i]);
    }
    check(used == SIZE, "the ring fills to its last byte");
    check(gxm_ring_reserve(memory, SIZE, &used, 1) == NULL, "a full ring refuses a byte");
    for (unsigned i = 0; i < 64; i++) check(memory[SIZE + i] == 0xee, "nothing is written past the ring");
    check(memory[0] == 0 && memory[39] == 0 && memory[48] == 1 && memory[147] == 1 && memory[160] == 3 && memory[224] == 4 && memory[240] == 6, "the copies stay apart");

    used = 16;
    check(gxm_ring_reserve(memory, SIZE, &used, UINT32_MAX) == NULL && used == 16, "a size whose rounding wraps is refused");
    check(gxm_ring_reserve(memory, SIZE, &used, UINT32_MAX - 15u) == NULL && used == 16, "a size past any ring is refused");
}

/* A long list of which a few triangles show: the copy holds the vertices they name and nothing else, and they draw the same ones. */
static void test_named_vertices(void)
{
    static const uint16_t shown[] = {907, 905, 912, 912, 905, 910};
    enum { COUNT = sizeof shown / sizeof *shown };
    uint16_t own[COUNT];
    const GxmVertexSpan span = gxm_vertex_span(shown, COUNT);
    check(span.first == 905 && span.count == 8, "the span is the lowest index to the highest");
    gxm_span_indices(own, shown, COUNT, span);
    for (int i = 0; i < COUNT; i++) {
        check(own[i] < span.count, "an index stays inside the copy");
        check(own[i] + span.first == shown[i], "an index names the vertex it named");
    }
    const uint16_t ends[] = {0, 65535};
    const GxmVertexSpan all = gxm_vertex_span(ends, 2), none = gxm_vertex_span(NULL, 0), one = gxm_vertex_span(ends + 1, 1);
    check(all.first == 0 && all.count == 65536, "a list may name every vertex");
    check(none.count == 0, "no index names no vertex");
    check(one.first == 65535 && one.count == 1, "one index names one vertex");
}

int main(void)
{
    test_full_frame();
    test_named_vertices();
    if (!sFailed) puts("gxm_ring_test: ok");
    return sFailed;
}
