// The measures of closeups.py, which builds and loads this file. Pictures are RGB, 8 bits, the original's first.
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { CELL = 6, REACH = 3, NEAR = 2, REGIONS_X = 5, REGIONS_Y = 3 };
enum { EDGE, COLOUR, LOST, EXTRA, LIGHT, MEASURES };
typedef struct { float *c[3], *l, *gx, *gy, *high, *top, *low; } Picture;

static int clamp(int v, int most) { return v < 0 ? 0 : v > most ? most : v; }

static float length(float x, float y) { return sqrtf(x * x + y * y); }

// Puts into `out` for each pixel what `kind` makes of the 2r + 1 values about it, across and then down.
enum { MEAN, TENT, MOST, LEAST };
static void around(const float *in, float *out, int w, int h, int r, int kind) {
    float *t = malloc(sizeof(float) * w * h), *padded = malloc(sizeof(float) * (w + 2 * r));
    float share = 1.f / (kind == MEAN ? 2 * r + 1 : (r + 1) * (r + 1));
    for (int pass = 0; pass < 2; pass++)
        for (int y = 0; y < h; y++) {
            float *to = (pass ? out : t) + y * w;
            if (!pass) {
                memcpy(padded + r, in + y * w, sizeof(float) * w);
                for (int k = 0; k < r; k++) padded[k] = in[y * w], padded[r + w + k] = in[y * w + w - 1];
            }
            for (int k = -r; k <= r; k++) {
                const float *from = pass ? t + clamp(y + k, h - 1) * w : padded + r + k;
                float part = share * (kind == TENT ? r + 1 - abs(k) : 1);
                if (kind == MOST)
                    for (int x = 0; x < w; x++) to[x] = k == -r ? from[x] : fmaxf(to[x], from[x]);
                else if (kind == LEAST)
                    for (int x = 0; x < w; x++) to[x] = k == -r ? from[x] : fminf(to[x], from[x]);
                else
                    for (int x = 0; x < w; x++) to[x] = (k == -r ? 0 : to[x]) + part * from[x];
            }
        }
    free(t), free(padded);
}

static void finish(Picture *p, int w, int h) {
    float *wide = malloc(sizeof(float) * w * h);
    for (int i = 0; i < w * h; i++) p->l[i] = .3f * p->c[0][i] + .59f * p->c[1][i] + .11f * p->c[2][i];
    around(p->l, wide, w, h, 3, MEAN);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int i = y * w + x;
            p->gx[i] = p->l[y * w + clamp(x + 1, w - 1)] - p->l[y * w + clamp(x - 1, w - 1)];
            p->gy[i] = p->l[clamp(y + 1, h - 1) * w + x] - p->l[clamp(y - 1, h - 1) * w + x];
            p->high[i] = p->l[i] - wide[i];
        }
    around(p->high, p->top, w, h, NEAR, MOST);
    around(p->high, p->low, w, h, NEAR, LEAST);
    free(wide);
}

static Picture fresh(int w, int h) {
    float *m = malloc(sizeof(float) * w * h * 9);
    Picture p = {{m, m + w * h, m + 2 * w * h}, m + 3 * w * h, m + 4 * w * h, m + 5 * w * h, m + 6 * w * h, m + 7 * w * h, m + 8 * w * h};
    return p;
}

