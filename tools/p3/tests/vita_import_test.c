/* An import whose plugin is not loaded (src/platform/vita/import_vita.h), against the stub words read on a Vita and the ones Vita3K writes. A console without
 * kubridge used to crash in place of its message; a loaded plugin taken for a missing one would stop the game for everyone.
 *
 * Build and run (from the repository root):
 *   cc -O1 -Isrc/platform/vita tools/p3/tests/vita_import_test.c -o vita_import_test && ./vita_import_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdio.h>

#include "import_vita.h"

static const struct {
    const char *what;
    uint32_t stub[4];
    int missing;
} cases[] = {
    {"a Vita, not loaded", {0xe24fc008u, 0xe3a0f000u, 0xe1a00000u, 0}, 1},
    {"a Vita, loaded", {0xe300cc25u, 0xef000000u, 0xe12fff1eu, 0}, 0},
    {"a Vita, loaded, another id", {0xe300cb00u, 0xef000000u, 0xe12fff1eu, 0}, 0},
    {"Vita3K, its own function or none (svc 0; mov pc, lr; the id)", {0xef000000u, 0xe1a0f00eu, 0x2ef7c290u, 0}, 0},
    {"Vita3K, another module's function (movw, movt, bx ip)", {0xe300c001u, 0xe348c100u, 0xe12fff1cu, 0}, 0},
    {"VitaSDK's stub as linked, before any loader (the ids)", {0x00010000u, 0x6db9389bu, 0x2ef7c290u, 0xe320f000u}, 0},
    {"only the first word of a missing one", {0xe24fc008u, 0xe12fff1eu, 0xe1a00000u, 0}, 0},
};

int main(void)
{
    int fails = 0;

    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        if (p3vita_import_missing(cases[i].stub) != cases[i].missing) {
            fprintf(stderr, "vita_import_test: FAIL %s\n", cases[i].what);
            fails++;
        }
    }
    if (fails == 0) printf("vita_import_test: %u stubs passed\n", (unsigned)(sizeof cases / sizeof *cases));
    return fails != 0;
}
