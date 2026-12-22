/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_support_test.c -lm -o gxm_support_test && ./gxm_support_test */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../../../src/render/gxm/support.h"

#define W 64
#define H 64

static uint8_t sPalette[256 * 4];
static uint8_t sTexels[W * H];
static uint8_t sAlpha[H][W];

static uint32_t sSeed = 12345u;
static uint32_t next(void)
{
    sSeed = sSeed * 1664525u + 1013904223u;
    return sSeed >> 8;
}
static float uniform(float lo, float hi) { return lo + (hi - lo) * (float)(next() & 0xffffffu) / (float)0x1000000; }

/* Entry 0 transparent, every other entry with alpha; texel (x, y) gets entry 1 where alpha[y][x]. */
static void texture(int depth)
{
    memset(sPalette, 0, sizeof sPalette);
    for (int i = 1; i < 256; i++) sPalette[i * 4 + 3] = (uint8_t)(i % 200 + 1);
    memset(sTexels, 0, sizeof sTexels);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            if (!sAlpha[y][x]) continue;
            if (depth == 8) sTexels[y * W + x] = 1;
            else sTexels[y * (W / 2) + x / 2] |= (uint8_t)(x % 2 == 0 ? 1 : 1 << 4);
        }
}

/* The texture's support, as upload_raster finds it: its cells above alpha 0, then their outline. */
static int support(int depth, GxmSupportVertex *outline, float *area)
{
    int lo[H + 1], hi[H + 1];
    gxm_alpha_cells(sPalette, sTexels, depth, W, H, 0, lo, hi);
    return gxm_cells_support(lo, hi, W, H, outline, area);
}

static int address(int i, int n, int mode)
{
    if (i >= 0 && i < n) return i;
    if (mode == 0) return (i + n) % n;
    return i < 0 ? 0 : n - 1; /* clamp, and mirror one texel past an edge */
}

/* Any of the four bilinear taps at uv has alpha, in any addressing mode. */
static int taps_alpha(float u, float v)
{
    const float s = u * W - 0.5f, t = v * H - 0.5f;
    const int i = (int)floorf(s), j = (int)floorf(t);
    for (int mode = 0; mode < 2; mode++)
        for (int dj = 0; dj < 2; dj++)
            for (int di = 0; di < 2; di++)
                if (sAlpha[address(j + dj, H, mode)][address(i + di, W, mode)]) return 1;
    return 0;
}

/* (x, y) in a convex polygon of either winding, its edges included; a repeated vertex is a zero-length edge and says nothing. */
static int inside(const float (*poly)[2], int n, float x, float y)
{
    float sign = 0.0f;
    for (int k = 0; k < n; k++) {
        const float *a = poly[k], *b = poly[(k + 1) % n];
        const float c = (b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]);
        if (c == 0.0f) continue;
        if (sign == 0.0f) sign = c;
        else if ((c > 0.0f) != (sign > 0.0f)) return 0;
    }
    return 1;
}

static int convex(const float (*poly)[2], int n)
{
    float sign = 0.0f;
    for (int k = 0; k < n; k++) {
        const float c = gxm_support_cross(poly[k], poly[(k + 1) % n], poly[(k + 2) % n]);
        if (fabsf(c) < 1e-9f) continue;
        if (sign == 0.0f) sign = c;
        else if ((c > 0.0f) != (sign > 0.0f)) return 0;
    }
    return 1;
}

/* Misses: UVs with alpha outside the hull (the outline's points), then pixel centres of random quads with alpha outside the polygon at
 * `margin`. */
