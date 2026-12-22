/* When a mesh bucket is reordered (indices.h gxm_reorder), as gxm.c bucket_indices and p3gxm_live_frame drive it, against a GPU that reads a
 * frame's indices two frames after they were submitted and spans that are used again once freed.
 * cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_reorder_test.c -o gxm_reorder_test && ./gxm_reorder_test
 * gxm_reorder_broken.sh runs it on indices.h with a fault put in; each must fail. */
#include <stdio.h>
#include "../../../src/render/gxm/indices.h"

#define CHECK(ok, ...) do { if (!(ok)) { printf("line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); exit(1); } } while (0)

enum { SLOTS = 40, BUCKETS = 4, MOST = 2000, IN_FLIGHT = 2, DRAWS = 4096, SPANS = 4096 };

static uint32_t sSeed = 1;
static uint32_t pick(uint32_t n)
{
    sSeed = sSeed * 1664525u + 1013904223u;
    return (uint32_t)(((uint64_t)sSeed * n) >> 32);
}

/* ---- The index pool: a freed span is overwritten and handed out again once no frame in flight can read it. ---- */
static struct { uint16_t *at; uint32_t indices, freed; int used; } sSpan[SPANS];
static unsigned sSpans, sFrame;
static int sNoRoom;

static uint16_t *span(uint32_t indices)
{
    if (sNoRoom) return NULL;
    unsigned s = 0;
    while (s < sSpans && (sSpan[s].used || sSpan[s].indices < indices || sFrame < sSpan[s].freed + IN_FLIGHT)) s++;
    if (s == sSpans) {
        CHECK(sSpans < SPANS, "out of spans");
        sSpan[s].at = malloc(indices * sizeof(uint16_t));
        sSpan[s].indices = indices;
        sSpans++;
    }
    sSpan[s].used = 1;
    return sSpan[s].at;
}

static void span_free(uint16_t *at)
{
    if (at == NULL) return;
    unsigned s = 0;
    while (s < sSpans && sSpan[s].at != at) s++;
    CHECK(s < sSpans && sSpan[s].used, "a span freed that is not in use");
    sSpan[s].used = 0;
    sSpan[s].freed = sFrame;
}

/* ---- The geometries. ---- */
typedef struct {
    int live;
    uint32_t triangles[BUCKETS];
    uint16_t *recorded[BUCKETS];
    GxmBucketOrder order[BUCKETS];
    unsigned reorders[BUCKETS], drawnFrames[BUCKETS], lastDrawn[BUCKETS];
} Mesh;
static Mesh sMesh[SLOTS];
static GxmReorderQueue sQueue;
static uint32_t sSpent;      /* the triangles the pass at hand reordered */
static uint32_t sLaid;       /* the triangles the frame at hand laid out */
static unsigned sReorders;

static void write(int slot, uint32_t material, uint32_t triangles, uint16_t *out)
{
    Mesh *m = &sMesh[slot];
    CHECK(m->live && material < BUCKETS && m->triangles[material] == triangles, "slot %d bucket %u reordered after it went", slot, material);
    CHECK(++m->reorders[material] == 1, "slot %d bucket %u reordered twice", slot, material);
    CHECK(m->drawnFrames[material] >= 2 && m->lastDrawn[material] == sFrame, "slot %d bucket %u reordered with no second frame", slot, material);
    gxm_tipsify(m->recorded[material], triangles, out);
    sSpent += triangles;
    sReorders++;
}

static void mesh_make(int slot, uint32_t most)
{
    Mesh *m = &sMesh[slot];
    memset(m, 0, sizeof *m);
    m->live = 1;
    for (int b = 0; b < BUCKETS; b++) {
        const uint32_t n = m->triangles[b] = 1u + pick(most);
        m->recorded[b] = malloc(n * 3u * sizeof(uint16_t));
        for (uint32_t i = 0; i < n * 3u; i++) m->recorded[b][i] = (uint16_t)pick(n / 2u + 3u);
    }
}

static void mesh_drop(int slot)
{
    Mesh *m = &sMesh[slot];
    for (int b = 0; b < BUCKETS; b++) {
        span_free(m->order[b].first);
        span_free(m->order[b].reordered);
        free(m->recorded[b]);
    }
    gxm_reorder_drop(&sQueue, slot);
    memset(m, 0, sizeof *m);
}

