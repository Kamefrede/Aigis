/* Whether the plugin behind an import is loaded: read from the import's stub, before the call. */
#ifndef P4PC_VITA_IMPORT_VITA_H
#define P4PC_VITA_IMPORT_VITA_H

#include <stdint.h>

/* 1 when a call of `stub` (the imported function's address) would jump to address 0. The Vita's loader writes a stub's first words, weak and strong alike
 * (measured on hardware, 2026-12-25):
 *   not loaded: e24fc008 e3a0f000 e1a00000 (sub ip, pc, #8; mov pc, #0; nop)
 *   loaded:     e300cc25 ef000000 e12fff1e (movw ip, #n; svc 0; bx lr)
 * Only the first is matched, and whole: code that starts so can do nothing but jump to 0, so a loaded plugin is never taken for a missing one, whatever another
 * loader writes. An unknown stub counts as loaded, because the other mistake would stop the game for everyone. Vita3K's stubs (svc 0; mov pc, lr; the id) are
 * the same for both cases, and its missing functions answer 0: the caller still looks at the answer. */
static inline int p3vita_import_missing(const uint32_t *stub)
{
    return stub[0] == 0xe24fc008u && stub[1] == 0xe3a0f000u;
}

#endif