static int misses(const GxmSupportVertex *outline, int count, float margin, int quads)
{
    float hull[GXM_SUPPORT_MAX][2];
    for (int k = 0; k < count; k++) {
        hull[k][0] = outline[k].u;
        hull[k][1] = outline[k].v;
    }
    int missed = 0;
    for (int k = 0; k < 20000; k++) {
        const float u = uniform(-0.5f / W, 1.0f + 0.5f / W), v = uniform(-0.5f / H, 1.0f + 0.5f / H);
        if (taps_alpha(u, v) && !inside((const float (*)[2])hull, count, u, v)) missed++;
    }
    for (int q = 0; q < quads; q++) {
        /* A rotated, scaled, possibly mirrored and stretched quad, UVs 0..1 on its corners, as date94's DistortParticle quads */
        const float cx = uniform(100.0f, 800.0f), cy = uniform(100.0f, 400.0f), size = uniform(8.0f, 300.0f), angle = uniform(0.0f, 6.2832f);
        const float sx = next() & 1 ? 1.0f : -1.0f, stretch = uniform(0.5f, 2.0f);
        float screen[4][2], uv[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
        for (int i = 0; i < 4; i++) {
            const float a = (uv[i][0] - 0.5f) * size * sx, b = (uv[i][1] - 0.5f) * size * stretch;
            screen[i][0] = floorf((cx + a * cosf(angle) - b * sinf(angle)) * 16.0f) / 16.0f;
            screen[i][1] = floorf((cy + a * sinf(angle) + b * cosf(angle)) * 16.0f) / 16.0f;
        }
        const uint16_t corner[2][3] = {{0, 1, 2}, {1, 2, 3}};
        float poly[GXM_SUPPORT_MAX][2];
        const int n = gxm_support_polygon(outline, count, W, H, (const float (*)[2])screen, (const float (*)[2])uv, corner, 2, margin, poly);
        assert(n == count);
        if (margin > 0.0f) assert(convex((const float (*)[2])poly, n));
        for (int t = 0; t < 2; t++) {
            const float *p0 = screen[corner[t][0]], *p1 = screen[corner[t][1]], *p2 = screen[corner[t][2]];
            const float det = (p1[0] - p0[0]) * (p2[1] - p0[1]) - (p2[0] - p0[0]) * (p1[1] - p0[1]);
            const float x0 = fminf(p0[0], fminf(p1[0], p2[0])), x1 = fmaxf(p0[0], fmaxf(p1[0], p2[0]));
            const float y0 = fminf(p0[1], fminf(p1[1], p2[1])), y1 = fmaxf(p0[1], fmaxf(p1[1], p2[1]));
            for (float y = floorf(y0) + 0.5f; y < y1; y += 1.0f)
                for (float x = floorf(x0) + 0.5f; x < x1; x += 1.0f) {
                    const float b1 = ((x - p0[0]) * (p2[1] - p0[1]) - (p2[0] - p0[0]) * (y - p0[1])) / det;
                    const float b2 = ((p1[0] - p0[0]) * (y - p0[1]) - (x - p0[0]) * (p1[1] - p0[1])) / det;
                    if (b1 < 0.0f || b2 < 0.0f || b1 + b2 > 1.0f) continue;
                    const float *q0 = uv[corner[t][0]], *q1 = uv[corner[t][1]], *q2 = uv[corner[t][2]];
                    const float u = q0[0] + b1 * (q1[0] - q0[0]) + b2 * (q2[0] - q0[0]), v = q0[1] + b1 * (q1[1] - q0[1]) + b2 * (q2[1] - q0[1]);
                    if (taps_alpha(u, v) && !inside((const float (*)[2])poly, n, x, y)) missed++;
                }
        }
    }
    return missed;
}

/* (u, v) in band k grown by a and b. */
static int in_band(const GxmSupportBand *band, int count, float a, float b, float u, float v)
{
    for (int k = 0; k < count; k++)
        if (u >= band[k].u0 - a && u <= band[k].u1 + a && v >= band[k].v0 - b && v <= band[k].v1 + b) return 1;
    return 0;
}

/* Misses of the bands: UVs with alpha outside every band, then pixel centres of random quads (as misses draws them, and with a w per quad,
 * as a PTank sprite's clip-space corners) with alpha outside every band's corners at `margin`, as gxm.c cut_to_cells maps them. */
static int band_misses(const GxmSupportBand *band, int count, float margin, int quads)
{
    int missed = 0;
    for (int k = 0; k < 20000; k++) {
        const float u = uniform(-0.5f / W, 1.0f + 0.5f / W), v = uniform(-0.5f / H, 1.0f + 0.5f / H);
        if (taps_alpha(u, v) && !in_band(band, count, 0.0f, 0.0f, u, v)) missed++;
    }
    float (*corners)[2] = malloc((size_t)count * 4 * sizeof *corners);
    for (int q = 0; q < quads; q++) {
        const float cx = uniform(-400.0f, 1400.0f), cy = uniform(-300.0f, 800.0f), size = uniform(8.0f, 4000.0f), angle = uniform(0.0f, 6.2832f);
        const float w = uniform(1.0f, 400.0f);
        float screen[4][2], uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        for (int i = 0; i < 4; i++) {
            const float a = (uv[i][0] - 0.5f) * size, b = (uv[i][1] - 0.5f) * size;
            /* clip space and back, as the GPU and cut_to_cells see the corner */
            const float clipX = ((cx + a * cosf(angle) - b * sinf(angle)) / 480.0f - 1.0f) * w, clipY = (1.0f - (cy + a * sinf(angle) + b * cosf(angle)) / 272.0f) * w;
            screen[i][0] = (clipX / w + 1.0f) * 0.5f * 960.0f;
            screen[i][1] = (1.0f - clipY / w) * 0.5f * 544.0f;
        }
        const uint16_t corner[2][3] = {{0, 2, 1}, {0, 3, 2}};
        float map[6], ga, gb;
        assert(gxm_support_map(W, H, (const float (*)[2])screen, (const float (*)[2])uv, corner, 2, margin, map, &ga, &gb));
        for (int k = 0; k < count; k++) {
            const float u0 = band[k].u0 - ga, u1 = band[k].u1 + ga, v0 = band[k].v0 - gb, v1 = band[k].v1 + gb;
            const GxmFour u = {{u0, u1, u1, u0}}, v = {{v0, v0, v1, v1}};
            const GxmCellClip clip = gxm_cell_clip(map, 480.0f, 272.0f);
            const GxmFour x = gxm_cell_x(&clip, u, v), y = gxm_cell_y(&clip, u, v);
            for (int i = 0; i < 4; i++) {
                assert(x.at[i] == (map[0] + map[1] * u.at[i] + map[2] * v.at[i]) / 480.0f - 1.0f);
                assert(y.at[i] == 1.0f - (map[3] + map[4] * u.at[i] + map[5] * v.at[i]) / 272.0f);
                corners[k * 4 + i][0] = x.at[i];
                corners[k * 4 + i][1] = y.at[i];
            }
        }
        for (int t = 0; t < 2; t++) {
            const float *p0 = screen[corner[t][0]], *p1 = screen[corner[t][1]], *p2 = screen[corner[t][2]];
            const float det = (p1[0] - p0[0]) * (p2[1] - p0[1]) - (p2[0] - p0[0]) * (p1[1] - p0[1]);
            const float x0 = fmaxf(0.0f, fminf(p0[0], fminf(p1[0], p2[0]))), x1 = fminf(960.0f, fmaxf(p0[0], fmaxf(p1[0], p2[0])));
            const float y0 = fmaxf(0.0f, fminf(p0[1], fminf(p1[1], p2[1]))), y1 = fminf(544.0f, fmaxf(p0[1], fmaxf(p1[1], p2[1])));
            for (float y = floorf(y0) + 0.5f; y < y1; y += 3.0f)
                for (float x = floorf(x0) + 0.5f; x < x1; x += 3.0f) {
                    const float b1 = ((x - p0[0]) * (p2[1] - p0[1]) - (p2[0] - p0[0]) * (y - p0[1])) / det;
                    const float b2 = ((p1[0] - p0[0]) * (y - p0[1]) - (x - p0[0]) * (p1[1] - p0[1])) / det;
                    if (b1 < 0.0f || b2 < 0.0f || b1 + b2 > 1.0f) continue;
                    const float *q0 = uv[corner[t][0]], *q1 = uv[corner[t][1]], *q2 = uv[corner[t][2]];
                    const float u = q0[0] + b1 * (q1[0] - q0[0]) + b2 * (q2[0] - q0[0]), v = q0[1] + b1 * (q1[1] - q0[1]) + b2 * (q2[1] - q0[1]);
                    if (!taps_alpha(u, v)) continue;
                    int in = 0;
                    for (int k = 0; k < count && !in; k++) in = inside((const float (*)[2])&corners[k * 4], 4, x / 480.0f - 1.0f, 1.0f - y / 272.0f);
                    missed += !in;
                }
        }
    }
    free(corners);
    return missed;
}

static void blob(void)
{
    memset(sAlpha, 0, sizeof sAlpha);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) sAlpha[y][x] = ((float)x - 31.5f) * ((float)x - 31.5f) + ((float)y - 34.5f) * ((float)y - 34.5f) < 26.0f * 26.0f;
}

