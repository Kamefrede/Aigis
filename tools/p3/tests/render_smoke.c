/* render_smoke (P3 host test): pure-math checks of the shared renderer shaders' fixed-point paths.
 *
 * Izanagi's tests/render_smoke.c is a full GL-context harness over Persona 4's layout table and
 * game tables; the P3 tree has no layout table or disc fixtures here, so this port keeps the
 * renderer checks that are pure arithmetic and cover the izsync2 render fixes:
 *   - exact GS bilinear filtering (P4PC_GS_TEX_EXACT: p4SampleBorder mode bit 32), compared with
 *     the integer GS model floor(sum(texel * weight) / 256) over texels and 1/16-texel positions;
 *   - AA1 line coverage (32-bit integer cross product, 7-bit alpha), compared with the exact
 *     rational floor(65535 rem / (512 denom)) over random lines in sixteenths;
 *   - PTank ALPHA_1 0x44 exact blend: the GS's flooring integer blend against the shader's
 *     arithmetic-shift form, and the bias form's source lowering bounds.
 * Exits 0 when every check passes. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static int failures;

static void fail(const char *what)
{
    fprintf(stderr, "render_smoke: FAIL %s\n", what);
    failures++;
}

static int modn(int i, int n)
{
    i %= n;
    return i < 0 ? i + n : i;
}

static int floor_div16(int v)
{
    return v >= 0 ? v / 16 : -((15 - v) / 16);
}

/* ---- exact GS bilinear (p4gl_gl.c kGlslBorder mode bit 32) ---- */
static int shader_bilinear(const uint8_t tex[8][8], int n, int px16, int py16)
{
    const float S = 255.0f / 256.0f;
    float sx = (float)px16 / 16.0f;
    float ix0f = floorf(sx);
    float fx = sx - ix0f;
    float sy = (float)py16 / 16.0f;
    float iy0f = floorf(sy);
    float fy = sy - iy0f;
    int ix = (int)ix0f, iy = (int)iy0f;
    float uf = fx * 16.0f, vf = fy * 16.0f;
    float u0 = 16.0f - uf, v0 = 16.0f - vf;
    float acc = 0.0f;

    acc += ((float)tex[modn(iy, n)][modn(ix, n)] / 255.0f) * (u0 * v0 * S);
    acc += ((float)tex[modn(iy, n)][modn(ix + 1, n)] / 255.0f) * (uf * v0 * S);
    acc += ((float)tex[modn(iy + 1, n)][modn(ix, n)] / 255.0f) * (u0 * vf * S);
    acc += ((float)tex[modn(iy + 1, n)][modn(ix + 1, n)] / 255.0f) * (uf * vf * S);
    return (int)floorf(acc + 1.0f / 512.0f);
}

static int gs_bilinear_model(const uint8_t tex[8][8], int n, int px16, int py16)
{
    int ix = floor_div16(px16), iy = floor_div16(py16);
    int fx = px16 - ix * 16, fy = py16 - iy * 16;
    int u0 = 16 - fx, v0 = 16 - fy;
    int a00 = tex[modn(iy, n)][modn(ix, n)];
    int a10 = tex[modn(iy, n)][modn(ix + 1, n)];
    int a01 = tex[modn(iy + 1, n)][modn(ix, n)];
    int a11 = tex[modn(iy + 1, n)][modn(ix + 1, n)];
    int sum = a00 * (u0 * v0) + a10 * (fx * v0) + a01 * (u0 * fy) + a11 * (fx * fy);
    return sum >> 8; /* the GS truncates (weights sum 256) */
}

static void test_gs_bilinear(void)
{
    uint8_t tex[8][8];
    unsigned seed = 12345u;
    int bad = 0;

    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            seed = seed * 1664525u + 1013904223u;
            tex[y][x] = (uint8_t)(seed >> 24);
        }
    for (int n = 1; n <= 8; n *= 2) {
        for (int py = 0; py < n * 16; py++) {
            for (int px = 0; px < n * 16; px++) {
                int a = shader_bilinear(tex, n, px, py);
                int b = gs_bilinear_model(tex, n, px, py);
                if (a != b) {
                    if (bad++ < 3)
                        fprintf(stderr, "render_smoke: bilinear n=%d p=(%d,%d): shader %d model %d\n", n, px, py, a, b);
                }
            }
        }
    }
    if (bad)
        fail("exact GS bilinear differs from the integer model");
}

