/* A geometry's index lists (gxm.c's index blocks), as pure functions so a host test reaches them (tools/p3/tests/gxm_indices_test.c). A
 * geometry's triangles are RW's: four uint16_t each, the three vertices and the material. */
#ifndef P3_GXM_INDICES_H
#define P3_GXM_INDICES_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

/* The smallest and largest of count indices, count at least 1. */
static inline void gxm_index_range(const uint16_t *index, uint32_t count, uint32_t *least, uint32_t *most)
{
    uint16_t lo = index[0], hi = index[0];
    uint32_t i = 0;
#ifdef __ARM_NEON
    if (count >= 8u) {
        uint16x8_t low = vld1q_u16(index), high = low;
        for (i = 8; i + 8u <= count; i += 8u) {
            const uint16x8_t at = vld1q_u16(index + i);
            low = vminq_u16(low, at);
            high = vmaxq_u16(high, at);
        }
        uint16x4_t l = vmin_u16(vget_low_u16(low), vget_high_u16(low)), h = vmax_u16(vget_low_u16(high), vget_high_u16(high));
        l = vpmin_u16(l, l), h = vpmax_u16(h, h);
        lo = vget_lane_u16(vpmin_u16(l, l), 0);
        hi = vget_lane_u16(vpmax_u16(h, h), 0);
    }
#endif
    for (; i < count; i++) {
        if (index[i] < lo) lo = index[i];
        if (index[i] > hi) hi = index[i];
    }
    *least = lo;
    *most = hi;
}

/* out[i] = in[i] + add, modulo 2^16. */
static inline void gxm_indices_add(const uint16_t *in, uint32_t count, uint16_t add, uint16_t *out)
{
    uint32_t i = 0;
#ifdef __ARM_NEON
    for (; i + 8u <= count; i += 8u) vst1q_u16(out + i, vaddq_u16(vld1q_u16(in + i), vdupq_n_u16(add)));
#endif
    for (; i < count; i++) out[i] = (uint16_t)(in[i] + add);
}

/* The vertices of count triangles, three a triangle, in order. */
static inline void gxm_triangle_indices(const uint16_t *triangles, uint32_t count, uint16_t *out)
{
    uint32_t t = 0;
#ifdef __ARM_NEON
    for (; t + 8u <= count; t += 8u) {
        const uint16x8x4_t in = vld4q_u16(triangles + t * 4u);
        const uint16x8x3_t corners = {{in.val[0], in.val[1], in.val[2]}}; /* named: the call is a macro to clang, which makes the ABI file */
        vst3q_u16(out + t * 3u, corners);
    }
#endif
    for (; t < count; t++) memcpy(out + t * 3u, triangles + t * 4u, 3 * sizeof *out);
}

/* 1 when the triangles already lie in their buckets' order (a material past the materials is in the last bucket, materialCount) and name
 * only the geometry's vertices, with each bucket's end in end (materialCount + 1 entries, in indices): bucket b is then the triangles from
 * end[b - 1] / 3 to end[b] / 3. Every geometry of the captures is. 0 leaves end undefined. */
static inline int gxm_buckets_in_order(const uint16_t *triangles, uint32_t count, uint32_t materialCount, uint32_t vertexCount, uint32_t *end)
{
    uint32_t t = 0, most = 0, bucket = 0;
#ifdef __ARM_NEON
    uint16x8_t high = vdupq_n_u16(0);
    for (; t + 8u <= count; t += 8u) {
        const uint16x8x4_t in = vld4q_u16(triangles + t * 4u);
        high = vmaxq_u16(high, vmaxq_u16(in.val[0], vmaxq_u16(in.val[1], in.val[2])));
    }
    uint16x4_t h = vmax_u16(vget_low_u16(high), vget_high_u16(high));
    h = vpmax_u16(h, h);
    most = vget_lane_u16(vpmax_u16(h, h), 0);
#endif
    for (; t < count; t++)
        for (uint32_t k = 0; k < 3u; k++)
            if (triangles[t * 4u + k] > most) most = triangles[t * 4u + k];
    if (count > 0 && most >= vertexCount) return 0;
    uint32_t material = ~0u;
    for (t = 0; t < count; t++) {
#ifdef __ARM_NEON
        for (; material != ~0u && t + 8u <= count; t += 8u) { /* past the triangles of the one before's material */
            const uint16x8_t differ = veorq_u16(vld4q_u16(triangles + t * 4u).val[3], vdupq_n_u16((uint16_t)material));
            const uint32x4_t words = vreinterpretq_u32_u16(differ);
            const uint32x2_t half = vorr_u32(vget_low_u32(words), vget_high_u32(words));
            if ((vget_lane_u32(half, 0) | vget_lane_u32(half, 1)) != 0u) break;
        }
        if (t == count) break;
#endif
        const uint32_t m = triangles[t * 4u + 3u];
        if (m == material) continue;
        material = m;
        const uint32_t next = m < 0x8000u && m < materialCount ? m : materialCount;
        if (next < bucket) return 0;
        while (bucket < next) end[bucket++] = t * 3u;
    }
    while (bucket <= materialCount) end[bucket++] = count * 3u;
    return 1;
}

