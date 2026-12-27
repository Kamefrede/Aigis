/* The NEON intrinsics src/render/gxm/ and src/movie/comb.c use, as GCC vector arithmetic, so gxm-host and comb_test.sh run that code on an x86 host. Only what it calls is here:
 * a new intrinsic there fails to compile until it is added. A multiply-accumulate rounds twice, as the Vita's vmla does. */
#ifndef GXM_HOST_ARM_NEON_H
#define GXM_HOST_ARM_NEON_H

#include <math.h>
#include <stdint.h>
#include <string.h>

#define VECTOR(element, lanes, name) typedef element name __attribute__((vector_size(sizeof(element) * (lanes)), aligned(4)))
VECTOR(float, 2, float32x2_t);
VECTOR(float, 4, float32x4_t);
VECTOR(uint32_t, 2, uint32x2_t);
VECTOR(uint32_t, 4, uint32x4_t);
VECTOR(int32_t, 2, int32x2_t);
VECTOR(int32_t, 4, int32x4_t);
VECTOR(uint16_t, 4, uint16x4_t);
VECTOR(uint16_t, 8, uint16x8_t);
VECTOR(uint8_t, 8, uint8x8_t);
VECTOR(uint8_t, 16, uint8x16_t);
VECTOR(uint64_t, 1, uint64x1_t);
typedef struct { float32x2_t val[2]; } float32x2x2_t;
typedef struct { float32x4_t val[2]; } float32x4x2_t;
typedef struct { uint16x8_t val[3]; } uint16x8x3_t;
typedef struct { uint16x8_t val[4]; } uint16x8x4_t;
typedef struct { uint8x8_t val[4]; } uint8x8x4_t;

#define NEON static inline __attribute__((unused, always_inline))
#define LANES(v) (sizeof(v) / sizeof((v)[0]))
#define EACH(T, expression) T r; for (unsigned i = 0; i < LANES(r); i++) r[i] = (expression); return r
/* ARM's FMIN and FMAX for two numbers; no caller passes a NaN. */
#define LEAST(a, b) ((a) < (b) ? (a) : (b))
#define MOST(a, b) ((a) > (b) ? (a) : (b))

#define MEMORY(q, suffix, element, T)                                                                                                                \
    NEON T vld1##q##_##suffix(const element *p) { T r; memcpy(&r, p, sizeof r); return r; }                                                          \
    NEON void vst1##q##_##suffix(element *p, T v) { memcpy(p, &v, sizeof v); }
MEMORY(, f32, float, float32x2_t)
MEMORY(q, f32, float, float32x4_t)
MEMORY(, u32, uint32_t, uint32x2_t)
MEMORY(q, u32, uint32_t, uint32x4_t)
MEMORY(, u16, uint16_t, uint16x4_t)
MEMORY(q, u16, uint16_t, uint16x8_t)
MEMORY(, u8, uint8_t, uint8x8_t)
MEMORY(q, u8, uint8_t, uint8x16_t)

#define LANE(q, suffix, element, T)                                                                                                                  \
    NEON element vget##q##_lane_##suffix(T v, int k) { return v[k]; }                                                                                \
    NEON T vset##q##_lane_##suffix(element x, T v, int k) { v[k] = x; return v; }                                                                    \
    NEON T vld1##q##_lane_##suffix(const element *p, T v, int k) { v[k] = *p; return v; }                                                            \
    NEON void vst1##q##_lane_##suffix(element *p, T v, int k) { *p = v[k]; }                                                                         \
    NEON T vdup##q##_n_##suffix(element x) { EACH(T, x); }                                                                                           \
    NEON T vld1##q##_dup_##suffix(const element *p) { EACH(T, *p); }
