/* cc -std=c11 -O2 -Wall -Wextra -Werror -Isrc/render/packet tools/p3/tests/gxm_im2d_test.c -lm -o gxm_im2d_test && ./gxm_im2d_test [CAPTURE.p3f...]
 * im2d.h against the scalar code it replaced, over random draws and over the Im2D draws of any captures named (they come from the owner's
 * disc, so none is in git). gxm_im2d_broken.sh checks that this fails for im2d.h with one thing wrong. */
#include <stdio.h>
#include <stdlib.h>
#include "../../../src/render/gxm/im2d.h"
#include "p4pkt.h"

#define CHECK(ok, ...)                                                                                                                               \
    do {                                                                                                                                             \
        if (!(ok)) {                                                                                                                                 \
            printf(__VA_ARGS__);                                                                                                                     \
            exit(1);                                                                                                                                 \
        }                                                                                                                                            \
    } while (0)

/* cover.h's edge at 9c81a94: the ceiling of a quotient of whole numbers, by a double's division. */
static float gxm_cell_edge(float x, int cells, int pixels)
{
    const float clamped = gxm_minf(gxm_maxf(x, -4096.0f), 4096.0f);
    const int32_t whole = (int32_t)clamped, cell = whole + (whole < clamped);
    const int32_t numerator = 2 * cell * pixels - cells, denominator = 2 * cells;
    const int32_t quotient = (int32_t)((double)numerator / (double)denominator);
    int32_t edge = quotient + (quotient * denominator < numerator);
    if (edge <= 0) edge -= 1;
    else if (edge >= pixels) edge += 1;
    return (float)edge;
}

/* add_im and keep_attribute_field of gxm.c at 9c81a94, for an Im2D draw on the main target. */
static const size_t kVertexAttribute[7] = {offsetof(GxmImVertex, pos[2]), offsetof(GxmImVertex, col[0]), offsetof(GxmImVertex, col[1]),
                                           offsetof(GxmImVertex, col[2]), offsetof(GxmImVertex, col[3]), offsetof(GxmImVertex, uv[0]),
                                           offsetof(GxmImVertex, uv[1])};
static float *vertex_attribute(GxmImVertex *v, int a) { return (float *)((uint8_t *)v + kVertexAttribute[a]); }

static void keep_attribute_field(GxmImVertex *v, float (*at)[2], float (*shift)[2], uint32_t vertexCount, const uint16_t *order, uint32_t count, GxmImShape shape)
{
    GxmImVertex *before = malloc(vertexCount * sizeof *before);
    uint8_t *done = calloc(vertexCount, 1);
    memcpy(before, v, vertexCount * sizeof *before);
    const uint32_t triangles = shape == GXM_IM_LIST ? count / 3 : count > 2 ? count - 2 : 0;
    for (uint32_t t = 0; t < triangles; t++) {
        const uint32_t k[3] = {shape == GXM_IM_LIST ? order[t * 3] : shape == GXM_IM_FAN ? order[0] : order[t], shape == GXM_IM_LIST ? order[t * 3 + 1] : order[t + 1],
                               shape == GXM_IM_LIST ? order[t * 3 + 2] : order[t + 2]};
        uint32_t open[3], opens = 0;
        for (int j = 0; j < 3; j++)
            if (!done[k[j]]) open[opens++] = k[j];
        if (opens == 0) continue;
        const float e1x = at[k[1]][0] - at[k[0]][0], e1y = at[k[1]][1] - at[k[0]][1];
        const float e2x = at[k[2]][0] - at[k[0]][0], e2y = at[k[2]][1] - at[k[0]][1];
        const float det = e1x * e2y - e1y * e2x;
        if (fabsf(det) < 1.0f / 256.0f) continue;
        for (int a = 0; a < 7; a++) {
            const float a0 = *vertex_attribute(&before[k[0]], a);
            const float d1 = *vertex_attribute(&before[k[1]], a) - a0, d2 = *vertex_attribute(&before[k[2]], a) - a0;
            const float perX = (d1 * e2y - d2 * e1y) / det, perY = (d2 * e1x - d1 * e2x) / det;
            for (uint32_t o = 0; o < opens; o++)
                *vertex_attribute(&v[open[o]], a) = *vertex_attribute(&before[open[o]], a) + perX * shift[open[o]][0] + perY * shift[open[o]][1];
        }
        done[k[0]] = done[k[1]] = done[k[2]] = 1;
    }
    free(before);
    free(done);
}

