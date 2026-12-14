/* p3num: deterministic numbers for the restricted script profile (see p3num.h). C99, no libm. */
#include "p3num.h"

#include <string.h>

#if defined(__SSE2__)
#include <emmintrin.h>
#elif defined(__aarch64__)
#else
#error "p3num: the restricted script profile needs SSE2 (x86, -msse2 -mfpmath=sse) or AArch64"
#endif

#if defined(__FLT_EVAL_METHOD__) && __FLT_EVAL_METHOD__ != 0
#error "p3num: excess precision (FLT_EVAL_METHOD != 0): build i386 with -msse2 -mfpmath=sse"
#endif
#if defined(__FAST_MATH__)
#error "p3num: -ffast-math breaks IEEE semantics"
#endif

uint64_t p3n_bits(double x)
{
    uint64_t u;
    memcpy(&u, &x, sizeof u);
    return u;
}

double p3n_from_bits(uint64_t u)
{
    double x;
    memcpy(&x, &u, sizeof x);
    return x;
}

uint64_t p3n_canon_bits(double x)
{
    return x != x ? UINT64_C(0x7FF8000000000000) : p3n_bits(x);
}

#define FRAC_MASK UINT64_C(0x000FFFFFFFFFFFFF)

static int exponent_of(uint64_t u)
{
    return (int)((u >> 52) & 0x7FF) - 1023;
}

double p3n_floor(double x)
{
    uint64_t u = p3n_bits(x), m;
    int e = exponent_of(u);
    if (e >= 52)
        return x; /* integral, inf or NaN */
    if (e < 0) {
        if ((u << 1) == 0)
            return x; /* +-0 */
        return (u >> 63) ? -1.0 : 0.0;
    }
    m = FRAC_MASK >> e;
    if ((u & m) == 0)
        return x;
    if (u >> 63)
        u += m; /* negative: away from zero */
    return p3n_from_bits(u & ~m);
}

double p3n_ceil(double x)
{
    uint64_t u = p3n_bits(x), m;
    int e = exponent_of(u);
    if (e >= 52)
        return x;
    if (e < 0) {
        if ((u << 1) == 0)
            return x;
        return (u >> 63) ? -0.0 : 1.0;
    }
    m = FRAC_MASK >> e;
    if ((u & m) == 0)
        return x;
    if (!(u >> 63))
        u += m;
    return p3n_from_bits(u & ~m);
}

double p3n_trunc(double x)
{
    uint64_t u = p3n_bits(x);
    int e = exponent_of(u);
    if (e >= 52)
        return x;
    if (e < 0)
        return p3n_from_bits(u & (UINT64_C(1) << 63));
    return p3n_from_bits(u & ~(FRAC_MASK >> e));
}

double p3n_round(double x)
{
    uint64_t u = p3n_bits(x), m, half;
    int e = exponent_of(u);
    if (e >= 52)
        return x;
    if (e < -1)
        return p3n_from_bits(u & (UINT64_C(1) << 63)); /* |x| < 0.5 -> +-0 */
    if (e == -1)
        return (u >> 63) ? -1.0 : 1.0; /* 0.5 <= |x| < 1 */
    m = FRAC_MASK >> e;
    half = (UINT64_C(1) << 51) >> e;
    u += half; /* magnitude + 0.5, carries into the exponent when needed */
    return p3n_from_bits(u & ~m);
}

double p3n_sqrt(double x)
{
#if defined(__SSE2__)
    __m128d v = _mm_set_sd(x);
    return _mm_cvtsd_f64(_mm_sqrt_sd(v, v));
#else
    double r;
    __asm__("fsqrt %d0, %d1" : "=w"(r) : "w"(x));
    return r;
#endif
}

double p3n_mod(double a, double b)
{
    return a - p3n_floor(a / b) * b;
}

double p3n_idiv(double a, double b)
{
    return p3n_floor(a / b);
}

double p3n_pow(double a, double b)
{
    double r = 1.0, base = a;
    int neg, n;
    if (!(b == b) || p3n_trunc(b) != b || b > 64.0 || b < -64.0)
        return p3n_from_bits(UINT64_C(0x7FF8000000000000));
    n = (int)b;
    neg = n < 0;
    if (neg)
        n = -n;
    while (n) {
        if (n & 1)
            r = r * base;
        base = base * base;
        n >>= 1;
    }
    return neg ? 1.0 / r : r;
}

