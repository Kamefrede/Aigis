/* CPU skinning kernels of the atomic renderer (p4gl_atomic.c skin_upload), scalar and SIMD, as pure functions so a test can run both on the same data.
 *
 * The SIMD kernels do the same IEEE operations in the same order as the scalar ones, one result per lane: every product and sum is an individual rounded
 * multiply or add (the build is -ffp-contract=off, no FMA), so under any rounding mode the thread is in (the EE float mode: round toward zero, flush to zero,
 * denormals are zero, or the host's) a lane holds exactly the bits the scalar expression gives. A vertex's x, y, z are the lanes of one vector:
 *     acc.xyz += w * (((p.x * m.row0 + p.y * m.row1) + p.z * m.row2) + m.row3)     (scalar: w * (p0*m[0+c] + p1*m[4+c] + p2*m[8+c] + m[12+c]))
 * The fourth lane is a zero from the bone matrices' padding and is never stored. tests/skin_simd_test.c compares the two paths bit for bit.
 *
 * A bone matrix here is 16 floats (an RwMatrix: right, up, at, pos rows of four), the fourth column zero. */
#ifndef P4GL_SKIN_H
#define P4GL_SKIN_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(__SSE2__) || defined(__aarch64__)
#define P4GL_SKIN_SIMD 1
typedef float P4SkinV4 __attribute__((vector_size(16), aligned(4), may_alias)); /* unaligned loads and stores allowed */
#else
#define P4GL_SKIN_SIMD 0
#endif

/* out = a * b for RwMatrix (row vectors: right, up, at, pos rows of 16 bytes). */
static inline void p4gl_skin_mat_mul_scalar(const float *a, const float *b, float *out)
{
    int r;
    int c;

    for (r = 0; r < 4; r++) {
        for (c = 0; c < 3; c++) {
            out[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c] + a[r * 4 + 1] * b[1 * 4 + c] + a[r * 4 + 2] * b[2 * 4 + c] +
                             (r == 3 ? b[3 * 4 + c] : 0.0f);
        }
        out[r * 4 + 3] = 0.0f;
    }
}

/* bones[i] = skinToBone[i] * nodes[i] for i < usable. */
static inline void p4gl_skin_bones_scalar(const float *skinToBone, const float *nodes, int32_t usable, float (*bones)[16])
{
    int32_t i;

    for (i = 0; i < usable; i++) {
        p4gl_skin_mat_mul_scalar(skinToBone + 16 * i, nodes + 16 * i, bones[i]);
    }
}

/* One skinned vertex pair per vertex: out + i * stride holds pos[3] at +0 and nrm[3] at +12 (P4AtomicVertex). verts and normals are 12 bytes per vertex
 * (normals may be NULL: zero), weights four floats and indices four bone bytes per vertex. A weight of 0 or a bone index >= usable is skipped; with no
 * weight at all the vertex keeps its position and normal. haveNormals 0 leaves a blended normal at zero. */
static inline void p4gl_skin_verts_scalar(uint8_t *out, size_t stride, const uint8_t *verts, const uint8_t *normals, const float *weights, const uint32_t *indices,
                                          const float (*bones)[16], int32_t usable, int32_t numVertices, int haveNormals)
{
    int32_t i;
    int32_t k;

    for (i = 0; i < numVertices; i++) {
        float p[3];
        float n[3] = {0.0f, 0.0f, 0.0f};
        float acc[3] = {0.0f, 0.0f, 0.0f};
        float nb[3] = {0.0f, 0.0f, 0.0f};
        float wsum = 0.0f;
        float w[4];

        memcpy(p, verts + (size_t)i * 12u, 12);
        if (normals != NULL) {
            memcpy(n, normals + (size_t)i * 12u, 12);
        }
        memcpy(w, weights + 4 * i, sizeof w);
        for (k = 0; k < 4; k++) {
            const uint32_t bi = (indices[i] >> (8 * k)) & 0xFFu;
            const float *m;

            if (w[k] == 0.0f || (int32_t)bi >= usable) {
                continue;
            }
            m = bones[bi];
            acc[0] += w[k] * (p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12]);
            acc[1] += w[k] * (p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13]);
            acc[2] += w[k] * (p[0] * m[2] + p[1] * m[6] + p[2] * m[10] + m[14]);
            if (haveNormals) {
                nb[0] += w[k] * (n[0] * m[0] + n[1] * m[4] + n[2] * m[8]);
                nb[1] += w[k] * (n[0] * m[1] + n[1] * m[5] + n[2] * m[9]);
                nb[2] += w[k] * (n[0] * m[2] + n[1] * m[6] + n[2] * m[10]);
            }
            wsum += w[k];
        }
        if (wsum > 0.0f) {
            acc[0] /= wsum;
            acc[1] /= wsum;
            acc[2] /= wsum;
            if (haveNormals) {
                nb[0] /= wsum;
                nb[1] /= wsum;
                nb[2] /= wsum;
            }
            memcpy(out + (size_t)i * stride, acc, 12);
            memcpy(out + (size_t)i * stride + 12, nb, 12);
        } else {
            memcpy(out + (size_t)i * stride, p, 12);
            memcpy(out + (size_t)i * stride + 12, n, 12);
        }
    }
}