/* gxm_over_half_width and _height against the division, for every significand (the exponent and the sign only scale both sides) and half
 * the size of several targets. */
static void divides_exactly(void)
{
    static const float halves[][2] = {{480.0f, 272.0f}, {240.0f, 136.0f}, {320.0f, 224.0f}, {341.5f, 1023.5f}};
    for (unsigned h = 0; h < sizeof halves / sizeof *halves; h++) {
        const float *by = halves[h];
        const GxmFour half = gxm_four(by[0], by[1], 1.0f / by[0], 1.0f / by[1]);
        for (uint32_t bits = 0x44000000u; bits < 0x44800000u; bits += 4u) {
            GxmFour p;
            for (uint32_t k = 0; k < 4; k++) memcpy(&p.at[k], &(uint32_t){bits + k}, sizeof *p.at);
            const GxmFour x = gxm_over_half_width(p, half), y = gxm_over_half_height(p, half);
            for (int k = 0; k < 4; k++) assert(x.at[k] == p.at[k] / by[0] && y.at[k] == p.at[k] / by[1]);
        }
    }
}

int main(void)
{
    divides_exactly();
    int shapes = 0;
    for (int shape = 0; shape < 7; shape++) {
        memset(sAlpha, 0, sizeof sAlpha);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const float dx = (float)x - 31.5f, dy = (float)y - 34.5f;
                if (shape == 0) sAlpha[y][x] = dx * dx + dy * dy < 26.0f * 26.0f; /* r37's soft blob */
                if (shape == 1) sAlpha[y][x] = dx * dx / 4.0f + dy * dy < 12.0f * 12.0f;
                if (shape == 2) sAlpha[y][x] = x == 0 && y > 20 && y < 30; /* on the left edge: wraps to the right */
                if (shape == 3) sAlpha[y][x] = y == H - 1 && x > 10 && x < 13; /* on the bottom edge: wraps to the top */
                if (shape == 4) sAlpha[y][x] = (next() % 97) == 0 && x > 8 && x < 50 && y > 5 && y < 40; /* scattered texels */
                if (shape == 5) sAlpha[y][x] = x == 40 && y == 20; /* a single texel */
                if (shape == 6) sAlpha[y][x] = x >= 20 && x < 30 && y >= 10 && y < 50; /* a rectangle: edges along both axes */
            }
        for (int depth = 4; depth <= 8; depth += 4) {
            texture(depth);
            GxmSupportVertex outline[GXM_SUPPORT_MAX];
            float area;
            const int count = support(depth, outline, &area);
            if (count == 0) continue; /* nothing to clip to: the draw stays whole */
            assert(area > 0.0f && area <= GXM_SUPPORT_MAX_AREA);
            shapes++;
            const int missed = misses(outline, count, 0.5f, 40);
            if (missed) printf("shape %d depth %d: %d samples with alpha outside the support\n", shape, depth, missed);
            assert(missed == 0);
        }
    }
    assert(shapes >= 10);

    /* The checks see a support one texel too tight (the blob's outline moved a texel towards its centre), and a polygon shrunk by half a
     * pixel instead of grown. */
    blob();
    texture(8);
    GxmSupportVertex outline[GXM_SUPPORT_MAX];
    float area;
    const int count = support(8, outline, &area);
    assert(count > 0 && misses(outline, count, 0.5f, 40) == 0);
    assert(misses(outline, count, -0.5f, 40) > 0);
    for (int k = 0; k < count; k++) {
        const float du = outline[k].u - 0.5f, dv = outline[k].v - 0.55f, length = sqrtf(du * du + dv * dv);
        outline[k].u -= du / length / W;
        outline[k].v -= dv / length / H;
    }
    assert(misses(outline, count, 0.5f, 0) > 0);

    /* The bands hold every sample with alpha, on every shape, as the hull does; and keep out what the hull cannot: two blobs one above the
     * other leave the rows between them out, and the bands' area is below the hull's. */
    for (int shape = 0; shape < 3; shape++) {
        memset(sAlpha, 0, sizeof sAlpha);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const float dx = (float)x - 31.5f, dy = (float)y - 34.5f;
                if (shape == 0) sAlpha[y][x] = dx * dx + dy * dy < 26.0f * 26.0f;
                if (shape == 1) sAlpha[y][x] = (x == 0 && y > 20 && y < 30) || (y == H - 1 && x > 10 && x < 13); /* both edges: wraps */
                if (shape == 2) sAlpha[y][x] = (dx * dx + (y - 12.0f) * (y - 12.0f) < 64.0f) || ((x - 10.0f) * (x - 10.0f) + (y - 50.0f) * (y - 50.0f) < 64.0f);
            }
        for (int depth = 4; depth <= 8; depth += 4) {
            texture(depth);
            GxmSupportBand band[H + 1];
            float bandArea;
            const int bands = gxm_alpha_bands(sPalette, sTexels, depth, W, H, 0, band, &bandArea);
            assert(bands > 0 && bands <= H + 1 && bandArea > 0.0f);
            const int missed = band_misses(band, bands, 0.5f, 40);
            if (missed) printf("bands shape %d depth %d: %d samples with alpha outside the bands\n", shape, depth, missed);
            assert(missed == 0);
            if (shape == 2) {
                assert(!in_band(band, bands, 0.0f, 0.0f, 0.5f, 31.0f / H));
                GxmSupportVertex hull[GXM_SUPPORT_MAX];
                float hullArea;
                support(depth, hull, &hullArea);
                assert(bandArea < hullArea);
            }
        }
    }
    memset(sAlpha, 0, sizeof sAlpha);
    texture(8);
    GxmSupportBand none[H + 1];
    float noneArea;
    assert(gxm_alpha_bands(sPalette, sTexels, 8, W, H, 0, none, &noneArea) == 0);
    /* The check sees bands shrunk by a texel, and corners shrunk by half a pixel instead of grown. */
    blob();
    texture(8);
    GxmSupportBand band[H + 1];
    float bandArea;
    const int bands = gxm_alpha_bands(sPalette, sTexels, 8, W, H, 0, band, &bandArea);
    assert(band_misses(band, bands, -0.5f, 40) > 0);
    for (int k = 0; k < bands; k++) {
        band[k].u0 += 1.0f / W;
        band[k].u1 -= 1.0f / W;
    }
    assert(band_misses(band, bands, 0.5f, 0) > 0);

    /* A texel alpha at or under dead counts as none: the blob's texels take alpha 10 in a ring around a disc of alpha 200; with dead 10 the
     * bands hold every sample the disc reaches, and less than with dead 0. */
    float alive[2];
    for (int k = 0; k < 2; k++) {
        texture(8);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const float dx = (float)x - 31.5f, dy = (float)y - 34.5f;
                if (sAlpha[y][x]) sTexels[y * W + x] = dx * dx + dy * dy < 12.0f * 12.0f ? 2 : 1;
            }
        sPalette[1 * 4 + 3] = 10;
        sPalette[2 * 4 + 3] = 200;
        GxmSupportBand cut[H + 1];
        const int count = gxm_alpha_bands(sPalette, sTexels, 8, W, H, k == 0 ? 0 : 10, cut, &alive[k]);
        assert(count > 0);
        if (k == 1) {
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) sAlpha[y][x] = sTexels[y * W + x] == 2;
            assert(band_misses(cut, count, 0.5f, 40) == 0);
        }
    }
    assert(alive[1] < alive[0] * 0.5f);

    /* gxm_dead_alpha against GL's alpha (p4gl_im3d.c IM3D_FS_MAIN: the vertex colour times the material colour times the texel, floored on
     * the GS's scale): for every RenderWare vertex and material alpha, each texel alpha up to dead gives 0 with 1e-5 of float error to
     * spare, and the next one gives 1 or comes within 1/16 of a step of it. */
    for (int va = 0; va < 256; va++)
        for (int ma = 0; ma < 256; ma++) {
            const float vertex = (float)va / 255.0f * ((float)ma / 255.0f);
            const int dead = gxm_dead_alpha(vertex);
            for (int b = 0; b <= dead; b++)
                assert(floorf(floorf((float)b / 255.0f * vertex * (1.0f + 1e-5f) * 128.0f + 1.0f / 256.0f)) == 0.0f);
            if (dead < 255) assert((float)(dead + 1) / 255.0f * vertex * 128.0f + 1.0f / 256.0f >= 1.0f - 1.0f / 16.0f);
        }
    assert(gxm_dead_alpha(0.0f) == 255 && gxm_dead_alpha(1.0f) == 1);

    printf("gxm_support_test: ok (%d supports, bands)\n", shapes);
    return 0;
}
