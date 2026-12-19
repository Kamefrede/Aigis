/* The edge table of RenderWare's triangle stripifier (TriStripStripTris, func_003c70e0 in the mirrored P4 library; config/p4rw_fixes.txt
 * uses it in the stripifier's triangle table, func_003c67b0, in place of func_003c65b0's search of the edge list).
 *
 * func_003c67b0 gives each triangle its three edges (a, b) through func_003c65b0, which walks the edge list from its head for the first edge
 * stored as (b, a) without a second triangle (+8 == 0). That edge gets the triangle; when there is none, a new edge stored as (a, b) goes to the
 * head of the list. The walk is linear in the edges made so far: 2.7 M guest instructions on town flip 899 for 5,592 edges of 39 meshes.
 *
 * Here every edge put on the list also goes on a stack of its stored key, (a, b), in a hash table, and the edge that gets a second triangle
 * comes off its stack. The list starts empty (func_003c70e0 passes a fresh head), only func_003c65b0's create puts edges on it, the keys of an
 * edge never change and its +8 is only set by the binding, so a key's stack holds exactly the list's edges of that key still without a second
 * triangle, newest on top. The list is newest first, so the walk's first match is the top of the stack: p4_strip_edges_take returns the edge the
 * walk returns, and the pool allocations happen for the same edges in the same order. */
#include <stdint.h>
#include <stdlib.h>

#define SLOT_FREE (-2)
#define STACK_EMPTY (-1)

typedef struct {
    uint32_t key;
    int32_t top;
} Slot;

typedef struct {
    uint8_t *edge;
    int32_t below;
} Entry;

typedef struct {
    Slot *slots;
    uint32_t mask;
    Entry *entries;
    int32_t count;
} StripEdges;

static uint32_t edgeKey(uint32_t first, uint32_t second)
{
    return (first & 0xFFFFu) << 16 | (second & 0xFFFFu);
}

static Slot *findSlot(StripEdges *edges, uint32_t key)
{
    uint32_t at = (key * 0x9E3779B1u) & edges->mask;

    while (edges->slots[at].top != SLOT_FREE && edges->slots[at].key != key) {
        at = (at + 1u) & edges->mask;
    }
    return &edges->slots[at];
}

/* A table for the edges of `triangles` triangles (three each), or NULL when there is no memory for it: the caller then walks the list. */
void *p4_strip_edges_new(uint32_t triangles)
{
    uint32_t maxEdges = triangles * 3u;
    uint32_t slotCount = 16;
    StripEdges *edges;
    uint32_t i;

    if (triangles > 0x01000000u) {
        return NULL;
    }
    while (slotCount < maxEdges * 2u) {
        slotCount <<= 1;
    }
    edges = malloc(sizeof *edges + slotCount * sizeof(Slot) + maxEdges * sizeof(Entry));
    if (edges == NULL) {
        return NULL;
    }
    edges->slots = (Slot *)(edges + 1);
    edges->mask = slotCount - 1u;
    edges->entries = (Entry *)(edges->slots + slotCount);
    edges->count = 0;
    for (i = 0; i < slotCount; i++) {
        edges->slots[i].top = SLOT_FREE;
    }
    return edges;
}

/* The edge func_003c65b0's walk would bind for the triangle edge (a, b): the newest edge stored as (b, a) without a second triangle, taken off
 * its stack (the caller binds it). NULL when there is none (the caller makes the edge (a, b) and adds it). */
uint8_t *p4_strip_edges_take(void *table, uint32_t a, uint32_t b)
{
    StripEdges *edges = table;
    Slot *slot = findSlot(edges, edgeKey(b, a));
    Entry *entry;

    if (slot->top < 0) {
        return NULL;
    }
    entry = &edges->entries[slot->top];
    slot->top = entry->below;
    return entry->edge;
}

void p4_strip_edges_add(void *table, uint32_t a, uint32_t b, uint8_t *edge)
{
    StripEdges *edges = table;
    uint32_t key = edgeKey(a, b);
    Slot *slot = findSlot(edges, key);
    Entry *entry = &edges->entries[edges->count];

    if (slot->top == SLOT_FREE) {
        slot->key = key;
        slot->top = STACK_EMPTY;
    }
    entry->edge = edge;
    entry->below = slot->top;
    slot->top = edges->count;
    edges->count++;
}

void p4_strip_edges_free(void *table)
{
    free(table);
}