#if P4GL_SKIN_SIMD

/* Accumulate a dirty bit while the rows are still in registers. The guest can
 * mutate a matrix without calling RenderWare: compare the exact bits we will
 * upload, including signed zeros, rather than trusting a guest pointer. */
static inline int p4gl_skin_write_bones(const float *skinToBone, const float *nodes, int32_t usable, float (*bones)[16], const uint8_t *previous)
{
    typedef uint32_t Bits __attribute__((vector_size(16)));
    Bits dirty = {0, 0, 0, 0};
    const P4SkinV4 zero = {0.0f, 0.0f, 0.0f, 0.0f};
    int32_t i;

    for (i = 0; i < usable; i++) {
        const float *a = skinToBone + 16 * i;
        const P4SkinV4 *bp = (const P4SkinV4 *)(nodes + 16 * i);
        P4SkinV4 b0 = bp[0], b1 = bp[1], b2 = bp[2], b3 = bp[3];
        int r;

        b0[3] = 0.0f; /* the matrix's fourth column (flags words in a frame's matrix) takes no part */
        b1[3] = 0.0f;
        b2[3] = 0.0f;
        b3[3] = 0.0f;
        for (r = 0; r < 4; r++) {
            P4SkinV4 t = (P4SkinV4){a[r * 4 + 0], a[r * 4 + 0], a[r * 4 + 0], a[r * 4 + 0]} * b0;

            t = t + (P4SkinV4){a[r * 4 + 1], a[r * 4 + 1], a[r * 4 + 1], a[r * 4 + 1]} * b1;
            t = t + (P4SkinV4){a[r * 4 + 2], a[r * 4 + 2], a[r * 4 + 2], a[r * 4 + 2]} * b2;
            t = t + (r == 3 ? b3 : zero);
            t[3] = 0.0f;
            if (previous != NULL) {
                Bits old;
                memcpy(&old, previous + 64 * i + 16 * r, sizeof old);
                dirty |= old ^ (Bits)t;
            }
            *(P4SkinV4 *)(bones[i] + r * 4) = t;
        }
    }
    return (dirty[0] | dirty[1] | dirty[2] | dirty[3]) != 0;
}

static inline void p4gl_skin_bones_simd(const float *skinToBone, const float *nodes, int32_t usable, float (*bones)[16])
{
    p4gl_skin_write_bones(skinToBone, nodes, usable, bones, NULL);
}