/* A bucket's vertex alphas (255 is 1.0), over the vertices its triangles name. A solid triangle has 254 or 255 at all three, taken as 255 at every
 * fragment: interpolation stays between the vertices. */
typedef struct {
    uint8_t least, most;
    uint8_t mixed;      /* solid triangles and others: 0 < solid < the bucket's */
    uint8_t othersMost; /* mixed: the largest alpha of the triangles that are not solid */
    uint32_t solid;     /* the solid triangles */
} GxmBucketAlpha;

/* 254 is solid too: at 254 / 255 a blend differs from the opaque colour by one level at most. */
static inline int gxm_solid(const uint16_t *t, const uint8_t *prelit)
{
    return (prelit[t[0] * 4u + 3u] & prelit[t[1] * 4u + 3u] & prelit[t[2] * 4u + 3u] & 254u) == 254u;
}

/* The alphas of a bucket of count triangles, whose indices go from first to last, and into range, unless it is NULL, the most each channel
 * spans over a triangle. prelit: RGBA per vertex, NULL for a geometry without vertex colours, whose alpha is 255. */
static inline GxmBucketAlpha gxm_bucket_colours(const uint16_t *triangles, uint32_t count, uint32_t first, uint32_t last, const uint8_t *prelit, uint8_t range[4])
{
    GxmBucketAlpha a = {255, 255, 0, 0, count};
    if (range != NULL) memset(range, 0, 4);
    if (prelit == NULL || count == 0) return a;
    uint32_t solid = 0, least = 255, most = 0;
#ifdef __ARM_NEON
    /* Most buckets are opaque, which their vertices tell four at a time. */
    uint32x4_t allOf = vdupq_n_u32(~0u), anyOf = vdupq_n_u32(0);
    uint32_t v = first;
    for (; v + 4u <= last + 1u; v += 4u) {
        const uint32x4_t four = vreinterpretq_u32_u8(vld1q_u8(prelit + v * 4u));
        allOf = vandq_u32(allOf, four), anyOf = vorrq_u32(anyOf, four);
    }
    uint32x2_t all = vand_u32(vget_low_u32(allOf), vget_high_u32(allOf)), any = vorr_u32(vget_low_u32(anyOf), vget_high_u32(anyOf));
    for (; v <= last; v++) {
        const uint32x2_t one = vld1_dup_u32((const uint32_t *)(const void *)(prelit + v * 4u));
        all = vand_u32(all, one), any = vorr_u32(any, one);
    }
    const uint32_t shared = vget_lane_u32(all, 0) & vget_lane_u32(all, 1), some = vget_lane_u32(any, 0) | vget_lane_u32(any, 1);
    if (shared >= 254u << 24 && (range == NULL || shared == some)) return a;

    uint8x8_t widest = vdup_n_u8(0), low = vdup_n_u8(255), high = vdup_n_u8(0);
    uint32x2_t solids = vdup_n_u32(0);
    for (uint32_t t = 0; t < count; t += 2u, triangles += 6) { /* two at a time, an odd last one twice */
        const uint32_t other = t + 1u < count ? 3u : 0u;
        uint32x2_t corner[3];
#pragma GCC unroll 3
        for (int k = 0; k < 3; k++) {
            corner[k] = vld1_dup_u32((const uint32_t *)(const void *)(prelit + triangles[k] * 4u));
            corner[k] = vld1_lane_u32((const uint32_t *)(const void *)(prelit + triangles[other + (uint32_t)k] * 4u), corner[k], 1);
        }
        const uint8x8_t x = vreinterpret_u8_u32(corner[0]), y = vreinterpret_u8_u32(corner[1]), z = vreinterpret_u8_u32(corner[2]);
        const uint8x8_t lo = vmin_u8(vmin_u8(x, y), z), hi = vmax_u8(vmax_u8(x, y), z), isSolid = vcge_u8(lo, vdup_n_u8(254));
        widest = vmax_u8(widest, vsub_u8(hi, lo));
        low = vmin_u8(low, lo);
        high = vmax_u8(high, vbic_u8(hi, isSolid));
        solids = vsra_n_u32(solids, vreinterpret_u32_u8(isSolid), 31);
    }
    uint8_t widestOf[8], lowOf[8], highOf[8];
    vst1_u8(widestOf, widest);
    vst1_u8(lowOf, low);
    vst1_u8(highOf, high);
    for (int c = 0; c < 4 && range != NULL; c++) range[c] = widestOf[c] > widestOf[c + 4] ? widestOf[c] : widestOf[c + 4];
    solid = vget_lane_u32(solids, 0) + vget_lane_u32(solids, 1);
    if (count % 2u != 0u) solid -= (uint32_t)gxm_solid(triangles - 6, prelit);
    if (solid < count) {
        least = lowOf[3] < lowOf[7] ? lowOf[3] : lowOf[7];
        most = highOf[3] > highOf[7] ? highOf[3] : highOf[7];
    }
#else
    (void)first, (void)last;
    for (uint32_t t = 0; t < count; t++, triangles += 3) {
        const uint8_t *x = prelit + triangles[0] * 4u, *y = prelit + triangles[1] * 4u, *z = prelit + triangles[2] * 4u;
        for (int c = 0; c < 4 && range != NULL; c++) {
            const int high = x[c] > y[c] ? (x[c] > z[c] ? x[c] : z[c]) : (y[c] > z[c] ? y[c] : z[c]);
            const int low = x[c] < y[c] ? (x[c] < z[c] ? x[c] : z[c]) : (y[c] < z[c] ? y[c] : z[c]);
            if (high - low > range[c]) range[c] = (uint8_t)(high - low);
        }
        if (gxm_solid(triangles, prelit)) {
            solid++;
            continue;
        }
        least = x[3] < least ? x[3] : least, least = y[3] < least ? y[3] : least, least = z[3] < least ? z[3] : least;
        most = x[3] > most ? x[3] : most, most = y[3] > most ? y[3] : most, most = z[3] > most ? z[3] : most;
    }
#endif
    a.solid = solid, a.least = (uint8_t)least, a.othersMost = (uint8_t)most;
    a.mixed = a.solid > 0 && a.solid < count;
    if (a.solid == 0) a.most = a.othersMost;
    return a;
}

