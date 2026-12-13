/* clang -std=c11 -O2 -ffp-contract=off tools/p3/tests/skin_dirty_test.c -o skin_dirty_test */
#include <assert.h>
#include <stdio.h>
#include "../../../src/render/p4gl_skin.h"

int main(void)
{
#if P4GL_SKIN_SIMD
    static float bind[256 * 16], nodes[256 * 16], reference[256][16], result[256][16];
    uint8_t *bytes = (uint8_t *)reference;

    for (int i = 0; i < 256 * 16; ++i) {
        bind[i] = (float)((i * 13) % 23 - 11) / 7;
        nodes[i] = (float)((i * 3) % 13 - 6) / 5;
    }
    p4gl_skin_bones_scalar(bind, nodes, 256, reference);
    assert(!p4gl_skin_write_bones(bind, nodes, 256, result, bytes));
    assert(!memcmp(result, reference, sizeof result));

    /* Every byte, including the sign of a zero, affects the dirty flag. A
     * smaller draw only inspects its used prefix, not the tail of the UBO. */
    for (size_t i = 0; i < sizeof reference; ++i) {
        const int used = (int)(i / 64);
        bytes[i] ^= 0x80;
        assert(!p4gl_skin_write_bones(bind, nodes, used, result, bytes));
        assert(p4gl_skin_write_bones(bind, nodes, used + 1, result, bytes));
        bytes[i] ^= 0x80;
    }
    nodes[15 * 16 + 12] += 1;
    assert(p4gl_skin_write_bones(bind, nodes, 16, result, bytes));
    p4gl_skin_bones_scalar(bind, nodes, 16, reference);
    assert(!memcmp(result, reference, 16 * 64));
    assert(!p4gl_skin_write_bones(bind, nodes, 16, result, bytes));
    puts("skin dirty: scalar bits, all 16384 byte mutations, prefix and in-place update passed");
#else
    puts("skin dirty: no SIMD on this build");
#endif
    return 0;
}