static inline void p4gl_skin_verts_simd(uint8_t *out, size_t stride, const uint8_t *verts, const uint8_t *normals, const float *weights, const uint32_t *indices,
                                        const float (*bones)[16], int32_t usable, int32_t numVertices, int haveNormals)
{
    int32_t i;
    int32_t k;

    for (i = 0; i < numVertices; i++) {
        float p[3];
        float n[3] = {0.0f, 0.0f, 0.0f};
        P4SkinV4 acc = {0.0f, 0.0f, 0.0f, 0.0f};
        P4SkinV4 nb = {0.0f, 0.0f, 0.0f, 0.0f};
        float wsum = 0.0f;
        float w[4];
        const uint32_t packed = indices[i];

        memcpy(p, verts + (size_t)i * 12u, 12);
        if (normals != NULL) {
            memcpy(n, normals + (size_t)i * 12u, 12);
        }
        memcpy(w, weights + 4 * i, sizeof w);
        for (k = 0; k < 4; k++) {
            const uint32_t bi = (packed >> (8 * k)) & 0xFFu;
            const P4SkinV4 *m;
            P4SkinV4 t;
            const float wk = w[k];

            if (wk == 0.0f || (int32_t)bi >= usable) {
                continue;
            }
            m = (const P4SkinV4 *)bones[bi];
            t = (P4SkinV4){p[0], p[0], p[0], p[0]} * m[0];
            t = t + (P4SkinV4){p[1], p[1], p[1], p[1]} * m[1];
            t = t + (P4SkinV4){p[2], p[2], p[2], p[2]} * m[2];
            t = t + m[3];
            acc = acc + (P4SkinV4){wk, wk, wk, wk} * t;
            if (haveNormals) {
                t = (P4SkinV4){n[0], n[0], n[0], n[0]} * m[0];
                t = t + (P4SkinV4){n[1], n[1], n[1], n[1]} * m[1];
                t = t + (P4SkinV4){n[2], n[2], n[2], n[2]} * m[2];
                nb = nb + (P4SkinV4){wk, wk, wk, wk} * t;
            }
            wsum += wk;
        }
        if (wsum > 0.0f) {
            const P4SkinV4 d = {wsum, wsum, wsum, wsum};

            acc = acc / d;
            memcpy(out + (size_t)i * stride, &acc, 12);
            if (haveNormals) {
                nb = nb / d;
            }
            memcpy(out + (size_t)i * stride + 12, &nb, 12);
        } else {
            memcpy(out + (size_t)i * stride, p, 12);
            memcpy(out + (size_t)i * stride + 12, n, 12);
        }
    }
}

#endif /* P4GL_SKIN_SIMD */

/* ---- GPU skinning's helpers (p4gl_atomic.c skin_gpu_prepare): the vertex shader blends with the same expression as p4gl_skin_verts_scalar; what the GPU cannot know is the world-space bounds of
 * the posed mesh, which a destination-alpha draw wants (p4gl_date_rect.h) and which the CPU skinner used to find vertex by vertex. A skinned vertex is a convex combination
 * (non-negative weights over their sum) of pos * bone[k] of its influences, so it lies inside the union of the boxes the bind-pose positions of each bone's vertices fill, carried by that
 * bone's matrix; a vertex with no usable influence stays where it is. */

/* A weight as the skinning kernels read it: a denormal is zero (the EE float mode flushes it and the GPU may; the sky preparation of the skin puts a matrix-cache offset into the low bits of
 * every weight, so an unused weight is a denormal). */
static inline float p4gl_skin_weight_canon(float w)
{
    uint32_t bits;

    memcpy(&bits, &w, sizeof bits);
    if ((bits & 0x7F800000u) == 0u) {
        return 0.0f;
    }
    return w;
}

typedef struct P4SkinBoxes {
    float box[256][6];     /* per bone: min xyz, max xyz of the bind-pose positions it influences (valid where used[b]) */
    uint8_t used[256];
    float rest[6];         /* the same for vertices with no usable influence (valid where restUsed) */
    uint8_t restUsed;
    uint8_t convex;        /* 0: a weight is negative or not finite, the blend is not a convex combination: no bounds */
} P4SkinBoxes;

static inline void p4gl_skin_box_add(float *box, const float p[3], int *any)
{
    int k;

    if (!*any) {
        for (k = 0; k < 3; k++) {
            box[k] = p[k];
            box[3 + k] = p[k];
        }
        *any = 1;
        return;
    }
    for (k = 0; k < 3; k++) {
        box[k] = p[k] < box[k] ? p[k] : box[k];
        box[3 + k] = p[k] > box[3 + k] ? p[k] : box[3 + k];
    }
}