static float reference(GxmImVertex *out, const uint8_t *in, size_t stride, uint32_t vertexCount, const uint16_t *order, uint32_t count, GxmImShape shape,
                       float canvasW, float canvasH, int pixelsW, int pixelsH, const float material[4])
{
    float (*at)[2] = malloc(vertexCount * sizeof *at), (*shift)[2] = malloc(vertexCount * sizeof *shift);
    for (uint32_t i = 0; i < vertexCount; i++) {
        const float *f = (const float *)(in + i * stride);
        const float gx = gxm_floorf(f[0] * 16.0f) / 16.0f, gy = gxm_floorf(f[1] * 16.0f) / 16.0f;
        const float x = gx + 0.5f, y = gy + 0.5f;
        const float depth = (1.0f - gxm_minf(gxm_maxf(f[2], 0.0f), 65535.0f) / 65535.0f) * 0.999f;
        const float ex = gxm_cell_edge(gx, (int)canvasW, pixelsW), ey = gxm_cell_edge(gy, (int)canvasH, pixelsH);
        const float p[4] = {ex / (float)pixelsW * 2.0f - 1.0f, 1.0f - ey / (float)pixelsH * 2.0f, depth * 2.0f - 1.0f, 1.0f};
        at[i][0] = gx;
        at[i][1] = gy;
        shift[i][0] = ex * canvasW / (float)pixelsW - x;
        shift[i][1] = ey * canvasH / (float)pixelsH - y;
        const float c[4] = {f[8] / 255.0f, f[9] / 255.0f, f[10] / 255.0f, f[11] / 255.0f};
        memcpy(out[i].pos, p, sizeof p);
        memcpy(out[i].col, c, sizeof c);
        out[i].uv[0] = f[4];
        out[i].uv[1] = f[5];
        out[i].fog = 1.0f;
    }
    keep_attribute_field(out, at, shift, vertexCount, order, count, shape);
    float alphaMin = 1.0f;
    for (uint32_t i = 0; i < vertexCount; i++) {
        for (int k = 0; k < 4; k++) out[i].col[k] *= material[k];
        if (alphaMin >= 0.0f) alphaMin = out[i].col[3] >= 0.0f ? gxm_minf(alphaMin, out[i].col[3]) : -1.0f;
    }
    free(at);
    free(shift);
    return alphaMin;
}

static uint32_t bits(float x)
{
    uint32_t u;
    memcpy(&u, &x, sizeof u);
    return u;
}
static int same(float a, float b) { return bits(a) == bits(b) || (a == 0.0f && b == 0.0f); }

static unsigned sDraws, sVertices, sRectangles;

static void compare(const uint8_t *in, size_t stride, uint32_t vertexCount, const uint16_t *order, uint32_t count, GxmImShape shape, int inOrder, float canvasW,
                    float canvasH, int pixelsW, int pixelsH, const float material[4], const char *what)
{
    const uint32_t room = gxm_im2d_room(vertexCount);
    GxmImVertex *old = malloc(room * sizeof *old), *new = malloc(room * sizeof *new);
    void *scratch = malloc(gxm_im2d_scratch(vertexCount));
    memset(scratch, 0xa5, gxm_im2d_scratch(vertexCount));
    const GxmCanvas canvas = gxm_canvas(canvasW, canvasH, pixelsW, pixelsH);
    const float least = reference(old, in, stride, vertexCount, order, count, shape, canvasW, canvasH, pixelsW, pixelsH, material);
    const float got = gxm_im2d_vertices(new, in, stride, vertexCount, order, count, shape, inOrder, &canvas, material, scratch);
    CHECK(same(least, got), "%s: alphaMin %a, was %a\n", what, got, least);
    for (uint32_t i = 0; i < vertexCount; i++)
        for (size_t k = 0; k < sizeof *old / sizeof(float); k++) {
            const float a = ((const float *)&old[i])[k], b = ((const float *)&new[i])[k];
            CHECK(same(a, b), "%s: draw %u vertex %u of %u float %u: %a, was %a\n", what, sDraws, i, vertexCount, (unsigned)k, b, a);
        }
    if (shape == GXM_IM_STRIP && count == 4 && vertexCount == 4 && inOrder) {
        const float *f[4];
        for (int k = 0; k < 4; k++) f[k] = (const float *)(in + (size_t)k * stride);
        float unused;
        sRectangles += (unsigned)gxm_im2d_rectangle(new, f, &canvas, gxm_four_load(material), &unused);
    }
    sDraws++;
    sVertices += vertexCount;
    free(old);
    free(new);
    free(scratch);
}