/* Of a bucket's count triangles, those gxm_tipsify may reorder, from the first on (gxm_solid_first): the solid ones of a bucket that has
 * others too, else all. A bucket with none solid is not mixed, and is reordered whole. */
static inline uint32_t gxm_reorderable(const GxmBucketAlpha *a, uint32_t count) { return a->mixed ? a->solid : count; }

/* The count triangles with the `solid` solid ones first, each part in its order. */
static inline void gxm_solid_first(const uint16_t *triangles, uint32_t count, const uint8_t *prelit, uint32_t solid, uint16_t *out)
{
    uint16_t *others = out + solid * 3u;
    for (uint32_t t = 0; t < count; t++, triangles += 3) {
        uint16_t **to = gxm_solid(triangles, prelit) ? &out : &others;
        memcpy(*to, triangles, 3 * sizeof *triangles);
        *to += 3;
    }
}

/* Tipsify (Sander, Nehab and Barczak, "Fast Triangle Reordering for Vertex Locality and Reduced Overdraw", 2007): the same triangles in an
 * order a FIFO post-transform cache of GXM_VERTEX_CACHE vertices reuses, in time linear in the triangles and the span of their indices. Over
 * the captures' buckets RW's order shades 1.91 vertices a triangle through a 16-entry FIFO, this order 1.27; Forsyth's, as the vertex-cost
 * research prototype ran it, 1.26. gpu-model.py tipsify is the same walk. `out` may be uncached: it is written once, in order, never read. */