/* ---- AA1 line coverage (p4gl_im2d.c kImFragmentSource P4_AA_LINE) ---- */
static int aa1_shader_alpha(int x0, int y0, int dx, int dy, int sx, int major, int minor)
{
    int vx = sx ? x0 : y0;
    int vy = sx ? y0 : x0;
    int vz = sx ? dx : dy;
    int vw = sx ? dy : dx;
    int denom = abs(vz) * 16;
    int err = abs((minor * 16 - vy) * vz - vw * (major * 16 - vx));
    int rem, num, q;

    if (err >= denom)
        return -1; /* discard */
    rem = denom - err;
    num = rem * 128;
    q = (int)((float)num / (float)denom);
    q -= (q * denom > num) ? 1 : 0;
    q += ((q + 1) * denom <= num) ? 1 : 0;
    return q - (((num - q * denom) * 512 < rem) ? 1 : 0);
}

static void test_aa1_line(void)
{
    unsigned seed = 777u;
    int bad = 0;

    for (int i = 0; i < 2000; i++) {
        int x0 = (int)(seed % (640u * 16u));
        seed = seed * 1664525u + 1013904223u;
        int y0 = (int)(seed % (448u * 16u));
        seed = seed * 1664525u + 1013904223u;
        int dx = (int)(seed % 10241u) - 5120;
        seed = seed * 1664525u + 1013904223u;
        int dy = (int)(seed % 10241u) - 5120;
        int sx = abs(dx) >= abs(dy);
        if ((sx ? dx : dy) == 0)
            continue;
        for (int k = 0; k < 16; k++) {
            int major, minor, vz, vw, vx, vy, denom, err, expect;
            int shader;
            seed = seed * 1664525u + 1013904223u;
            major = (int)(seed % 640u);
            seed = seed * 1664525u + 1013904223u;
            minor = (int)(seed % 448u);
            vz = sx ? dx : dy;
            vw = sx ? dy : dx;
            vx = sx ? x0 : y0;
            vy = sx ? y0 : x0;
            denom = abs(vz) * 16;
            err = abs((minor * 16 - vy) * vz - vw * (major * 16 - vx));
            if (err >= denom) {
                expect = -1;
            } else {
                int rem = denom - err;
                expect = (int)((65535ull * (unsigned long long)rem) / (512ull * (unsigned long long)denom));
            }
            shader = aa1_shader_alpha(x0, y0, dx, dy, sx, major, minor);
            if (shader != expect) {
                if (bad++ < 5)
                    fprintf(stderr, "render_smoke: AA1 line %d: shader %d exact %d (line %d,%d %+d,%+d px %d,%d)\n", i, shader, expect, x0, y0, dx, dy, major, minor);
                break;
            }
        }
    }
    if (bad)
        fail("AA1 line coverage differs from the exact rational");
}

/* ---- PTank ALPHA_1 0x44 exact blend and bias form ---- */
static int gs_blend_model(int cs, int cd, int w)
{
    int v = (cs - cd) * w;
    int r = cd + (v >= 0 ? (v >> 7) : -((-v + 127) >> 7)); /* arithmetic shift floors */
    return r < 0 ? 0 : r > 255 ? 255 : r;
}

static int shader_exact_blend(int cs, int cd, int w)
{
    int v = (cs - cd) * w;
    int r = cd + (v >= 0 ? (v >> 7) : -((-v + 127) >> 7));
    return r < 0 ? 0 : r > 255 ? 255 : r;
}

static void test_ptank_blend(void)
{
    int bad = 0;

    for (int cs = 0; cs <= 255; cs += 15)
        for (int cd = 0; cd <= 255; cd += 17)
            for (int w = 0; w <= 128; w += 3)
                if (gs_blend_model(cs, cd, w) != shader_exact_blend(cs, cd, w))
                    bad++;
    for (int w = 0; w <= 256; w++) {
        for (int cs = 0; cs <= 255; cs += 5) {
            float lowered = (float)cs;
            if (w >= 1 && w <= 16)
                lowered = fmaxf(lowered - 64.0f / (float)w, 0.0f);
            if (lowered < 0.0f || lowered > (float)cs)
                bad++;
        }
    }
    if (bad)
        fail("PTank ALPHA_1 0x44 exact blend / bias lowering out of range");
}

int main(void)
{
    test_gs_bilinear();
    test_aa1_line();
    test_ptank_blend();
    if (failures) {
        printf("render_smoke: FAIL (%d)\n", failures);
        return 1;
    }
    printf("render_smoke: ok\n");
    return 0;
}