LANE(, f32, float, float32x2_t)
LANE(q, f32, float, float32x4_t)
LANE(, u32, uint32_t, uint32x2_t)
LANE(q, u32, uint32_t, uint32x4_t)
LANE(, s32, int32_t, int32x2_t)
LANE(q, s32, int32_t, int32x4_t)
LANE(, u16, uint16_t, uint16x4_t)
LANE(q, u16, uint16_t, uint16x8_t)
LANE(, u8, uint8_t, uint8x8_t)
LANE(q, u8, uint8_t, uint8x16_t)
LANE(, u64, uint64_t, uint64x1_t)

#define ARITHMETIC(q, suffix, T)                                                                                                                     \
    NEON T vadd##q##_##suffix(T a, T b) { return a + b; }                                                                                            \
    NEON T vsub##q##_##suffix(T a, T b) { return a - b; }                                                                                            \
    NEON T vmul##q##_##suffix(T a, T b) { return a * b; }                                                                                            \
    NEON T vmin##q##_##suffix(T a, T b) { EACH(T, LEAST(a[i], b[i])); }                                                                              \
    NEON T vmax##q##_##suffix(T a, T b) { EACH(T, MOST(a[i], b[i])); }
ARITHMETIC(, f32, float32x2_t)
ARITHMETIC(q, f32, float32x4_t)
ARITHMETIC(, u32, uint32x2_t)
ARITHMETIC(q, u32, uint32x4_t)
ARITHMETIC(, s32, int32x2_t)
ARITHMETIC(q, s32, int32x4_t)
ARITHMETIC(, u16, uint16x4_t)
ARITHMETIC(q, u16, uint16x8_t)
ARITHMETIC(, u8, uint8x8_t)
ARITHMETIC(q, u8, uint8x16_t)

#define BITS(q, suffix, T)                                                                                                                           \
    NEON T vand##q##_##suffix(T a, T b) { return a & b; }                                                                                            \
    NEON T vorr##q##_##suffix(T a, T b) { return a | b; }                                                                                            \
    NEON T veor##q##_##suffix(T a, T b) { return a ^ b; }                                                                                            \
    NEON T vbic##q##_##suffix(T a, T b) { return a & ~b; }                                                                                           \
    NEON T vmvn##q##_##suffix(T a) { return ~a; }
BITS(, u32, uint32x2_t)
BITS(q, u32, uint32x4_t)
BITS(, u8, uint8x8_t)
BITS(q, u8, uint8x16_t)
BITS(q, u16, uint16x8_t)

#define COMPARE(q, suffix, T, M)                                                                                                                     \
    NEON M vceq##q##_##suffix(T a, T b) { return (M)(a == b); }                                                                                      \
    NEON M vclt##q##_##suffix(T a, T b) { return (M)(a < b); }                                                                                       \
    NEON M vcle##q##_##suffix(T a, T b) { return (M)(a <= b); }                                                                                      \
    NEON M vcgt##q##_##suffix(T a, T b) { return (M)(a > b); }                                                                                       \
    NEON M vcge##q##_##suffix(T a, T b) { return (M)(a >= b); }
COMPARE(, f32, float32x2_t, uint32x2_t)
COMPARE(q, f32, float32x4_t, uint32x4_t)
COMPARE(, s32, int32x2_t, uint32x2_t)
COMPARE(q, s32, int32x4_t, uint32x4_t)
COMPARE(, u32, uint32x2_t, uint32x2_t)
COMPARE(q, u32, uint32x4_t, uint32x4_t)
COMPARE(, u8, uint8x8_t, uint8x8_t)
COMPARE(q, u8, uint8x16_t, uint8x16_t)
NEON uint32x4_t vcagtq_f32(float32x4_t a, float32x4_t b) { EACH(uint32x4_t, fabsf(a[i]) > fabsf(b[i]) ? ~0u : 0u); }

#define HALVES(suffix, T, H)                                                                                                                         \
    NEON H vget_low_##suffix(T v) { H r; memcpy(&r, &v, sizeof r); return r; }                                                                       \
    NEON H vget_high_##suffix(T v) { H r; memcpy(&r, (const char *)&v + sizeof r, sizeof r); return r; }                                             \
    NEON T vcombine_##suffix(H low, H high) { T r; memcpy(&r, &low, sizeof low); memcpy((char *)&r + sizeof low, &high, sizeof high); return r; }