int p3n_is_safe_int(double x)
{
    return x == x && x >= -P3N_SAFE_INT && x <= P3N_SAFE_INT && p3n_trunc(x) == x;
}

static int is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

/* 10^0 .. 10^22: every one is exactly representable in binary64. */
static const double kPow10[23] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
                                  1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
#define TWO53 (UINT64_C(1) << 53)

int p3n_str2d(const char *s, size_t len, int spaces, double *out)
{
    const char *p = s, *end = s + len;
    int neg = 0, any = 0, ndig = 0, exp10 = 0;
    uint64_t m = 0;
    double v;
    if (len > P3N_TEXT_MAX)
        return P3N_MALFORMED;
    if (spaces) {
        while (p < end && is_space(*p))
            p++;
        while (end > p && is_space(end[-1]))
            end--;
    }
    if (p == end)
        return P3N_MALFORMED;
    if (*p == '+' || *p == '-') {
        neg = *p == '-';
        p++;
    }
    if (end - p > 2 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
        while (p < end) {
            char c = *p;
            int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (d < 0)
                return P3N_MALFORMED;
            if (m > (TWO53 >> 4))
                return P3N_TOO_PRECISE;
            m = m * 16 + (uint64_t)d;
            any = 1;
            p++;
        }
        if (!any)
            return P3N_MALFORMED;
        if (m > TWO53)
            return P3N_TOO_PRECISE;
        v = (double)m;
        *out = neg ? -v : v;
        return P3N_OK;
    }
    while (p < end && *p >= '0' && *p <= '9') {
        int d = *p++ - '0';
        any = 1;
        if (m == 0 && d == 0)
            continue;
        if (ndig < 19) {
            m = m * 10 + (uint64_t)d;
            ndig++;
        } else if (d != 0) {
            return P3N_TOO_PRECISE;
        } else {
            exp10++;
        }
    }
    if (p < end && *p == '.') {
        p++;
        while (p < end && *p >= '0' && *p <= '9') {
            int d = *p++ - '0';
            any = 1;
            if (m == 0 && d == 0) {
                exp10--;
                continue;
            }
            if (ndig < 19) {
                m = m * 10 + (uint64_t)d;
                ndig++;
                exp10--;
            } else if (d != 0) {
                return P3N_TOO_PRECISE;
            }
        }
    }
    if (!any)
        return P3N_MALFORMED;
    if (p < end && (*p == 'e' || *p == 'E')) {
        int eneg = 0, e = 0, edig = 0;
        p++;
        if (p < end && (*p == '+' || *p == '-')) {
            eneg = *p == '-';
            p++;
        }
        while (p < end && *p >= '0' && *p <= '9') {
            if (e < 100000)
                e = e * 10 + (*p - '0');
            edig = 1;
            p++;
        }
        if (!edig)
            return P3N_MALFORMED;
        exp10 += eneg ? -e : e;
    }
    if (p != end)
        return P3N_MALFORMED;
    if (m == 0) {
        *out = neg ? -0.0 : 0.0;
        return P3N_OK;
    }
    while (m % 10 == 0) {
        m /= 10;
        exp10++;
    }
    if (m > TWO53)
        return P3N_TOO_PRECISE;
    while (exp10 > 22) {
        if (m > TWO53 / 10)
            return P3N_RANGE;
        m *= 10;
        exp10--;
    }
    if (exp10 < -22)
        return P3N_RANGE;
    v = (double)m; /* exact: m <= 2^53 */
    if (exp10 > 0)
        v = v * kPow10[exp10]; /* one correctly rounded operation */
    else if (exp10 < 0)
        v = v / kPow10[-exp10];
    *out = neg ? -v : v;
    return P3N_OK;
}

int p3n_to_game_int(double x, int64_t lo, int64_t hi, int64_t *out)
{
    double r;
    if (!(x == x) || x == 1.0 / 0.0 || x == -1.0 / 0.0)
        return P3N_NOT_FINITE;
    r = p3n_round(x);
    if (r == 0.0)
        r = 0.0; /* canonical zero */
    /* the conversion is defined only inside [-2^63, 2^63): check that first, then compare as integers (a bound such as
     * INT64_MAX is not a double: (double)INT64_MAX == 2^63) */
    if (!(r >= -9223372036854775808.0 && r < 9223372036854775808.0))
        return P3N_RANGE;
    if ((int64_t)r < lo || (int64_t)r > hi)
        return P3N_RANGE;
    *out = (int64_t)r;
    return P3N_OK;
}

