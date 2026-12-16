/* The indirect-call adapters of the 64-bit model (src/platform/guest.c) convert only the parameters both signatures declare. mdlManager.c hands
 * `(void (*)(void))mdlFindFrameById` (a `ppp` function) to RwFrameForAllChildren, which calls it with two host pointers: the adapter bound for that `v`
 * call site must pass them through. Converting them anyway turned the guest-stack address 0x9a400cc0 into 0x32400cc0 in the fixed-base build (issue #22);
 * on x86-64 the 4 GB-aligned block hides it for pointers into the block, not for one outside it. A site that declares the parameters is still adapted.
 *
 * Build and run (from the repository root), the fixed-base i386 build and the x86-64 one:
 *   clang -m32 -msse2 -DP4_GUEST_FIXED_BASE=0x98000000 -DP4_PC=1 -O1 -Iinclude -Isrc/platform tools/p3/tests/fn_adapt_clamp_test.c src/platform/guest.c \
 *     src/platform/os/os_posix.c -o fn_adapt_clamp_test && ./fn_adapt_clamp_test
 *   clang -DP4_PC=1 -O1 -Iinclude -Isrc/platform tools/p3/tests/fn_adapt_clamp_test.c src/platform/guest.c src/platform/os/os_posix.c -o t && ./t
 * Exit 0 = passes, 1 = a check failed, 77 = no 64-bit guest model in this build (the identity i386 build has no adapters). */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "p4pc/guest.h"

#ifndef P4_GUEST64
int main(void)
{
    return 77;
}
#else

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "fn_adapt_clamp_test: FAIL %s (line %d)\n", #c, __LINE__); fails++; } } while (0)

static void *seen_frame, *seen_data;

/* mdlFindFrameById's shape: `ppp` (a null result keeps the result conversion out of the way) */
static void *find_frame(void *frame, void *data)
{
    seen_frame = frame;
    seen_data = data;
    return NULL;
}

static int32_t outside_block;

int main(void)
{
    if (p4_guest_init() != 0) {
        fprintf(stderr, "fn_adapt_clamp_test: no guest block\n");
        return 1;
    }
    void *frame = p4_guest_base + 0x01800000u;
    void *data = p4_guest_base + P4_GUEST_STACKS + 0x400cc0u;

    void *(*undeclared)(void *, void *) = (void *(*)(void *, void *))p4_fn_adapt(find_frame, "ppp", "v");
    CHECK((void *)undeclared != (void *)find_frame);
    undeclared(frame, data);
    CHECK(seen_frame == frame);
    CHECK(seen_data == data);
    undeclared(&outside_block, data);
    CHECK(seen_frame == &outside_block);

    void *(*declared)(uint32_t, uint32_t) = (void *(*)(uint32_t, uint32_t))p4_fn_adapt(find_frame, "ppp", "pii");
    declared(p4_h2g(frame), p4_h2g(data));
    CHECK(seen_frame == frame);
    CHECK(seen_data == data);

    if (fails) return 1;
    printf("fn_adapt_clamp_test: ok\n");
    return 0;
}
#endif
