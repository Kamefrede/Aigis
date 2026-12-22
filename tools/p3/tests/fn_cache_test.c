/* The cache of p4_fn_g2h_sig (src/platform/guest.c): random lookups of known, unknown and null guest code addresses through several call-site
 * signatures, with functions registered and replaced in between, must answer what the uncached p4_fn_adapt answers for the function that
 * is registered at that moment.
 *
 * Build and run (from the repository root), the fixed-base i386 build and the x86-64 one:
 *   clang -m32 -msse2 -DP4_GUEST_FIXED_BASE=0x98000000 -DP4_PC=1 -O1 -Iinclude -Isrc/platform tools/p3/tests/fn_cache_test.c src/platform/guest.c \
 *     src/platform/os/os_posix.c -o fn_cache_test && ./fn_cache_test
 *   clang -DP4_PC=1 -O1 -Iinclude -Isrc/platform tools/p3/tests/fn_cache_test.c src/platform/guest.c src/platform/os/os_posix.c -o t && ./t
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

/* Every signature of one to six pointers and integers: enough for two of one address to share a slot. Four functions keep the adapters
 * (one for each function and signature) under guest.c's 1,024. */
enum { FUNCTIONS = 4, ADDRESSES = 3000, ROUNDS = 4000000, SIGNATURES = 252 };
static char signatures[SIGNATURES][8];
static uint32_t numeric[SIGNATURES];
static char functions[FUNCTIONS][16];               /* only their addresses are used */
static int registered[ADDRESSES];                   /* 1 + the function at the address, 0 for none */

static uint32_t seed = 1;
static uint32_t rnd(uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }
static uint32_t address_of(uint32_t index) { return 0x00100000u + index * 0x40u + (index & 7u) * 8u; }

int main(void)
{
    if (p4_guest_init() != 0) {
        fprintf(stderr, "fn_cache_test: no guest block\n");
        return 1;
    }
    for (uint32_t n = 1, count = 0; n <= 6; n++) {
        for (uint32_t pointers = 0; pointers < 2u << n; pointers++, count++) {
            numeric[count] = P4_SIG_KNOWN | n << 8 | pointers;
            for (uint32_t i = 0; i <= n; i++) signatures[count][i] = (pointers >> i & 1u) ? 'p' : 'i';
        }
    }
    for (uint32_t round = 0; round < ROUNDS; round++) {
        /* a few hot addresses, so that most lookups hit, among many that share their slots */
        const uint32_t at = rnd(4) ? rnd(64) : rnd(ADDRESSES), site = rnd(SIGNATURES);
        if (rnd(500) == 0) {
            const uint32_t f = rnd(FUNCTIONS);
            p4_fn_register_sig(address_of(at), functions[f], signatures[f * 37 % SIGNATURES]);
            registered[at] = (int)f + 1;
            continue;
        }
        const void *got = p4_fn_g2h_sig(address_of(at), numeric[site]), *want;
        if (registered[at] != 0) {
            const uint32_t f = (uint32_t)registered[at] - 1;
            want = p4_fn_adapt(functions[f], signatures[f * 37 % SIGNATURES], signatures[site]);
        } else {
            want = p4_fn_g2h(address_of(at));
        }
        if (got != want || p4_fn_g2h_sig(0, numeric[site]) != NULL || p4_fn_g2h_sig(0, 0) != NULL) {
            fprintf(stderr, "fn_cache_test: FAIL round %u address %08x site %s: %p, not %p\n", (unsigned)round, (unsigned)address_of(at), signatures[site], got, want);
            return 1;
        }
    }
    puts("fn_cache_test: all checks passed");
    return 0;
}
#endif