/* 64x64 -> 128 multiply and 128/64 divide in 32-bit halves: the same integer arithmetic on every target (i386 has no
 * __int128). */
static void mul64(uint64_t a, uint64_t b, uint64_t *hi, uint64_t *lo)
{
    uint64_t a0 = a & 0xFFFFFFFFu, a1 = a >> 32, b0 = b & 0xFFFFFFFFu, b1 = b >> 32;
    uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    uint64_t mid = (p00 >> 32) + (p01 & 0xFFFFFFFFu) + (p10 & 0xFFFFFFFFu);
    *lo = (p00 & 0xFFFFFFFFu) | (mid << 32);
    *hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}

/* (hi:lo) / d, truncating; returns 0 when the quotient does not fit 64 bits. */
static int div128(uint64_t hi, uint64_t lo, uint64_t d, uint64_t *q)
{
    uint64_t r = 0, quo = 0;
    int i;
    if (hi >= d)
        return 0;
    r = hi;
    for (i = 63; i >= 0; i--) {
        int top = (int)(r >> 63);
        r = (r << 1) | ((lo >> i) & 1);
        if (top || r >= d) {
            r -= d;
            quo |= UINT64_C(1) << i;
        }
    }
    *q = quo;
    return 1;
}

int p3n_scale(double x, double num, double den, double *out)
{
    int64_t xi, ni, di;
    uint64_t ax, an, ad, hi, lo, q;
    int neg;
    if (!(x == x) || !(num == num) || !(den == den))
        return P3N_NOT_FINITE;
    if (p3n_trunc(x) != x || p3n_trunc(num) != num || p3n_trunc(den) != den)
        return x - x != 0.0 || num - num != 0.0 || den - den != 0.0 ? P3N_NOT_FINITE : P3N_FRACTION;
    if (!p3n_is_safe_int(x) || !p3n_is_safe_int(num) || !p3n_is_safe_int(den))
        return P3N_RANGE;
    if (den == 0.0)
        return P3N_ZERO_DIV;
    xi = (int64_t)x;
    ni = (int64_t)num;
    di = (int64_t)den;
    neg = (xi < 0) ^ (ni < 0) ^ (di < 0);
    ax = (uint64_t)(xi < 0 ? -xi : xi);
    an = (uint64_t)(ni < 0 ? -ni : ni);
    ad = (uint64_t)(di < 0 ? -di : di);
    mul64(ax, an, &hi, &lo);
    if (!div128(hi, lo, ad, &q) || q > (uint64_t)P3N_SAFE_INT_I64)
        return P3N_RANGE;
    *out = q == 0 ? 0.0 : neg ? -(double)q : (double)q;
    return P3N_OK;
}

uint64_t p3n_fpenv_enter(void)
{
#if defined(__SSE2__)
    unsigned old = _mm_getcsr();
    _mm_setcsr(0x1F80u); /* all exceptions masked, round to nearest, FTZ = DAZ = 0, flags clear */
    return old;
#else
    uint64_t old;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(old));
    __asm__ __volatile__("msr fpcr, %0" : : "r"((uint64_t)0)); /* RN, no FZ, no DN, no AHP, traps off */
    return old;
#endif
}

void p3n_fpenv_leave(uint64_t saved)
{
#if defined(__SSE2__)
    _mm_setcsr((unsigned)saved);
#else
    __asm__ __volatile__("msr fpcr, %0" : : "r"(saved));
#endif
}

void p3n_fpenv_dirty(void)
{
#if defined(__SSE2__)
    _mm_setcsr(0x1F80u | 0x8000u /* FTZ */ | 0x0040u /* DAZ */ | 0x4000u /* RC = round up */);
#else
    uint64_t v = (UINT64_C(1) << 24) /* FZ */ | (UINT64_C(1) << 25) /* DN */ | (UINT64_C(1) << 22) /* RP */;
    __asm__ __volatile__("msr fpcr, %0" : : "r"(v));
#endif
}
