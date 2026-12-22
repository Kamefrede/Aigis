/* The cache of p4_fn_h2g_sig (src/platform/guest.c): one random sequence of words asked for functions, registrations, second addresses and aliases
 * runs in two processes forked from one state, with the caches on and off, and every answer must be the same. The functions outnumber the tables'
 * first capacity several times, so the tables grow on the way.
 *
 * Build and run (from the repository root), the fixed-base i386 build and the x86-64 one:
 *   clang -m32 -msse2 -DP4_GUEST_FIXED_BASE=0x98000000 -DP4_PC=1 -O1 -Iinclude -Isrc/platform tools/p3/tests/fn_word_cache_test.c src/platform/guest.c \
 *     src/platform/os/os_posix.c -o fn_word_cache_test && ./fn_word_cache_test
 *   clang -DP4_PC=1 -O1 -Iinclude -Isrc/platform tools/p3/tests/fn_word_cache_test.c src/platform/guest.c src/platform/os/os_posix.c -o t && ./t
 * Exit 0 = passes, 1 = a check failed, 77 = no 64-bit guest model in this build. */
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "p4pc/guest.h"

#ifndef P4_GUEST64
int main(void)
{
    return 77;
}
#else

enum { FUNCTIONS = 6000, IMAGE_FUNCTIONS = 3000, HOT = 40, ROUNDS = 30000, SEEDS = 30, SIGNATURES = 128, ANSWERS = ROUNDS * 3 };
static char signatures[SIGNATURES][8];              /* distinct strings: a function's own two share a slot now and then */
static char functions[FUNCTIONS][16];               /* only their addresses are used */

static uint32_t seed = 1;
static uint32_t rnd(uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }

static uint32_t new_word(uint32_t f, const char *sig)
{
    /* an adapter for each hot function at most: guest.c has 1,024 */
    const uint32_t word = p4_fn_h2g_sig(functions[f], sig);
    const void *const callee = f < HOT ? p4_fn_g2h_sig(word, P4_SIG_KNOWN | 1u << 8 | 3u) : p4_fn_g2h(word);
    return word * 31u ^ (uint32_t)(uintptr_t)callee ^ p4_fn_h2g_sig(NULL, sig);
}

static void play(uint32_t *answers)
{
    for (uint32_t round = 0; round < ROUNDS; round++) {
        const uint32_t reach = HOT + round / 5;     /* new functions keep arriving, so the tables grow while the hot ones are cached */
        const uint32_t f = rnd(3) ? rnd(HOT) : FUNCTIONS - 1 - rnd(reach < FUNCTIONS ? reach : FUNCTIONS);
        const char *const sig = signatures[rnd(SIGNATURES)];
        const uint32_t second_address = 0x00100000u + rnd(4000) * 8u;

        switch (rnd(100)) {
        case 0: p4_fn_register(second_address, functions[f]); break;
        case 1: p4_fn_register_sig(second_address, functions[f], sig); break;
        case 2: p4_fn_alias(second_address, functions[f]); break;
        default: break;
        }
        answers[3 * round] = new_word(f, sig);
        answers[3 * round + 1] = new_word(f, sig);
        answers[3 * round + 2] = 0;
        for (uint32_t hot = 0; hot < HOT; hot++) answers[3 * round + 2] = answers[3 * round + 2] * 31u + p4_fn_h2g(functions[hot]);
    }
}

int main(void)
{
    const size_t size = ANSWERS * sizeof(uint32_t);
    uint32_t *const answers = mmap(NULL, 2 * size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);

    if (answers == MAP_FAILED || p4_guest_init() != 0) {
        fprintf(stderr, "fn_word_cache_test: no memory\n");
        return 1;
    }
    for (uint32_t i = 0; i < SIGNATURES; i++)
        for (uint32_t c = 0; c < 1 + i % 5; c++) signatures[i][c] = (i * 37u >> c & 1u) ? 'p' : 'i';
    /* functions of the game's image have an address without a registration, so asking for their word inserts it */
    p4_guest_image = (uint8_t *)functions[FUNCTIONS - IMAGE_FUNCTIONS];
    p4_guest_image_size = IMAGE_FUNCTIONS * sizeof *functions;
    for (uint32_t run = 1; run <= SEEDS; run++) {
        for (int cached = 0; cached < 2; cached++) {
            const pid_t child = fork();
            int status;
            if (child == 0) {
                seed = run;
                p4_fn_cache_enable(cached);
                play(answers + (size_t)cached * ANSWERS);
                _exit(0);
            }
            if (child < 0 || waitpid(child, &status, 0) != child || status != 0) {
                fprintf(stderr, "fn_word_cache_test: FAIL the run with the caches %s\n", cached ? "on" : "off");
                return 1;
            }
        }
        for (uint32_t i = 0; i < ANSWERS; i++) {
            if (answers[i] != answers[ANSWERS + i]) {
                fprintf(stderr, "fn_word_cache_test: FAIL seed %u round %u.%u\n", (unsigned)run, (unsigned)i / 3, (unsigned)i % 3);
                return 1;
            }
        }
    }
    puts("fn_word_cache_test: all checks passed");
    return 0;
}
#endif
