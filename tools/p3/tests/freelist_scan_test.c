/* The search for a free entry in _rwFreeListAllocReal (RenderWare's fixed-size pools) as the port builds it against the original's: random entry maps of
 * one block, nearly full ones mostly, must give the same entry and the same map. Built by fix_rows_test.py, which writes retail.inc and port.inc: the
 * body of the loop over the map's bytes. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t RwUInt8;
typedef uint32_t RwUInt32;

enum { MAP_BYTES = 40, ROUNDS = 2000000 };

/* `entries` can be fewer than the map has bits: the last byte's spare bits stay clear and are never handed out */
#define SEARCH(name)                                                             \
    static uint8_t *name(RwUInt8 *heap, RwUInt32 heapEntries, RwUInt32 checkEntries) \
    {                                                                            \
        RwUInt8 heapElement, mask;                                               \
        RwUInt8 *freeEntry = NULL;                                               \
        RwUInt32 i, j;                                                           \
        for (i = 0; i < heapEntries; i++)                                        \
        {

SEARCH(retail_search)
#include "retail.inc"
            else
            {
                checkEntries -= 8;
            }
            if (NULL != freeEntry)
                break;
        }
        return freeEntry;
    }

SEARCH(port_search)
#include "port.inc"
            else
            {
                checkEntries -= 8;
            }
            if (NULL != freeEntry)
                break;
        }
        return freeEntry;
    }

static uint32_t seed = 1;
static uint32_t rnd(uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }

int main(void)
{
    static _Alignas(4) uint8_t retail_map[MAP_BYTES + 8], port_map[MAP_BYTES + 8];
    unsigned full = 0;

    for (uint32_t round = 0; round < ROUNDS; round++) {
        const uint32_t entries = 1 + rnd(MAP_BYTES * 8), bytes = (entries + 7) / 8, holes = rnd(4);
        for (uint32_t i = 0; i < sizeof retail_map; i++) retail_map[i] = rnd(3) ? 0xff : 0;     /* the bytes after the map are the first entry's */
        memset(retail_map, 0, bytes);
        for (uint32_t entry = 0; entry < entries; entry++) retail_map[entry / 8] |= (uint8_t)(0x80 >> entry % 8);
        for (uint32_t hole = 0; hole < holes; hole++) {
            const uint32_t entry = rnd(entries);
            retail_map[entry / 8] &= (uint8_t)~(0x80 >> entry % 8);
        }
        memcpy(port_map, retail_map, sizeof port_map);
        const uint8_t *const want = retail_search(retail_map, bytes, entries), *const got = port_search(port_map, bytes, entries);
        full += want == NULL;
        if ((want == NULL) != (got == NULL) || (want != NULL && want - retail_map != got - port_map) || memcmp(retail_map, port_map, sizeof port_map) != 0) {
            fprintf(stderr, "freelist_scan_test: FAIL round %u, %u entries: %d, not %d\n", (unsigned)round, (unsigned)entries,
                    got ? (int)(got - port_map) : -1, want ? (int)(want - retail_map) : -1);
            return 1;
        }
    }
    if (full == 0 || full == ROUNDS) return 1;
    puts("freelist_scan_test: all checks passed");
    return 0;
}