/* ---- Frames: what each draw's indices were when its frame was submitted, compared when the GPU reads them. ---- */
typedef struct { const uint16_t *at; uint16_t *copy; uint32_t indices; } Read;
static Read sRead[IN_FLIGHT][DRAWS];
static unsigned sReads[IN_FLIGHT], sDraws;

static int by_value(const void *a, const void *b) { return memcmp(a, b, 6); }

static int same_triangles(const uint16_t *a, const uint16_t *b, uint32_t triangles)
{
    uint16_t *x = malloc(triangles * 6u), *y = malloc(triangles * 6u);
    memcpy(x, a, triangles * 6u);
    memcpy(y, b, triangles * 6u);
    qsort(x, triangles, 6, by_value);
    qsort(y, triangles, 6, by_value);
    const int same = memcmp(x, y, triangles * 6u) == 0;
    free(x);
    free(y);
    return same;
}

static void draw(int slot, uint32_t material, int orderFree)
{
    Mesh *m = &sMesh[slot];
    GxmBucketOrder *b = &m->order[material];
    const uint32_t triangles = m->triangles[material];
    if (b->first == NULL) {
        uint16_t *block = span(triangles * 3u);
        memcpy(block, m->recorded[material], triangles * 6u);
        gxm_bucket_laid(&sQueue, b, block, triangles);
        sLaid += triangles;
        m->lastDrawn[material] = ~0u;
    }
    if (m->lastDrawn[material] != sFrame) m->drawnFrames[material]++, m->lastDrawn[material] = sFrame;
    const uint16_t *at = orderFree ? gxm_order_free_indices(&sQueue, b, slot, material, triangles) : b->first;
    CHECK(m->reorders[material] == 0 || !orderFree || at == b->reordered, "a reordered bucket drawn in its first order");
    CHECK(sDraws < DRAWS, "too many draws");
    Read *r = &sRead[sFrame % IN_FLIGHT][sDraws++];
    *r = (Read){at, malloc(triangles * 6u), triangles * 3u};
    memcpy(r->copy, at, triangles * 6u);
    if (sDraws % 16u == 0) CHECK(same_triangles(at, m->recorded[material], triangles), "a draw's triangles are not its bucket's");
}

static void frame_begin(void)
{
    sFrame++;
    Read *reads = sRead[sFrame % IN_FLIGHT]; /* the frame before last retires: it read its indices until now */
    for (unsigned i = 0; i < sReads[sFrame % IN_FLIGHT]; i++) {
        CHECK(memcmp(reads[i].at, reads[i].copy, reads[i].indices * 2u) == 0, "frame %u: indices written while frame %u read them", sFrame, sFrame - IN_FLIGHT);
        free(reads[i].copy);
    }
    sDraws = 0;
}

static uint32_t frame_end(uint32_t allowance)
{
    sReads[sFrame % IN_FLIGHT] = sDraws;
    const uint32_t laid = sLaid;
    sLaid = 0;
    sSpent = 0;
    gxm_reorder(&sQueue, allowance, span, write);
    CHECK(sSpent == 0 || sSpent + laid <= allowance, "frame %u: %u triangles reordered and %u laid out, over %u", sFrame, sSpent, laid, allowance);
    return sSpent;
}

static void drop_all(void)
{
    for (int s = 0; s < SLOTS; s++)
        if (sMesh[s].live) mesh_drop(s);
}

/* An area's entry: every bucket is reordered once, the first frame reorders none, and the pass is never idle while a bucket fits. */
static void entry(uint32_t allowance, uint32_t most)
{
    uint32_t total = 0, done = 0;
    for (int s = 0; s < SLOTS; s++) {
        mesh_make(s, most);
        for (int b = 0; b < BUCKETS; b++) total += sMesh[s].triangles[b];
    }
    unsigned frames = 0;
    for (; done < total; frames++) {
        CHECK(frames < 4u + 2u * total / (allowance - most), "entry not caught up after %u frames: %u of %u triangles", frames, done, total);
        frame_begin();
        for (int s = 0; s < SLOTS; s++)
            for (uint32_t b = 0; b < BUCKETS; b++) draw(s, b, 1);
        const uint32_t spent = frame_end(allowance);
        if (frames == 0) CHECK(spent == 0, "the entry's first frame reordered %u triangles", spent);
        else CHECK(spent + most > allowance || done + spent == total, "frame %u reordered only %u triangles", frames, spent);
        done += spent;
    }
    printf("entry of %u triangles, %u a frame: caught up after %u frames\n", total, allowance, frames);
    drop_all();
}