#define GXM_VERTEX_CACHE 16u

typedef struct {
    uint32_t corner; /* its first corner, 4 * triangle + place in it, and through `next` the others, in triangle order */
    uint32_t live;   /* its corners not yet emitted */
    uint32_t stamp;  /* when it last entered the cache */
    uint32_t unused; /* 16 bytes, so an index reaches it with one shift */
} GxmTipsifyVertex;

static inline void gxm_tipsify(const uint16_t *triangles, uint32_t count, uint16_t *out)
{
    if (count == 0) return;
    const uint32_t corners = count * 3u;
    uint32_t least, most;
    gxm_index_range(triangles, corners, &least, &most);
    const uint32_t span = most - least + 1u;
    GxmTipsifyVertex *vertex = malloc(span * sizeof *vertex + count * 4u * sizeof(uint32_t) + 3u * corners * sizeof(uint16_t) + count);
    uint32_t *next = (uint32_t *)(vertex + span);
    uint16_t *tri = (uint16_t *)(next + count * 4u); /* the triangles, their vertices counted from the least */
    uint16_t *order = tri + corners;
    uint16_t *dead = order + corners; /* the vertices of the emitted triangles, latest on top */
    uint8_t *emitted = (uint8_t *)(dead + corners);
    memset(vertex, 0, span * sizeof *vertex);
    memset(emitted, 0, count);
    gxm_indices_add(triangles, corners, (uint16_t)(0u - least), tri);
    for (uint32_t t = count; t-- > 0u;) {
#pragma GCC unroll 3
        for (uint32_t k = 0; k < 3u; k++) {
            GxmTipsifyVertex *p = &vertex[tri[t * 3u + k]];
            next[t * 4u + k] = p->corner;
            p->corner = t * 4u + k;
            p->live++;
        }
    }

    uint16_t *write = order, *top = dead;
    uint32_t cursor = 0, now = GXM_VERTEX_CACHE + 1u;
    int32_t fan = tri[0];
    while (fan >= 0) {
        uint16_t *const first = top;
        /* every triangle of the fan's vertex goes out here, so it is no later fan and stays off the stack */
        for (uint32_t left = vertex[fan].live, at = vertex[fan].corner; left > 0u; at = next[at]) {
            const uint32_t t = at / 4u;
            if (emitted[t]) continue;
            emitted[t] = 1;
#pragma GCC unroll 3
            for (uint32_t k = 0; k < 3u; k++) {
                const uint16_t v = tri[t * 3u + k];
                GxmTipsifyVertex *p = &vertex[v];
                write[k] = v;
                p->live--;
                if (now - p->stamp > GXM_VERTEX_CACHE) p->stamp = now++;
                if (v == fan) left--;
                else *top++ = v;
            }
            write += 3;
        }
        /* The next fan: of the vertices just emitted with triangles left, the longest in the cache of those whose triangles would still
         * fit in it (else the first); else the latest vertex emitted with triangles left; else the first triangle not yet emitted. */
        fan = -1;
        int32_t best = -1;
        for (const uint16_t *d = first; d < top; d++) {
            const GxmTipsifyVertex *p = &vertex[*d];
            if (p->live == 0) continue;
            const uint32_t age = now - p->stamp;
            const int32_t priority = age + 2u * p->live <= GXM_VERTEX_CACHE ? (int32_t)age : 0;
            if (priority > best) best = priority, fan = *d;
        }
        while (fan < 0 && top > dead) {
            const uint16_t v = *--top;
            if (vertex[v].live > 0) fan = v;
        }
        while (fan < 0 && cursor < count) {
            if (!emitted[cursor]) fan = tri[cursor * 3u];
            else cursor++;
        }
    }
    gxm_indices_add(order, corners, (uint16_t)least, out);
    free(vertex);
}

/* When a bucket is reordered. An area's first frame draws thousands of triangles for the first time, and reordering them there costs that
 * frame about 195 instructions a triangle. So a bucket is drawn in its first order, and gxm_reorder reorders a bounded number of triangles at
 * a frame's end, the buckets with the most to gain first. A bucket waits for a second frame that draws it: a geometry the game sends again
 * every flip has none. The reordered triangles go to a span of their own, so nothing a submitted frame reads is ever written. */