static uint32_t next(void)
{
    static uint32_t x = 2463534242u;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return x;
}
static float unit(void) { return (float)(next() >> 8) / 16777216.0f; }

/* The two divisions by a power of two less one, and the target sizes', over every significand; the edge over every GS pixel. */
static void check_lanes(void)
{
    const GxmCanvas c = gxm_canvas(640.0f, 448.0f, 960, 544);
    for (uint32_t m = 0; m < 1u << 23; m += 4) {
        float p[4], got[4];
        for (uint32_t k = 0; k < 4; k++) p[k] = 1.0f + (float)(m + k) / 8388608.0f;
        const GxmFour four = gxm_four_load(p);
        const GxmFour quotient[4] = {gxm_over_255(four, c.over), gxm_over_65535(four, c.over), gxm_over_half_width(four, c.size), gxm_over_half_height(four, c.size)};
        static const float divisor[4] = {255.0f, 65535.0f, 960.0f, 544.0f};
        for (int q = 0; q < 4; q++) {
            gxm_four_store(got, quotient[q]);
            for (int k = 0; k < 4; k++) CHECK(bits(got[k]) == bits(p[k] / divisor[q]), "%a / %g: %a\n", p[k], divisor[q], got[k]);
        }
    }
    static const int kSizes[][2] = {{640, 960}, {448, 544}, {512, 960}, {448, 960}, {640, 544}, {480, 544}, {320, 960}};
    for (unsigned s = 0; s < sizeof kSizes / sizeof *kSizes; s++) {
        const int cells = kSizes[s][0], pixels = kSizes[s][1];
        const GxmFour cell = gxm_canvas((float)cells, (float)cells, pixels, pixels).cellX;
        for (int i = -5000 * 16; i <= 5000 * 16; i += 4) {
            float x[4], edge[4];
            for (int k = 0; k < 4; k++) x[k] = (float)(i + k) / 16.0f;
            gxm_four_store(edge, gxm_four_edge(gxm_four_load(x), cell, gxm_four_all((float)pixels)));
            for (int k = 0; k < 4; k++)
                CHECK(edge[k] == gxm_cell_edge(x[k], cells, pixels), "edge of %g, %d on %d: %g\n", x[k], cells, pixels, edge[k]);
        }
    }
}

static float place(int kind, float size)
{
    switch (kind) {
    case 0: return floorf(unit() * size);
    case 1: return unit() * size;
    case 2: return unit() * size * 4.0f - size * 1.5f;
    case 3: return (unit() - 0.5f) * 20000.0f;
    default: return (float)(next() & 1023u) / 16.0f - 8.0f;
    }
}