/* The bucket whose draws would have walked the most triangles goes first, not the largest. */
static void most_valuable(void)
{
    mesh_make(0, 1);
    static const uint32_t size[BUCKETS] = {100, 300, 200, 250};
    static const unsigned draws[BUCKETS] = {1, 1, 4, 2}; /* 100, 300, 800, 500 */
    for (int b = 0; b < BUCKETS; b++) {
        free(sMesh[0].recorded[b]);
        sMesh[0].triangles[b] = size[b];
        sMesh[0].recorded[b] = calloc(size[b] * 3u, sizeof(uint16_t));
    }
    for (int f = 0; f <= BUCKETS; f++) {
        frame_begin();
        for (uint32_t b = 0; b < BUCKETS; b++)
            for (unsigned n = 0; n < draws[b]; n++) draw(0, b, 1);
        frame_end(300);
        for (int b = 0; b < BUCKETS; b++) {
            /* 300 a frame: 200 and 100, then 250, then 300 */
            static const int at[BUCKETS] = {1, 3, 1, 2};
            CHECK((sMesh[0].order[b].reordered != NULL) == (f >= at[b]), "bucket %d after frame %d", b, f);
        }
    }
    drop_all();
}

/* A geometry sent again every frame is never reordered, nor is a bucket whose order always shows, nor one over the allowance. */
static void never(void)
{
    const unsigned before = sReorders;
    mesh_make(1, 100);
    for (int f = 0; f < 50; f++) {
        frame_begin();
        if (f > 0) mesh_drop(0);
        mesh_make(0, 500);
        for (uint32_t b = 0; b < BUCKETS; b++) {
            draw(0, b, 1);
            draw(0, b, 1);
            draw(1, b, 0);
        }
        frame_end(6000);
    }
    CHECK(sReorders == before, "%u buckets reordered that never should be", sReorders - before);
    drop_all();
    mesh_make(2, 1000);
    sMesh[2].triangles[0] = 1;
    for (int f = 0; f < 5; f++) {
        frame_begin();
        for (uint32_t b = 0; b < BUCKETS; b++) draw(2, b, 1);
        frame_end(1);
    }
    CHECK(sReorders == before + 1, "a bucket over the allowance was reordered, or the one within it was not");
    drop_all();
}

/* With no room for a span the bucket keeps its first order, and is reordered once there is room. */
static void no_room(void)
{
    mesh_make(0, 100);
    for (int f = 0; f < 6; f++) {
        frame_begin();
        for (uint32_t b = 0; b < BUCKETS; b++) draw(0, b, 1);
        sNoRoom = f < 4;
        const uint32_t spent = frame_end(6000);
        sNoRoom = 0;
        CHECK((spent > 0) == (f == 4), "frame %d reordered %u triangles", f, spent);
    }
    drop_all();
}

/* Frames as a game's: geometries come, go and are replaced, in the middle of a frame too, and draws of both kinds share buckets. */
static void churn(void)
{
    const unsigned before = sReorders;
    for (int f = 0; f < 3000; f++) {
        frame_begin();
        for (int n = 0; n < 60; n++) {
            const int s = (int)pick(SLOTS);
            if (sMesh[s].live && pick(100) == 0) mesh_drop(s);
            if (!sMesh[s].live) mesh_make(s, pick(8) == 0 ? 600 : 60);
            draw(s, pick(BUCKETS), pick(4) != 0);
        }
        frame_end(500);
    }
    CHECK(sReorders - before > 1000, "the churn reordered only %u buckets", sReorders - before);
    printf("churn: %u buckets reordered, each once\n", sReorders - before);
    drop_all();
}

int main(void)
{
    entry(6000, MOST);
    entry(6000, 200);
    most_valuable();
    never();
    no_room();
    churn();
    printf("gxm_reorder_test: ok\n");
    return 0;
}
