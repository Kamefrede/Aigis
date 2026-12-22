/* A particle's sampled colour (overrides/0032a120.c mdlEffectSamplePackedColor) against the version the decompilation's VU0 instructions become, one
 * helper call each: random keys, modes, lives and frames, the last frame of a life and segments of no length among them, under both rounding modes.
 *
 * Build and run (from the repository root):
 *   clang -O1 -frounding-math -ffp-contract=off -fno-strict-aliasing -DP4PC_NATIVE_FLOAT -Iinclude tools/p3/tests/effect_color_test.c src/vu0.c -o effect_color_test -lm && ./effect_color_test
 * Exit 0 = passes, 1 = a colour differs. */
#include <fenv.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/vu0.h"

typedef uint8_t u8;
typedef int32_t s32;
typedef uint32_t u32;
typedef float f32;

typedef struct EffectPackedColorKeys {
    u8 mode;
    u8 pad01[3];
    u32 startColor;
    u32 endColor;
    u32 firstMiddleColor;
    f32 firstFraction;
    u32 secondMiddleColor;
    f32 secondFraction;
} EffectPackedColorKeys;

typedef struct EffectPackedOpacityKeys {
    u32 alpha;
    f32 fadeInFraction;
    f32 fadeOutFraction;
} EffectPackedOpacityKeys;

#define EFF_COLOR_START_MIDDLE_END 1

static f32 mdlEffectColorOpacity(s32 frame, s32 duration, s32 fadeIn, s32 fadeOut, f32 fullOpacity)
{
    if (frame < fadeIn) return (f32)frame / (f32)fadeIn;
    if (fadeOut < frame) return (f32)(duration - frame) / (f32)(duration - fadeOut);
    return fullOpacity;
}

#include "../../../overrides/0032a120.c"

static void unpack(int reg, u32 word)
{
    for (int lane = 0; lane < 4; lane++) p4pc_vu0.vf[reg].i[lane] = (s32)(word >> 8 * lane & 0xFF);
    p4_vu0_itof(reg, P4_VU_XYZW, reg);
    p4pc_vu0.vf[2].f[0] = 0.003921569f;
    p4_vu0_mul(reg, P4_VU_XYZW, reg, 2, 0);
}

static u32 vector_mix(u32 start, u32 end, f32 blend)
{
    u32 packed = 0;

    unpack(11, end);
    unpack(10, start);
    p4pc_vu0.vf[2].f[0] = 1.0f - blend;
    p4_vu0_mul(10, P4_VU_XYZW, 10, 2, 0);
    p4pc_vu0.vf[2].f[0] = blend;
    p4_vu0_mul(11, P4_VU_XYZW, 11, 2, 0);
    p4_vu0_add(10, P4_VU_XYZW, 10, 11, P4_VU_NOBC);
    p4pc_vu0.vf[2].f[0] = 255.0f;
    p4_vu0_mul(10, P4_VU_XYZW, 10, 2, 0);
    p4_vu0_ftoi(10, P4_VU_XYZW, 10);
    for (int lane = 0; lane < 3; lane++) packed |= ((u32)p4pc_vu0.vf[10].i[lane] & 0xFF) << 8 * lane;
    return packed;
}

static u32 word(void)
{
    return (u32)rand() << 16 ^ (u32)rand();
}

int main(void)
{
    long differ = 0;

    for (long n = 0; n < 2000000; n++) {
        const s32 duration = 1 + rand() % 200;
        const s32 frame = rand() % (duration + 1);
        const s32 first = (s32)((f32)(rand() % 101) / 100.0f * (f32)duration);
        EffectPackedColorKeys keys = {.mode = (u8)(rand() % 4), .startColor = word(), .endColor = word(), .firstMiddleColor = word(), .secondMiddleColor = word()};
        const EffectPackedOpacityKeys opacity = {word() & 0xFF, 0.1f, 0.8f};
        u32 start = keys.startColor, end = keys.endColor;
        f32 blend = 0.0f;
        f32 volatile spent;

        fesetround(n & 1 ? FE_TOWARDZERO : FE_TONEAREST);
        keys.firstFraction = ((f32)first + 0.5f) / (f32)duration;
        keys.secondFraction = 1.0f;
        if ((s32)(keys.firstFraction * (f32)duration) != first) continue;
        if (keys.mode == 0) {
            blend = (f32)frame / (f32)duration;
        } else if (keys.mode == 1 || keys.mode == 2) {
            end = keys.firstMiddleColor;
            spent = (f32)first;
            blend = (f32)frame / spent;
            if (frame >= first) {
                start = keys.firstMiddleColor;
                end = keys.mode == 1 || frame == duration ? keys.endColor : keys.secondMiddleColor;
                if (keys.mode == 2 && frame == duration) start = keys.secondMiddleColor;
                spent = keys.mode == 2 && frame == duration ? 0.0f : (f32)(duration - first);
                blend = keys.mode == 2 && frame == duration ? 0.0f / spent : (f32)(frame - first) / spent;
            }
        }
        if (((u32)mdlEffectSamplePackedColor(&keys, &opacity, frame, duration) & 0xFFFFFF) != vector_mix(start, end, blend)) {
            if (differ++ < 5) printf("mode %d frame %d of %d first %d blend %g\n", keys.mode, frame, duration, first, blend);
        }
    }
    printf("effect_color_test: %ld colours differ\n", differ);
    return differ != 0;
}