/* usable <= 256. Positions are 12 bytes per vertex, weights four floats and indices four bone bytes per vertex, as for the kernels. */
static inline __attribute__((noinline)) void p4gl_skin_bind_boxes(P4SkinBoxes *out, const uint8_t *verts, const float *weights, const uint32_t *indices, int32_t usable, int32_t numVertices)
{
    int32_t i;
    int32_t k;
    int any[256] = {0};
    int restAny = 0;

    memset(out->used, 0, sizeof out->used);
    out->restUsed = 0;
    out->convex = 1;
    for (i = 0; i < numVertices; i++) {
        float p[3];
        int usedAny = 0;

        memcpy(p, verts + (size_t)i * 12u, 12);
        for (k = 0; k < 4; k++) {
            const float w = p4gl_skin_weight_canon(weights[4 * i + k]);
            const uint32_t bi = (indices[i] >> (8 * k)) & 0xFFu;

            if (w != 0.0f && !(w > 0.0f && w < 1e30f)) { /* negative, NaN or infinite */
                out->convex = 0;
            }
            if (w == 0.0f || (int32_t)bi >= usable) {
                continue;
            }
            p4gl_skin_box_add(out->box[bi], p, &any[bi]);
            out->used[bi] = 1;
            usedAny = 1;
        }
        if (!usedAny) {
            p4gl_skin_box_add(out->rest, p, &restAny);
            out->restUsed = 1;
        }
    }
}

/* The bounds of the posed mesh: every used bone's box through its matrix (bones[b]: the 16-float RwMatrix rows of the kernels), the unweighted vertices as they are, widened by the
 * rounding slack of the vertex shader (1e-5 of the magnitudes summed, ten times the worst error of the four-term blend). Returns 0 when there is nothing to bound or a bound is not finite. */
static inline int p4gl_skin_posed_bounds(const P4SkinBoxes *bx, const float (*bones)[16], int32_t usable, float lo[3], float hi[3])
{
    float mag[3] = {0.0f, 0.0f, 0.0f};
    int any = 0;
    int32_t b;
    int k;

    if (!bx->convex) {
        return 0;
    }
    if (bx->restUsed) {
        for (k = 0; k < 3; k++) {
            lo[k] = bx->rest[k];
            hi[k] = bx->rest[3 + k];
            mag[k] = (lo[k] < 0.0f ? -lo[k] : lo[k]) > (hi[k] < 0.0f ? -hi[k] : hi[k]) ? (lo[k] < 0.0f ? -lo[k] : lo[k]) : (hi[k] < 0.0f ? -hi[k] : hi[k]);
        }
        any = 1;
    }
    for (b = 0; b < usable; b++) {
        int corner;

        if (!bx->used[b]) {
            continue;
        }
        for (corner = 0; corner < 8; corner++) {
            const float x = (corner & 1) != 0 ? bx->box[b][3] : bx->box[b][0];
            const float y = (corner & 2) != 0 ? bx->box[b][4] : bx->box[b][1];
            const float z = (corner & 4) != 0 ? bx->box[b][5] : bx->box[b][2];
            const float *m = bones[b];

            for (k = 0; k < 3; k++) {
                const float t0 = x * m[0 + k], t1 = y * m[4 + k], t2 = z * m[8 + k], t3 = m[12 + k];
                const float v = ((t0 + t1) + t2) + t3;
                const float a = (t0 < 0.0f ? -t0 : t0) + (t1 < 0.0f ? -t1 : t1) + (t2 < 0.0f ? -t2 : t2) + (t3 < 0.0f ? -t3 : t3);

                if (!any) {
                    lo[k] = hi[k] = v;
                } else {
                    lo[k] = v < lo[k] ? v : lo[k];
                    hi[k] = v > hi[k] ? v : hi[k];
                }
                mag[k] = a > mag[k] ? a : mag[k];
            }
            any = 1;
        }
    }
    if (!any) {
        return 0;
    }
    for (k = 0; k < 3; k++) {
        const float slack = 1e-5f * mag[k] + 1e-6f;

        lo[k] -= slack;
        hi[k] += slack;
        if (!(lo[k] > -1e30f) || !(hi[k] < 1e30f)) { /* also catches NaN */
            return 0;
        }
    }
    return 1;
}

#endif /* P4GL_SKIN_H */
