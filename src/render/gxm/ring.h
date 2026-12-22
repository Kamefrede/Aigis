/* A frame's ring: the copies of its Im vertices, indices, palettes and quads the GPU reads. A copy that does not fit is refused and its draw
 * left out (gxm.c gxm_draw); a smaller one after it may still fit. Host test: tools/p3/tests/gxm_ring_test.c. */
#ifndef P3_GXM_RING_H
#define P3_GXM_RING_H

#include <stddef.h>
#include <stdint.h>

/* bytes of a ring of `size`, a multiple of 16, `used` of it taken; NULL, with nothing taken, when they do not fit. Copies start at multiples of 16. */
static inline void *gxm_ring_reserve(uint8_t *base, uint32_t size, uint32_t *used, uint32_t bytes)
{
    if (bytes > size - *used) return NULL;
    void *at = base + *used;
    *used += (bytes + 15u) & ~15u;
    return at;
}

typedef struct { uint32_t first, count; } GxmVertexSpan;

/* The vertices from the lowest index to the highest. The hot spring's steam is lists of some hundreds of vertices of which the frame shows a
 * few triangles or none: copied whole, they were 5.0 MB of a frame's ring. */
static inline GxmVertexSpan gxm_vertex_span(const uint16_t *indices, uint32_t count)
{
    uint32_t low = UINT32_MAX, high = 0;
    for (uint32_t i = 0; i < count; i++) {
        low = indices[i] < low ? indices[i] : low;
        high = indices[i] > high ? indices[i] : high;
    }
    return count == 0 ? (GxmVertexSpan){0, 0} : (GxmVertexSpan){low, high - low + 1u};
}

/* The indices of a span's vertices copied to a place of their own. */
static inline void gxm_span_indices(uint16_t *out, const uint16_t *indices, uint32_t count, GxmVertexSpan span)
{
    for (uint32_t i = 0; i < count; i++) out[i] = (uint16_t)(indices[i] - span.first);
}

#endif