static void check_random(unsigned rounds)
{
    static float in[64][16];
    static uint16_t order[192];
    for (unsigned r = 0; r < rounds; r++) {
        const uint32_t mode = next() % 8u;
        const int quad = mode < 5u;
        const uint32_t count = quad ? 4u : 1u + next() % 64u;
        const int kind = (int)(next() % 5u);
        const int wide = (next() & 7u) == 0;
        for (uint32_t i = 0; i < count; i++) {
            float *f = in[i];
            f[0] = place(kind, 640.0f), f[1] = place(kind, 448.0f);
            f[2] = (next() & 1u) ? (float)(next() & 0xffffu) : unit() * 70000.0f - 1000.0f;
            f[3] = unit(), f[6] = unit(), f[7] = unit();
            f[4] = unit() * 1.5f - 0.25f, f[5] = unit();
            for (int k = 0; k < 4; k++) f[8 + k] = wide ? unit() * 300.0f - 10.0f : (float)(next() & 255u);
            if (i > 0 && (next() & 3u)) f[2] = in[0][2];
            if (i > 0 && (quad || (next() & 3u))) memcpy(&f[8], &in[0][8], 16), f[2] = in[0][2];
        }
        if (quad && mode < 4u) { /* a rectangle, sides down (A) or across (B) first */
            const int b = mode == 3u;
            for (uint32_t i = 0; i < 4; i++) {
                const uint32_t across = b ? i >> 1 : i & 1u, down = b ? i & 1u : i >> 1;
                in[i][0] = in[across * 3][0], in[i][4] = in[across * 3][4];
                in[i][1] = in[down * 3][1], in[i][5] = in[down * 3][5];
            }
            if (b) memcpy(in[1], (float[2]){in[0][0], in[3][1]}, 8), memcpy(in[2], (float[2]){in[3][0], in[0][1]}, 8);
        }
        if (quad && next() % 4u == 0) { /* one thing that is not a rectangle's */
            static const int kOther[8] = {0, 1, 2, 4, 5, 8, 10, 11};
            in[next() & 3u][kOther[next() & 7u]] += 0.0625f * (float)(1u + (next() & 15u));
        }
        const GxmImShape shape = quad ? GXM_IM_STRIP : (GxmImShape)(next() % 3u);
        const int inOrder = quad ? (next() & 7u) != 0 : 0;
        const uint32_t corners = quad ? 4u : shape == GXM_IM_LIST ? 3u * (1u + next() % 64u) : 1u + next() % 128u;
        for (uint32_t i = 0; i < corners; i++) order[i] = (uint16_t)(inOrder ? i : next() % count);
        float material[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        for (int k = 0; k < 4 && (next() & 1u); k++) material[k] = (float)(next() & 255u) / 255.0f;
        const int other = (next() & 15u) == 0;
        compare((const uint8_t *)in, sizeof in[0], count, order, corners, shape, inOrder, other ? 512.0f : 640.0f, 448.0f, 960, other ? 540 : 544, material, "random");
    }
}

static void check_capture(const char *path)
{
    FILE *file = fopen(path, "rb");
    CHECK(file != NULL, "%s: cannot open\n", path);
    fseek(file, 0, SEEK_END);
    const long size = ftell(file);
    rewind(file);
    uint8_t *data = malloc((size_t)size);
    CHECK(fread(data, 1, (size_t)size, file) == (size_t)size, "%s: cannot read\n", path);
    fclose(file);
    float canvasW = 0.0f, canvasH = 0.0f;
    for (long at = 0; at + 8 <= size;) {
        const P4PktChunk *chunk = (const P4PktChunk *)(data + at);
        const uint8_t *body = data + at + sizeof *chunk;
        at += (long)(sizeof *chunk + chunk->size);
        if (chunk->tag == P4PKT_FILE) canvasW = (float)((const P4PktFile *)body)->canvasWidth, canvasH = (float)((const P4PktFile *)body)->canvasHeight;
        const P4PktDrawIm *im = (const P4PktDrawIm *)body;
        if (chunk->tag != P4PKT_DRAW_IM2D || im->primitive < 4u || im->primitive > 6u || im->vertexCount == 0) continue;
        const uint8_t *vertices = (const uint8_t *)(im + 1), *indices = vertices + im->vertexCount * im->vertexSize;
        const uint32_t count = im->indexCount > 0 ? im->indexCount : im->vertexCount;
        uint16_t *order = malloc(count * sizeof *order);
        for (uint32_t i = 0; i < count; i++) {
            uint32_t index = i;
            if (im->indexCount > 0) index = 0, memcpy(&index, indices + i * im->indexSize, im->indexSize);
            order[i] = (uint16_t)(index < im->vertexCount ? index : 0);
        }
        float material[4];
        for (int k = 0; k < 4; k++) material[k] = (float)((im->state.materialColour >> (8 * k)) & 0xffu) / 255.0f;
        compare(vertices, im->vertexSize, im->vertexCount, order, count, (GxmImShape)(im->primitive - 4u), im->indexCount == 0, canvasW, canvasH, 960, 544, material, path);
        free(order);
    }
    free(data);
}

int main(int argc, char **argv)
{
    check_lanes();
    check_random(400000);
    printf("random: %u draws, %u vertices, %u by the rectangle path\n", sDraws, sVertices, sRectangles);
    CHECK(sRectangles > 50000, "too few rectangles\n");
    sDraws = sVertices = sRectangles = 0;
    for (int i = 1; i < argc; i++) check_capture(argv[i]);
    if (argc > 1) printf("captures: %d, %u draws, %u vertices, %u by the rectangle path\n", argc - 1, sDraws, sVertices, sRectangles);
    printf("gxm_im2d_test: ok\n");
    return 0;
}
