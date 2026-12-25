/* The GS ALPHA register as GL blend state (p4gl_gs_alpha_apply, p4gl_state.c). The GS writes ((A - B) * C >> 7) + D, clamped, where A, B and D pick Cs (0), Cd (1)
 * or zero (2) and C picks As (0), Ad (1) or FIX (2); 0x80 is 1.0, as the GL alpha 1.0 is here. reg holds A, B, C, D in bits 0-7 and FIX in bits 32-39. The frame
 * buffer alpha takes As. No GL calls, so tools/p3/tests/gs_alpha_test.c can put every value the game sets against the GS formula.
 *
 * Derived from sky2hook src/rw_to_gl.cpp (gsAlphaToBlend), tge-was-taken, reused with permission; see third_party/README.md. */
#ifndef P4PC_RENDER_P4GL_GSALPHA_H
#define P4PC_RENDER_P4GL_GSALPHA_H

#include <stdint.h>

#include "p4gl_gl.h"

typedef struct P4glGsBlend {
    int blend; /* 0: blending off, the result is Cs */
    GLenum equation;
    GLenum src;
    GLenum dst;
    float fix;
} P4glGsBlend;

/* Returns 0 for a value with no GL mapping; out is then source-alpha over. */
static inline int p4gl_gs_alpha_map(uint64_t reg, P4glGsBlend *out)
{
    const uint32_t a = (uint32_t)(reg & 3u);
    const uint32_t b = (uint32_t)((reg >> 2) & 3u);
    const uint32_t c = (uint32_t)((reg >> 4) & 3u);
    const uint32_t d = (uint32_t)((reg >> 6) & 3u);
    const uint32_t fixByte = (uint32_t)((reg >> 32) & 0xffu);
    const GLenum cf = c == 0u ? GL_SRC_ALPHA : c == 1u ? GL_DST_ALPHA : GL_CONSTANT_ALPHA;
    const GLenum cf1m = c == 0u ? GL_ONE_MINUS_SRC_ALPHA : c == 1u ? GL_ONE_MINUS_DST_ALPHA : GL_ONE_MINUS_CONSTANT_ALPHA;

    out->blend = 1;
    out->equation = GL_FUNC_ADD;
    out->fix = (float)fixByte / 128.0f;
    if ((reg & 0xffu) == 0u || (c == 2u && fixByte == 0u && d == 0u)) { /* Cs: all zero, or (A - B) * FIX 0 + Cs (0x2024) */
        out->blend = 0;
        out->src = GL_ONE;
        out->dst = GL_ZERO;
    } else if (a == 0u && b == 1u && d == 1u) { /* over (0x44) */
        out->src = cf;
        out->dst = cf1m;
    } else if (a == 0u && b == 2u && d == 1u) { /* additive (0x48) */
        out->src = cf;
        out->dst = GL_ONE;
    } else if (a == 2u && b == 0u && d == 1u) { /* Cd - Cs * C (0x42) */
        out->equation = GL_FUNC_REVERSE_SUBTRACT;
        out->src = cf;
        out->dst = GL_ONE;
    } else if (a == 2u && b == 1u && d == 0u) { /* Cs - Cd * C (0x06): the effect draw's blend buckets 5 and 6 (Erebus' Dark Embrace), a field filter type */
        out->equation = GL_FUNC_SUBTRACT;
        out->src = GL_ONE;
        out->dst = cf;
    } else if (a == 0u && b == 2u && d == 2u) { /* modulate */
        out->src = cf;
        out->dst = GL_ZERO;
    } else if (a == 2u && b == 2u && d == 1u) { /* keep the destination (0x6a) */
        out->src = GL_ZERO;
        out->dst = GL_ONE;
    } else {
        out->src = GL_SRC_ALPHA;
        out->dst = GL_ONE_MINUS_SRC_ALPHA;
        return 0;
    }
    return 1;
}

#endif