HALVES(f32, float32x4_t, float32x2_t)
HALVES(u32, uint32x4_t, uint32x2_t)
HALVES(s32, int32x4_t, int32x2_t)
HALVES(u16, uint16x8_t, uint16x4_t)
HALVES(u8, uint8x16_t, uint8x8_t)

#define PAIRWISE(name, suffix, T, operation)                                                                                                         \
    NEON T name##_##suffix(T a, T b)                                                                                                                 \
    {                                                                                                                                                \
        T r;                                                                                                                                         \
        const unsigned half = LANES(r) / 2u;                                                                                                         \
        for (unsigned i = 0; i < half; i++) r[i] = operation(a[2u * i], a[2u * i + 1u]), r[half + i] = operation(b[2u * i], b[2u * i + 1u]);          \
        return r;                                                                                                                                    \
    }
#define SUM(a, b) ((a) + (b))
PAIRWISE(vpmin, f32, float32x2_t, LEAST)
PAIRWISE(vpmax, f32, float32x2_t, MOST)
PAIRWISE(vpmin, u8, uint8x8_t, LEAST)
PAIRWISE(vpmax, u8, uint8x8_t, MOST)
PAIRWISE(vpmin, u16, uint16x4_t, LEAST)
PAIRWISE(vpmax, u16, uint16x4_t, MOST)
PAIRWISE(vpmin, u32, uint32x2_t, LEAST)
PAIRWISE(vpmax, u32, uint32x2_t, MOST)
PAIRWISE(vpadd, u32, uint32x2_t, SUM)
PAIRWISE(vpadd, f32, float32x2_t, SUM)
PAIRWISE(vpadd, u8, uint8x8_t, SUM)
PAIRWISE(vpadd, u16, uint16x4_t, SUM)

NEON float32x2_t vdup_lane_f32(float32x2_t v, int k) { return vdup_n_f32(v[k]); }
NEON float32x4_t vdupq_lane_f32(float32x2_t v, int k) { return vdupq_n_f32(v[k]); }
NEON float32x4_t vmulq_n_f32(float32x4_t a, float x) { return a * vdupq_n_f32(x); }
NEON float32x4_t vmulq_lane_f32(float32x4_t a, float32x2_t v, int k) { return a * vdupq_n_f32(v[k]); }
NEON float32x4_t vmlaq_lane_f32(float32x4_t a, float32x4_t b, float32x2_t v, int k) { const float32x4_t product = b * vdupq_n_f32(v[k]); return a + product; }
NEON float32x4_t vmlsq_lane_f32(float32x4_t a, float32x4_t b, float32x2_t v, int k) { const float32x4_t product = b * vdupq_n_f32(v[k]); return a - product; }

NEON float32x2_t vrev64_f32(float32x2_t v) { return (float32x2_t){v[1], v[0]}; }
NEON float32x4_t vrev64q_f32(float32x4_t v) { return (float32x4_t){v[1], v[0], v[3], v[2]}; }
NEON float32x2_t vext_f32(float32x2_t a, float32x2_t b, int n) { EACH(float32x2_t, i + (unsigned)n < 2u ? a[i + (unsigned)n] : b[i + (unsigned)n - 2u]); }
NEON float32x4_t vextq_f32(float32x4_t a, float32x4_t b, int n) { EACH(float32x4_t, i + (unsigned)n < 4u ? a[i + (unsigned)n] : b[i + (unsigned)n - 4u]); }
NEON float32x2x2_t vld2_f32(const float *p) { return (float32x2x2_t){{{p[0], p[2]}, {p[1], p[3]}}}; }
NEON uint32x4_t vreinterpretq_u32_u8(uint8x16_t v) { return (uint32x4_t)v; }
NEON uint8x16_t vshrq_n_u8(uint8x16_t v, int n) { EACH(uint8x16_t, (uint8_t)(v[i] >> n)); }
NEON float32x2x2_t vtrn_f32(float32x2_t a, float32x2_t b) { return (float32x2x2_t){{{a[0], b[0]}, {a[1], b[1]}}}; }
NEON float32x4x2_t vzipq_f32(float32x4_t a, float32x4_t b) { return (float32x4x2_t){{{a[0], b[0], a[1], b[1]}, {a[2], b[2], a[3], b[3]}}}; }
NEON float32x2_t vbsl_f32(uint32x2_t m, float32x2_t a, float32x2_t b) { return (float32x2_t)((m & (uint32x2_t)a) | (~m & (uint32x2_t)b)); }
NEON float32x4_t vbslq_f32(uint32x4_t m, float32x4_t a, float32x4_t b) { return (float32x4_t)((m & (uint32x4_t)a) | (~m & (uint32x4_t)b)); }

