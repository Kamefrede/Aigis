/* cc -std=c11 -O2 -Wall -Wextra -Werror -Isrc/render tools/p3/tests/rigid_light_test.c -lm -o rigid_light_test && ./rigid_light_test
 * p4gl_rigidlight.h against the PS2: vertices of the cloth under the bust in the art room, whose frame is scaled 0.73, 1, 0.73, with the colours the GS draws them in
 * (a PCSX2 GS dump). The unit normal against the light itself, which is right for an even scale alone, must miss them. */
#include <stdio.h>
#include <stdlib.h>

#include "p4gl_rigidlight.h"

static const float kCloth[16] = {0.729862511f, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0.729862511f, 0, 15.7672119f, 31.6646385f, -36.752594f, 1};
static const float kAt[2][3] = {{0.2706f, -0.7071f, 0.6532f}, {-0.36f, 0.48f, 0.8f}};
static const float kAmbient[3] = {0.5f, 0.4f, 0.5f}, kColour[3] = {1.0f, 0.95f, 0.7f};
static const float kSurfaceAmbient = 0.5f, kSurfaceDiffuse = 0.75f, kMaterial = 180.0f / 255.0f;

static const struct {
    float normal[3];
    int prelit[3], gs[3];
} kVertex[] = {
    {{-0.733620f, -0.495550f, 0.465007f}, {12, 12, 22}, {53, 44, 60}},     {{-0.289876f, 0.365899f, 0.884359f}, {26, 26, 36}, {63, 54, 70}},
    {{-0.754657f, 0.606088f, -0.251297f}, {47, 47, 57}, {168, 154, 148}},  {{0.621818f, 0.707866f, 0.335066f}, {38, 38, 48}, {71, 62, 78}},
    {{0.412047f, 0.792961f, -0.448810f}, {58, 58, 68}, {164, 151, 147}},   {{0.380083f, 0.842019f, 0.382807f}, {63, 63, 73}, {100, 90, 104}},
    {{-0.018631f, 0.880523f, 0.473638f}, {47, 47, 57}, {97, 87, 98}},      {{-0.276106f, 0.931519f, 0.236723f}, {69, 69, 79}, {147, 135, 138}},
    {{0.044220f, 0.962792f, 0.266599f}, {59, 59, 69}, {128, 117, 123}},    {{-0.197089f, 0.980375f, 0.004645f}, {75, 75, 85}, {172, 159, 157}},
    {{-0.115917f, 0.987032f, -0.111041f}, {72, 72, 82}, {177, 164, 160}},  {{0.110945f, 0.991067f, -0.074009f}, {71, 71, 81}, {165, 152, 151}},
    {{-0.012078f, 0.995033f, 0.098812f}, {54, 54, 64}, {143, 131, 132}},   {{0.043218f, 0.996578f, -0.070458f}, {72, 72, 82}, {168, 155, 153}},
    {{-0.041467f, 0.998462f, 0.036802f}, {73, 73, 83}, {163, 151, 150}},   {{0.025270f, 0.999680f, 0.001283f}, {74, 74, 84}, {164, 152, 151}},
};

static uint32_t sSeed = 5;
static float random_in(float lo, float hi)
{
    sSeed = sSeed * 1664525u + 1013904223u;
    return lo + (hi - lo) * (float)(sSeed >> 8) / 16777216.0f;
}

static float dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

static void turn(const float ltm[16], const float n[3], float out[3])
{
    for (int i = 0; i < 3; i++) out[i] = n[0] * ltm[i] + n[1] * ltm[4 + i] + n[2] * ltm[8 + i];
}

static void unit(float v[3])
{
    const float length = sqrtf(dot(v, v));
    for (int i = 0; i < 3; i++) v[i] /= length;
}

/* N.L as the shaders had it: the unit normal against the light. */
static float unit_normal(const float ltm[16], const float n[3], const float at[3])
{
    float turned[3];
    turn(ltm, n, turned);
    unit(turned);
    return dot(turned, at);
}

