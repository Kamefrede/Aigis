/* Every GS ALPHA_1 value the game sets has a GL blend mapping, and the mapping gives the GS result (src/render/p4gl_gsalpha.h). The values:
 * the RpSkyRenderStateSet(rpSKYRENDERSTATEALPHA_1, ...) constants in decomp/src and the arguments of the two that pass a variable, the effect draw's
 * table gEffectSkySettings (0x44, 0x48, 0x42, 0x06), the field filter's four types (the same), and what the effect draw's "saved | 0x10" makes of the
 * table's values (0x54, 0x58, 0x52, 0x16). A new value belongs in this list; without a mapping it was drawn as source-alpha over (0x06: a red orb). */
#include <math.h>
#include <stdio.h>

#include "p4gl_gsalpha.h"

static const uint32_t kValues[] = {0x44, 0x48, 0x42, 0x06, 0x54, 0x58, 0x52, 0x16, 0x6a, 0x64, 0x2024};

static double clamp01(double v)
{
    return v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v;
}

static double factor(GLenum f, double as, double ad, double fix)
{
    switch (f) {
    case GL_ZERO: return 0.0;
    case GL_ONE: return 1.0;
    case GL_SRC_ALPHA: return as;
    case GL_ONE_MINUS_SRC_ALPHA: return 1.0 - as;
    case GL_DST_ALPHA: return ad;
    case GL_ONE_MINUS_DST_ALPHA: return 1.0 - ad;
    case GL_CONSTANT_ALPHA: return clamp01(fix);
    case GL_ONE_MINUS_CONSTANT_ALPHA: return 1.0 - clamp01(fix);
    default: return NAN;
    }
}

int main(void)
{
    static const double kC[] = {0.0, 0.2, 0.5, 0.8, 1.0};
    int bad = 0;
    unsigned i, s, d, m, n;

    for (i = 0; i < sizeof kValues / sizeof kValues[0]; i++) {
        const uint32_t v = kValues[i];
        const uint64_t reg = (uint64_t)(v & 0xffu) | ((uint64_t)(v & 0xff000000u) << 8);
        P4glGsBlend g;

        if (!p4gl_gs_alpha_map(reg, &g)) {
            printf("gs_alpha: ALPHA 0x%02x has no GL mapping\n", (unsigned)v);
            bad = 1;
            continue;
        }
        for (s = 0; s < 5; s++) for (d = 0; d < 5; d++) for (m = 0; m < 5; m++) for (n = 0; n < 5; n++) {
            const double cs = kC[s], cd = kC[d], as = kC[m], ad = kC[n];
            const double pick[3] = {cs, cd, 0.0};
            const double c[4] = {as, ad, (double)((reg >> 32) & 0xffu) / 128.0, 0.0};
            const double want = clamp01((pick[reg & 3u] - pick[(reg >> 2) & 3u]) * c[(reg >> 4) & 3u] + pick[(reg >> 6) & 3u]);
            const double a = cs * factor(g.src, as, ad, g.fix);
            const double b = cd * factor(g.dst, as, ad, g.fix);
            const double got = !g.blend ? cs : clamp01(g.equation == GL_FUNC_ADD ? a + b : g.equation == GL_FUNC_SUBTRACT ? a - b : b - a);

            if (!(fabs(got - want) < 1e-9)) {
                printf("gs_alpha: ALPHA 0x%02x: Cs %.1f Cd %.1f As %.1f Ad %.1f: GL %.3f, GS %.3f\n", (unsigned)v, cs, cd, as, ad, got, want);
                bad = 1;
                s = d = m = n = 4;
            }
        }
    }
    printf("%s gs_alpha (%u values)\n", bad ? "FAIL" : "PASS", (unsigned)(sizeof kValues / sizeof kValues[0]));
    return bad;
}