NEON float32x4_t vcvtq_f32_s32(int32x4_t v) { EACH(float32x4_t, (float)v[i]); }
NEON int32x4_t vcvtq_s32_f32(float32x4_t v) { EACH(int32x4_t, v[i] >= 2147483648.0f ? INT32_MAX : v[i] < -2147483648.0f ? INT32_MIN : (int32_t)v[i]); }

NEON uint32x4_t vreinterpretq_u32_f32(float32x4_t v) { return (uint32x4_t)v; }
NEON float32x4_t vreinterpretq_f32_u32(uint32x4_t v) { return (float32x4_t)v; }
NEON int32x2_t vreinterpret_s32_f32(float32x2_t v) { return (int32x2_t)v; }
NEON int32x4_t vreinterpretq_s32_f32(float32x4_t v) { return (int32x4_t)v; }
NEON float32x2_t vreinterpret_f32_u32(uint32x2_t v) { return (float32x2_t)v; }
NEON uint32x2_t vreinterpret_u32_f32(float32x2_t v) { return (uint32x2_t)v; }
NEON int32x2_t vreinterpret_s32_u32(uint32x2_t v) { return (int32x2_t)v; }
NEON uint8x8_t vreinterpret_u8_u32(uint32x2_t v) { return (uint8x8_t)v; }
NEON uint64x1_t vreinterpret_u64_u32(uint32x2_t v) { return (uint64x1_t)v; }

/* The estimate is within 2^-8, as the Vita's, so code that leaves its Newton steps out shows. */
NEON float32x4_t vrecpeq_f32(float32x4_t v) { EACH(float32x4_t, (1.0f / v[i]) * (1.0f + 1.0f / 512.0f)); }
NEON float32x4_t vrecpsq_f32(float32x4_t a, float32x4_t b) { EACH(float32x4_t, 2.0f - a[i] * b[i]); }

NEON uint32x2_t vshl_u32(uint32x2_t v, int32x2_t by) { EACH(uint32x2_t, by[i] >= 32 || by[i] <= -32 ? 0u : by[i] >= 0 ? v[i] << by[i] : v[i] >> -by[i]); }
NEON uint8x8_t vqadd_u8(uint8x8_t a, uint8x8_t b) { EACH(uint8x8_t, (uint8_t)LEAST(a[i] + b[i], 255)); }

#define DEINTERLEAVE(name, element, T, ways)                                                                                                         \
    NEON T name(const element *p)                                                                                                                    \
    {                                                                                                                                                \
        T r;                                                                                                                                         \
        for (unsigned i = 0; i < LANES(r.val[0]); i++)                                                                                               \
            for (unsigned w = 0; w < (ways); w++) r.val[w][i] = p[i * (ways) + w];                                                                    \
        return r;                                                                                                                                    \
    }