/* The most levels a channel of the cloth misses the GS's by. */
static float cloth_misses(int unitNormal)
{
    float x[2][3], most = 0.0f;
    p4gl_rigid_lights(kCloth, kAt, x);
    for (unsigned v = 0; v < sizeof kVertex / sizeof *kVertex; v++) {
        float turned[3];
        turn(kCloth, kVertex[v].normal, turned);
        const float facing = unitNormal ? unit_normal(kCloth, kVertex[v].normal, kAt[0]) : dot(turned, x[0]);
        for (int c = 0; c < 3; c++) {
            const float sum = (float)kVertex[v].prelit[c] / 255.0f + kAmbient[c] * kSurfaceAmbient + kColour[c] * kSurfaceDiffuse * fmaxf(-facing, 0.0f);
            most = fmaxf(most, fabsf(fminf(sum, 1.0f) * kMaterial * 255.0f - (float)kVertex[v].gs[c]));
        }
    }
    return most;
}

/* A turn and a move, its rows scaled by `scale`. */
static void placing(const float scale[3], uint32_t flags, float ltm[16])
{
    for (int i = 0; i < 16; i++) ltm[i] = random_in(-1.0f, 1.0f);
    unit(ltm);
    const float along = dot(ltm, ltm + 4);
    for (int i = 0; i < 3; i++) ltm[4 + i] -= along * ltm[i];
    unit(ltm + 4);
    for (int i = 0; i < 3; i++) ltm[8 + i] = ltm[(i + 1) % 3] * ltm[4 + (i + 2) % 3] - ltm[(i + 2) % 3] * ltm[4 + (i + 1) % 3];
    for (int r = 0; r < 3; r++)
        for (int i = 0; i < 3; i++) ltm[r * 4 + i] *= scale[r];
    memcpy(&ltm[3], &flags, sizeof flags);
}

static void expect(int held, const char *what)
{
    if (held) return;
    printf("wrong: %s\n", what);
    exit(1);
}

int main(void)
{
    const float now = cloth_misses(0), before = cloth_misses(1);
    printf("rigid_light_test: the cloth misses the GS by %.1f levels at most, by %.1f with a unit normal\n", now, before);
    expect(now <= 3.0f, "the cloth");
    expect(before > 15.0f, "the unit normal is told from the PS2's");
    for (int n = 0; n < 20000; n++) {
        const float even = random_in(0.05f, 20.0f), side = n & 1 ? -1.0f : 1.0f; /* a mirrored mesh too */
        const float scale[3] = {even * side, even, even}, uneven[3] = {random_in(0.2f, 4.0f), random_in(0.2f, 4.0f) * side, random_in(0.2f, 4.0f)};
        float ltm[16], x[2][3], normal[3], turned[3];
        for (int i = 0; i < 3; i++) normal[i] = random_in(-1.0f, 1.0f);
        unit(normal);
        placing(scale, 0, ltm);
        p4gl_rigid_lights(ltm, kAt, x);
        turn(ltm, normal, turned);
        for (int l = 0; l < 2; l++) expect(fabsf(dot(turned, x[l]) - unit_normal(ltm, normal, kAt[l])) < 1e-5f, "an even scale lights as the unit normal does");

        /* The PS2's own steps, for a matrix whose rows are still square to each other: the inverse is the transpose over the rows' squares. */
        placing(uneven, 0, ltm);
        p4gl_rigid_lights(ltm, kAt, x);
        turn(ltm, normal, turned);
        float inverse[3][3];
        for (int i = 0; i < 3; i++)
            for (int k = 0; k < 3; k++) inverse[i][k] = ltm[k * 4 + i] / (uneven[k] * uneven[k]);
        for (int l = 0; l < 2; l++) {
            float light[3];
            for (int k = 0; k < 3; k++) light[k] = (kAt[l][0] * inverse[0][k] + kAt[l][1] * inverse[1][k] + kAt[l][2] * inverse[2][k]) / sqrtf(dot(inverse[2], inverse[2]));
            expect(fabsf(dot(turned, x[l]) - dot(normal, light)) < 1e-4f * (1.0f + sqrtf(dot(light, light))), "an uneven scale lights as the PS2's steps do");
        }

        placing(uneven, 3u, ltm);
        p4gl_rigid_lights(ltm, kAt, x);
        expect(memcmp(x, kAt, sizeof x) == 0, "a matrix flagged orthonormal leaves the lights");
    }
    const float flat[16] = {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float x[2][3];
    p4gl_rigid_lights(flat, kAt, x);
    expect(memcmp(x, kAt, sizeof x) == 0, "a mesh scaled flat keeps finite lights");
    puts("rigid_light_test: ok");
    return 0;
}