typedef struct {
    uint16_t *first;     /* its triangles as first drawn, in the geometry's index block; NULL before its first draw */
    uint16_t *reordered; /* NULL until gxm_reorder has written it */
    uint32_t since;      /* the frame of its first draw */
    uint32_t wanted;     /* this frame's draws that would take it reordered */
} GxmBucketOrder;

typedef struct {
    GxmBucketOrder *bucket;
    int slot;
    uint32_t material, triangles;
} GxmReorderWait;

typedef struct {
    GxmReorderWait *wait; /* the buckets this frame wants reordered, each once */
    unsigned count, cap;
    uint32_t frame;
    uint32_t laid; /* the triangles this frame laid out for their first draw, which cost it about what a reorder does */
} GxmReorderQueue;

typedef uint16_t *(*GxmIndexSpan)(uint32_t indices);                                  /* NULL when there is no room */
typedef void (*GxmWriteReordered)(int slot, uint32_t material, uint32_t triangles, uint16_t *out);

/* The bucket's first order is in the index block at `first`. */
static inline void gxm_bucket_laid(GxmReorderQueue *q, GxmBucketOrder *b, uint16_t *first, uint32_t triangles)
{
    b->first = first;
    b->since = q->frame;
    q->laid += triangles;
}

/* The indices of a draw whose triangle order cannot show, of a bucket that is laid. */
static inline uint16_t *gxm_order_free_indices(GxmReorderQueue *q, GxmBucketOrder *b, int slot, uint32_t material, uint32_t triangles)
{
    if (b->reordered != NULL) return b->reordered;
    if (b->since == q->frame) return b->first;
    if (b->wanted == 0) {
        if (q->count == q->cap) {
            const unsigned cap = q->cap ? q->cap * 2u : 128u;
            GxmReorderWait *wait = realloc(q->wait, cap * sizeof *wait);
            if (wait == NULL) return b->first;
            q->wait = wait;
            q->cap = cap;
        }
        q->wait[q->count++] = (GxmReorderWait){b, slot, material, triangles};
    }
    b->wanted++;
    return b->first;
}

/* The slot's buckets are about to be freed. */
static inline void gxm_reorder_drop(GxmReorderQueue *q, int slot)
{
    for (unsigned i = 0; i < q->count;)
        if (q->wait[i].slot == slot) q->wait[i] = q->wait[--q->count];
        else i++;
}

static inline int gxm_reorder_bucket(const GxmReorderWait *w, GxmIndexSpan span, GxmWriteReordered write)
{
    uint16_t *out = span(w->triangles * 3u);
    if (out == NULL) return 0;
    write(w->slot, w->material, w->triangles, out);
    w->bucket->reordered = out;
    return 1;
}

/* Ends a frame: of the buckets it wanted reordered, those that fit in `allowance` triangles less the ones it laid out, by the triangles its
 * draws would have walked reordered. Later frames take the rest. A bucket over the allowance stays in its first order. */
static inline void gxm_reorder(GxmReorderQueue *q, uint32_t allowance, GxmIndexSpan span, GxmWriteReordered write)
{
    uint32_t left = q->laid < allowance ? allowance - q->laid : 0;
    for (;;) {
        const GxmReorderWait *best = NULL;
        for (unsigned i = 0; i < q->count; i++) {
            const GxmReorderWait *w = &q->wait[i];
            if (w->bucket->reordered != NULL || w->triangles > left) continue;
            if (best == NULL || w->triangles * w->bucket->wanted > best->triangles * best->bucket->wanted) best = w;
        }
        if (best == NULL || !gxm_reorder_bucket(best, span, write)) break;
        left -= best->triangles;
    }
    for (unsigned i = 0; i < q->count; i++) q->wait[i].bucket->wanted = 0;
    q->count = 0;
    q->laid = 0;
    q->frame++;
}

/* 1 when a draw blended ONE, ONE leaves the same pixels whatever order its triangles come in: it writes no depth, so whether a fragment shows
 * is not the others' doing; each byte sum stops at 255, which makes it the same in any order; and the alpha the last fragment leaves is every
 * fragment's (alphaMin, the least one can have). */
static inline int gxm_adds_in_any_order(int depthWrite, float alphaMin) { return !depthWrite && alphaMin >= 1.0f; }

#endif