#define INTERLEAVE(name, element, T, ways)                                                                                                           \
    NEON void name(element *p, T v)                                                                                                                  \
    {                                                                                                                                                \
        for (unsigned i = 0; i < LANES(v.val[0]); i++)                                                                                               \
            for (unsigned w = 0; w < (ways); w++) p[i * (ways) + w] = v.val[w][i];                                                                    \
    }
DEINTERLEAVE(vld4q_u16, uint16_t, uint16x8x4_t, 4u)
DEINTERLEAVE(vld4_u8, uint8_t, uint8x8x4_t, 4u)
INTERLEAVE(vst4_u8, uint8_t, uint8x8x4_t, 4u)
INTERLEAVE(vst3q_u16, uint16_t, uint16x8x3_t, 3u)

NEON float32x4_t vabsq_f32(float32x4_t v) { EACH(float32x4_t, fabsf(v[i])); }
NEON float32x4_t vmlaq_f32(float32x4_t a, float32x4_t b, float32x4_t c) { const float32x4_t product = b * c; return a + product; }
/* Off by 2^-9, as the CPU's estimate may be. */
NEON float32x4_t vrsqrteq_f32(float32x4_t v) { EACH(float32x4_t, 1.001953125f / sqrtf(v[i])); }
NEON float32x4_t vrsqrtsq_f32(float32x4_t a, float32x4_t b) { EACH(float32x4_t, (3.0f - a[i] * b[i]) * 0.5f); }

NEON uint8x16_t vqaddq_u8(uint8x16_t a, uint8x16_t b) { EACH(uint8x16_t, (uint8_t)LEAST(a[i] + b[i], 255)); }
NEON uint8x16_t vqsubq_u8(uint8x16_t a, uint8x16_t b) { EACH(uint8x16_t, (uint8_t)(a[i] > b[i] ? a[i] - b[i] : 0)); }
NEON uint16x8_t vpaddlq_u8(uint8x16_t v) { EACH(uint16x8_t, (uint16_t)(v[2u * i] + v[2u * i + 1u])); }
NEON uint8x8_t vabd_u8(uint8x8_t a, uint8x8_t b) { EACH(uint8x8_t, (uint8_t)(a[i] > b[i] ? a[i] - b[i] : b[i] - a[i])); }
NEON uint16x8_t vmovl_u8(uint8x8_t v) { EACH(uint16x8_t, v[i]); }
NEON uint32x4_t vmovl_u16(uint16x4_t v) { EACH(uint32x4_t, v[i]); }
NEON uint16x8_t vmull_u8(uint8x8_t a, uint8x8_t b) { EACH(uint16x8_t, (uint16_t)(a[i] * b[i])); }
NEON uint8x8_t vqrshrn_n_u16(uint16x8_t v, int n) { EACH(uint8x8_t, (uint8_t)LEAST((v[i] + (1 << (n - 1))) >> n, 255)); }
NEON float32x4_t vcvtq_f32_u32(uint32x4_t v) { EACH(float32x4_t, (float)v[i]); }
NEON uint32x2_t vsra_n_u32(uint32x2_t a, uint32x2_t b, int n) { EACH(uint32x2_t, a[i] + (b[i] >> n)); }
NEON uint32x2_t vreinterpret_u32_u8(uint8x8_t v) { return (uint32x2_t)v; }
NEON uint8x16_t vreinterpretq_u8_u32(uint32x4_t v) { return (uint8x16_t)v; }
NEON uint32x4_t vreinterpretq_u32_u16(uint16x8_t v) { return (uint32x4_t)v; }
NEON float32x2_t vmul_lane_f32(float32x2_t a, float32x2_t v, int k) { return a * vdup_n_f32(v[k]); }
NEON float32x2_t vmla_lane_f32(float32x2_t a, float32x2_t b, float32x2_t v, int k) { const float32x2_t product = b * vdup_n_f32(v[k]); return a + product; }
NEON float32x2_t vmul_n_f32(float32x2_t a, float x) { return a * vdup_n_f32(x); }
NEON float32x2_t vneg_f32(float32x2_t v) { return -v; }

#endif
