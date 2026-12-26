/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_fog_test.c -lm -o gxm_fog_test && ./gxm_fog_test
 * fog.h: over random rigid meshes, lit or with their own colour, the fog as two vertex colours parts from the fog per pixel by no more than
 * gxm_fog_bend_levels says, with one texture and with two; and the bound lets through the meshes it should. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../../src/render/gxm/fog.h"
#include "../../../src/render/p4gl_rigidlight.h"

enum { ROUNDS = 60000, VERTICES = 6, TRIANGLES = 4 };

static unsigned below(unsigned n)
{
    static uint32_t x = 88172645u;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return x % n;
}
static float in(float lo, float hi) { return lo + (hi - lo) * (float)below(1u << 20) / (float)((1u << 20) - 1u); }

typedef struct { float rows[12], clip[16], start, end, light[20], material[3]; int lit, uneven; } View;

static void view(View *v)
{
    float axis[3][3], size = in(0.2f, 3.0f), length = 0.0f;
    for (int k = 0; k < 3; k++) axis[0][k] = in(-1.0f, 1.0f), axis[1][k] = in(-1.0f, 1.0f);
    for (int k = 0; k < 3; k++) length += axis[0][k] * axis[0][k];
    for (int k = 0; k < 3; k++) axis[0][k] /= sqrtf(length);
    const float along = axis[0][0] * axis[1][0] + axis[0][1] * axis[1][1] + axis[0][2] * axis[1][2];
    length = 0.0f;
    for (int k = 0; k < 3; k++) axis[1][k] -= along * axis[0][k], length += axis[1][k] * axis[1][k];
    for (int k = 0; k < 3; k++) axis[1][k] /= sqrtf(length);
    for (int k = 0; k < 3; k++) axis[2][k] = axis[0][(k + 1) % 3] * axis[1][(k + 2) % 3] - axis[0][(k + 2) % 3] * axis[1][(k + 1) % 3];
    const int uneven = v->uneven = below(8) == 0; /* a placing that does not only turn */
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) v->rows[r * 4 + k] = axis[k][r] * size * (uneven ? in(0.3f, 3.0f) : 1.0f);
        v->rows[r * 4 + 3] = in(-500.0f, 500.0f);
    }
    for (int k = 0; k < 16; k++) v->clip[k] = in(-1.0f, 1.0f);
    v->start = in(-2000.0f, 2000.0f), v->end = v->start + (below(16) ? in(50.0f, 20000.0f) : 0.0f);
    v->lit = (int)below(2);
    const int bright = below(4) == 0;
    for (int k = 0; k < 20; k++) v->light[k] = 0.0f;
    for (int c = 0; c < 3; c++) {
        v->material[c] = below(3) ? 1.0f : in(0.0f, 1.0f);
        v->light[c] = bright ? in(0.7f, 1.2f) : in(0.0f, 0.5f);
        for (int l = 0; l < 2; l++) v->light[8 + l * 8 + c] = below(3) ? in(0.0f, 1.0f) : 0.0f;
    }
    float d[2][3], x[2][3], ltm[16] = {0.0f};
    for (int l = 0; l < 2; l++) {
        float n = 0.0f;
        for (int k = 0; k < 3; k++) d[l][k] = in(-1.0f, 1.0f), n += d[l][k] * d[l][k];
        for (int k = 0; k < 3; k++) d[l][k] /= sqrtf(n);
    }
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 3; k++) ltm[k * 4 + r] = v->rows[r * 4 + k];
    p4gl_rigid_lights(ltm, d, x);
    for (int l = 0; l < 2; l++) memcpy(v->light + 4 + l * 8, x[l], sizeof x[l]);
}

/* The mesh programs' colour and fog factor (gxm.c mesh_program_source). */
static float vertex(const View *v, const float *p, const float *n, const uint8_t *prelit, float colour[3])
{
    float at[3], turned[3], w = v->clip[15];
    for (int r = 0; r < 3; r++) {
        const float *m = v->rows + r * 4;
        at[r] = m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3];
        turned[r] = m[0] * n[0] + m[1] * n[1] + m[2] * n[2];
        w += v->clip[12 + r] * at[r];
    }
    for (int c = 0; c < 3; c++) {
        if (v->lit) {
            float sum = prelit[c] / 255.0f + v->light[c];
            for (int l = 0; l < 2; l++) {
                const float *d = v->light + 4 + l * 8;
                sum += v->light[8 + l * 8 + c] * fmaxf(-(d[0] * turned[0] + d[1] * turned[1] + d[2] * turned[2]), 0.0f);
            }
            colour[c] = fminf(sum, 1.0f) * v->material[c];
        } else {
            colour[c] = prelit[c] / 255.0f * v->material[c];
        }
    }
    return fminf(fmaxf((v->end - w) / fmaxf(v->end - v->start, 1e-3f), 0.0f), 1.0f);
}

static float mix(float a, float b, float f) { return a + (b - a) * f; }