// Moves each region of b to where it fits a best, by parts of a pixel.
static void align(const Picture *a, const Picture *b, Picture *out, int w, int h) {
    for (int ry = 0; ry < REGIONS_Y; ry++)
        for (int rx = 0; rx < REGIONS_X; rx++) {
            int x0 = w * rx / REGIONS_X, x1 = w * (rx + 1) / REGIONS_X, y0 = h * ry / REGIONS_Y, y1 = h * (ry + 1) / REGIONS_Y;
            float cost[2 * REACH + 1][2 * REACH + 1], best = 1e30f;
            int bx = 0, by = 0;
            for (int dy = -REACH; dy <= REACH; dy++)
                for (int dx = -REACH; dx <= REACH; dx++) {
                    float s = 0;
                    for (int y = y0 + REACH; y < y1 - REACH; y += 4)
                        for (int x = x0 + REACH; x < x1 - REACH; x++) {
                            float d = a->high[y * w + x] - b->high[(y + dy) * w + x + dx];
                            s += fminf(d * d, 400);
                        }
                    s *= 1 + .01f * (abs(dx) + abs(dy));
                    cost[dy + REACH][dx + REACH] = s;
                    if (s < best) best = s, bx = dx, by = dy;
                }
            float fx = bx, fy = by;
            if (abs(bx) < REACH) {
                float l = cost[by + REACH][bx + REACH - 1], r = cost[by + REACH][bx + REACH + 1], d = l + r - 2 * best;
                if (d > 1e-3f) fx += .5f * (l - r) / d;
            }
            if (abs(by) < REACH) {
                float l = cost[by + REACH - 1][bx + REACH], r = cost[by + REACH + 1][bx + REACH], d = l + r - 2 * best;
                if (d > 1e-3f) fy += .5f * (l - r) / d;
            }
            int ix = floorf(fx), iy = floorf(fy);
            fx -= ix, fy -= iy;
            for (int c = 0; c < 3; c++)
                for (int y = y0; y < y1; y++) {
                    const float *p = b->c[c] + clamp(y + iy, h - 1) * w, *q = b->c[c] + clamp(y + iy + 1, h - 1) * w;
                    float *to = out->c[c] + y * w;
                    int from = x0 + ix < 0 ? -ix : x0, until = x1 + ix + 1 > w ? w - ix - 1 : x1;
                    for (int x = from; x < until; x++)
                        to[x] = (1 - fy) * ((1 - fx) * p[x + ix] + fx * p[x + ix + 1]) + fy * ((1 - fx) * q[x + ix] + fx * q[x + ix + 1]);
                    for (int x = x0; x < from; x++) to[x] = to[from];
                    for (int x = until; x < x1; x++) to[x] = to[until - 1];
                }
        }
    finish(out, w, h);
}

static int ascending(const void *a, const void *b) { return (*(const float *)a > *(const float *)b) - (*(const float *)a < *(const float *)b); }

// For each tile of 2x2 cells its measures between two pictures, and the largest in units of `scale`.
static void compare(const Picture *a, const Picture *b, int w, int h, const float *scale, float *score, float *measures) {
    int cw = w / CELL, ch = h / CELL, n = cw * ch;
    enum { DG, SG, R, G, B, LA, LB, SUMS };
    float *s = calloc(n * SUMS, sizeof(float)), *greys = malloc(sizeof(float) * n);
    float *row = malloc(sizeof(float) * w * SUMS);
    for (int y = 0; y < ch * CELL; y++) {
        for (int x = 0; x < w; x++) {
            int i = y * w + x;
            float ha = a->high[i], hb = b->high[i];
            row[DG * w + x] = length(a->gx[i] - b->gx[i], a->gy[i] - b->gy[i]);
            row[SG * w + x] = length(a->gx[i], a->gy[i]) + length(b->gx[i], b->gy[i]);
            row[R * w + x] = b->c[0][i] - a->c[0][i];
            row[G * w + x] = b->c[1][i] - a->c[1][i];
            row[B * w + x] = b->c[2][i] - a->c[2][i];
            row[LA * w + x] = fmaxf(0, fmaxf(ha - fmaxf(0, b->top[i]), fminf(0, b->low[i]) - ha) - 2);
            row[LB * w + x] = fmaxf(0, fmaxf(hb - fmaxf(0, a->top[i]), fminf(0, a->low[i]) - hb) - 2);
        }
        for (int k = 0; k < SUMS; k++)
            for (int x = 0; x < cw; x++)
                for (int i = 0; i < CELL; i++) s[(y / CELL * cw + x) * SUMS + k] += row[k * w + x * CELL + i];
    }
    for (int i = 0; i < n; i++) greys[i] = (s[i * SUMS + R] + s[i * SUMS + G] + s[i * SUMS + B]) / (3 * CELL * CELL);
    qsort(greys, n, sizeof(float), ascending);
    float brighter = greys[n / 2], area = 4 * CELL * CELL;
    for (int y = 0; y < ch - 1; y++)
        for (int x = 0; x < cw - 1; x++) {
            float t[SUMS], *m = measures + (y * cw + x) * MEASURES;
            for (int k = 0; k < SUMS; k++)
                t[k] = (s[(y * cw + x) * SUMS + k] + s[(y * cw + x + 1) * SUMS + k] + s[((y + 1) * cw + x) * SUMS + k] + s[((y + 1) * cw + x + 1) * SUMS + k]) / area;
            float grey = (t[R] + t[G] + t[B]) / 3;
            m[EDGE] = t[DG] * t[DG] / (t[SG] + 2);
            m[COLOUR] = fmaxf(fabsf(t[R] - grey), fmaxf(fabsf(t[G] - grey), fabsf(t[B] - grey)));
            m[LOST] = t[LA], m[EXTRA] = t[LB];
            m[LIGHT] = fabsf(grey - brighter);
            float most = 0;
            for (int k = 0; k < MEASURES; k++) most = fmaxf(most, m[k] / scale[k]);
            score[y * cw + x] = most;
        }
    free(s), free(greys), free(row);
}