int main(void)
{
    static const uint16_t kIndices[TRIANGLES * 3] = {0, 1, 2, 2, 1, 3, 2, 3, 4, 4, 3, 5};
    unsigned within[2] = {0, 0}, close = 0, saturated = 0, uneven = 0;
    for (unsigned round = 0; round < ROUNDS; round++) {
        View v;
        view(&v);
        float at[VERTICES * 3], normal[VERTICES * 3], colour[VERTICES][3], fog[VERTICES], worst = 0.0f;
        uint8_t prelit[VERTICES * 4];
        const float spread = in(1.0f, 300.0f), bend = below(3) ? in(0.0f, 1.5f) : 0.0f;
        const unsigned base = below(200), range = below(3) ? 1u + below(56) : 1u;
        float facing[3] = {in(-1.0f, 1.0f), in(-1.0f, 1.0f), in(-1.0f, 1.0f)};
        const int own = !v.lit || below(3); /* a lit geometry need not have a colour of its own */
        for (int i = 0; i < VERTICES; i++) {
            const float length = in(0.5f, 2.0f);
            for (int k = 0; k < 3; k++) {
                at[i * 3 + k] = in(-spread, spread), normal[i * 3 + k] = (facing[k] + in(-bend, bend)) * length;
                prelit[i * 4 + k] = (uint8_t)(own ? base + below(range) : 0u);
            }
            prelit[i * 4 + 3] = 255;
            fog[i] = vertex(&v, at + i * 3, normal + i * 3, prelit + i * 4, colour[i]);
        }
        GxmFogBend b;
        memset(&b, 0, sizeof b);
        gxm_fog_bend_more(&b, kIndices, TRIANGLES / 2, at, v.lit ? normal : NULL, own ? prelit : NULL);
        gxm_fog_bend_more(&b, kIndices, TRIANGLES, at, v.lit ? normal : NULL, own ? prelit : NULL);
        const float most = gxm_fog_bend_levels(&b, v.rows, v.clip, v.start, v.end, v.lit ? v.light : NULL, v.material);
        const float fogColour = in(0.0f, 1.0f);
        for (int t = 0; t < TRIANGLES; t++)
            for (int s = 0; s < 6; s++) {
                float share[3] = {0.5f, 0.5f, 0.5f};
                if (s < 3) share[s] = 0.0f; /* the middle of a side, where two corners part most */
                else share[0] = in(0.0f, 1.0f), share[1] = in(0.0f, 1.0f - share[0]), share[2] = 1.0f - share[0] - share[1];
                float f = 0.0f, added = 0.0f;
                for (int k = 0; k < 3; k++) {
                    const uint16_t i = kIndices[t * 3 + k];
                    f += share[k] * fog[i], added += share[k] * fogColour * (1.0f - fog[i]);
                }
                for (int c = 0; c < 3; c++) {
                    float plain = 0.0f, faded = 0.0f;
                    for (int k = 0; k < 3; k++) {
                        const uint16_t i = kIndices[t * 3 + k];
                        plain += share[k] * colour[i][c], faded += share[k] * colour[i][c] * fog[i];
                    }
                    const float a = below(2) ? 1.0f : in(0.0f, 1.0f), texel = below(2) ? 1.0f : in(0.0f, 1.0f), dual = below(2) ? 1.0f : in(0.0f, 1.0f);
                    const float one = fabsf(mix(fogColour, texel * plain, f) - (texel * faded + added)) * 255.0f;
                    const float over = fabsf(mix(fogColour, mix(texel, dual, a) * plain, f) - (mix(texel, dual, a) * faded + added)) * 255.0f;
                    const float add = fabsf(mix(fogColour + fogColour * a, (texel + dual * a) * plain, f) - ((texel + dual * a) * faded + (added + added * a))) * 255.0f;
                    if (!(one <= most + 0.01f && over <= most + 0.01f && add <= 2.0f * most + 0.02f)) {
                        printf("round %u: %g, %g and %g levels past the bound %g (lit %d)\n", round, one, over, add, most, v.lit);
                        return 1;
                    }
                    worst = fmaxf(worst, one);
                }
            }
        within[v.lit] += most <= GXM_FOG_BEND_MOST;
        uneven += v.lit && v.uneven && most <= GXM_FOG_BEND_MOST;
        close += most < INFINITY && worst > 0.5f * most && worst > 0.1f;
        saturated += v.lit && most == 0.0f && bend > 0.0f;
    }
    printf("gxm_fog_test: %u unlit and %u lit meshes within a level, %u bounds within twice the worst seen, %u saturated, %u lit and scaled unevenly within a level\n", within[0], within[1], close, saturated,
           uneven);
    assert(within[0] > ROUNDS / 20 && within[1] > ROUNDS / 20 && close > ROUNDS / 200 && saturated > ROUNDS / 200 && uneven > ROUNDS / 200);
    puts("gxm_fog_test: ok");
    return 0;
}