// best: the score of each tile in the pair where it is least, minus half of what the most alike neighbours of one side differ. pair: that pair, i * n1 + j.
void judge(const unsigned char *rgb, int w, int h, int n0, int n1, const float *scale, float *best, float *measures, int *pair) {
    int cells = (w / CELL) * (h / CELL), n = n0 + n1;
    Picture *p = malloc(sizeof(Picture) * n), moved = fresh(w, h);
    float *score = calloc(cells, sizeof(float)), *m = calloc(cells * MEASURES, sizeof(float)), *own = malloc(2 * cells * sizeof(float)), *raw = malloc(sizeof(float) * w * h);
    for (int k = 0; k < n; k++) {
        p[k] = fresh(w, h);
        for (int c = 0; c < 3; c++) {
            for (int i = 0; i < w * h; i++) raw[i] = rgb[(size_t)k * w * h * 3 + i * 3 + c];
            around(raw, p[k].c[c], w, h, 1, TENT);
        }
        finish(&p[k], w, h);
    }
    for (int i = 0; i < cells; i++) best[i] = 1e9f, pair[i] = 0;
    for (int i = 0; i < n0; i++)
        for (int j = 0; j < n1; j++) {
            align(&p[i], &p[n0 + j], &moved, w, h);
            compare(&p[i], &moved, w, h, scale, score, m);
            for (int k = 0; k < cells; k++)
                if (score[k] < best[k]) best[k] = score[k], pair[k] = i * n1 + j, memcpy(measures + k * MEASURES, m + k * MEASURES, sizeof(float) * MEASURES);
        }
    for (int i = 0; i < 2 * cells; i++) own[i] = 1e9f;
    for (int k = 0; k + 1 < n; k++) {
        if (k + 1 == n0) continue;
        align(&p[k], &p[k + 1], &moved, w, h);
        compare(&p[k], &moved, w, h, scale, score, m);
        float *side = own + (k < n0 ? 0 : cells);
        for (int i = 0; i < cells; i++) side[i] = fminf(side[i], score[i]);
    }
    for (int i = 0; i < cells; i++) best[i] -= fmaxf(n0 > 1 ? own[i] : 0, n1 > 1 ? own[cells + i] : 0) / 2;
    for (int k = 0; k < n; k++) free(p[k].c[0]);
    free(p), free(moved.c[0]), free(score), free(m), free(own), free(raw);
}

// Puts each item, the best first, into the first group whose first item is at the same place of the same scene or looks alike on both sides.
int group(int n, int size, const unsigned char *looks, const int *scene, const int *x, const int *y, int near, float alike, int *label) {
    int *first = malloc(sizeof(int) * n), groups = 0;
    for (int i = 0; i < n; i++) {
        int g = 0;
        for (; g < groups; g++) {
            int f = first[g], d = 0;
            if (scene[f] == scene[i] && abs(x[f] - x[i]) <= near && abs(y[f] - y[i]) <= near) break;
            for (int k = 0; k < size; k++) d += abs(looks[i * size + k] - looks[f * size + k]);
            if (d < alike * size) break;
        }
        if (g == groups) first[groups++] = i;
        label[i] = g;
    }
    free(first);
    return groups;
}
