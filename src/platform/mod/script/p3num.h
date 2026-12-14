/* p3num: the deterministic number layer of the restricted gameplay script profile (lane the interpreter work, B1/E1; DESIGN-v2 §2.4,
 * owner decision N1). Every function here gives the same bits on lx/l64/w32/w64/linux-aarch64/android-arm64:
 * only IEEE-754 binary64 basic operations (+ - * / and sqrt, each correctly rounded by the standard) and integer
 * bit manipulation. No libm, no printf/strtod, no x87 (i386 builds use -msse2 -mfpmath=sse), no FMA contraction
 * (-ffp-contract=off), and the FP environment (round to nearest, no flush-to-zero, no denormals-are-zero) is forced
 * on entry to every script call and restored afterwards (p3n_fpenv_enter / p3n_fpenv_leave).
 * The proof is tools/p3/tests/p3script_test.cpp `corpus` / `vmcorpus` (docs/p3/MODAPI-SCRIPT.md "N1"). */
#ifndef P3NUM_H
#define P3NUM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Largest integer n such that every integer in [-n, n] is exactly representable: 2^53 - 1. */
#define P3N_SAFE_INT 9007199254740991.0
#define P3N_SAFE_INT_I64 INT64_C(9007199254740991)

double p3n_floor(double x);  /* exact (bit masking) */
double p3n_ceil(double x);   /* exact */
double p3n_trunc(double x);  /* exact */
double p3n_sqrt(double x);   /* IEEE correctly rounded (SSE2 sqrtsd / AArch64 fsqrt) */
double p3n_round(double x);  /* nearest, ties away from zero ("school rounding"); NaN/inf unchanged; -0.4 -> -0 */
double p3n_mod(double a, double b);  /* Luau's a - floor(a/b)*b with p3n_floor */
double p3n_idiv(double a, double b); /* floor(a/b) with p3n_floor */
double p3n_pow(double a, double b);  /* integer exponents |b| <= 64 by repeated squaring (defined order), else NaN.
                                         Never reachable from admitted source (`^` is refused by the checker). */

/* Canonical bits of a double for hashing / serialising: every NaN becomes 0x7FF8000000000000. -0 is kept. */
uint64_t p3n_canon_bits(double x);
uint64_t p3n_bits(double x);
double p3n_from_bits(uint64_t b);

/* Decimal text -> double, deterministic by construction (no strtod): [+-] digits [. digits] [e|E [+-] digits], or a hex
 * integer 0x... <= 2^53. The value must be exactly computable by ONE correctly rounded IEEE operation (Clinger's fast path):
 * the significant digits as an integer m <= 2^53 and the power of ten |e| <= 22 (or m * 10^(e-22) <= 2^53 for e > 22).
 * Returns P3N_OK, P3N_MALFORMED (not a number) or P3N_TOO_PRECISE (a number with more digits than the profile allows:
 * the checker says "at most 15 significant digits"). Leading/trailing ASCII spaces are allowed when `spaces` is 1.
 * Text longer than P3N_TEXT_MAX bytes (spaces included) is P3N_MALFORMED at once: the work of a conversion is bounded
 * (string coercion is one VM instruction), and every truncated exponent is then provably out of range. */
#define P3N_TEXT_MAX 128
enum { P3N_OK = 0, P3N_MALFORMED = 1, P3N_TOO_PRECISE = 2, P3N_NOT_FINITE = 3, P3N_RANGE = 4, P3N_FRACTION = 5,
       P3N_ZERO_DIV = 6 };
int p3n_str2d(const char *s, size_t len, int spaces, double *out);

/* The ONE rounding where a script number becomes a game integer (owner decision N1): round to nearest, ties away from
 * zero (p3n_round), then -0 -> 0, then the range check [lo, hi]. NaN/inf -> P3N_NOT_FINITE, out of range -> P3N_RANGE. */
int p3n_to_game_int(double x, int64_t lo, int64_t hi, int64_t *out);

/* Exact integer test: finite, no fraction, |x| <= 2^53-1. */
int p3n_is_safe_int(double x);

/* Scale(x, num, den) of DESIGN-v2 §2.4 / §2.6: the exact rational x*num/den, ONE truncation toward zero, canonical zero.
 * x, num, den must be safe integers (P3N_FRACTION / P3N_RANGE otherwise), den != 0 (P3N_ZERO_DIV); the result must be a
 * safe integer (P3N_RANGE). The product is computed in 128-bit integer arithmetic (no double rounding anywhere). */
int p3n_scale(double x, double num, double den, double *out);

/* FP environment: enter forces round-to-nearest, no FTZ/DAZ (x86 MXCSR = 0x1F80; AArch64 FPCR = 0) and returns the previous
 * state for leave. Every script call is bracketed by them (also when the call ends in an error or a budget stop). */
uint64_t p3n_fpenv_enter(void);
void p3n_fpenv_leave(uint64_t saved);
/* Test helper: make the environment hostile (flush-to-zero, denormals-are-zero, round toward +inf). */
void p3n_fpenv_dirty(void);

/* Shortest round-trip decimal text of a double, the same algorithm and bytes as Luau's tostring (lnumprint.cpp,
 * Schubfach, integer arithmetic only). buf must hold P3N_NUM2STR_MAX bytes; returns the length. */
#define P3N_NUM2STR_MAX 48
size_t p3n_num2str(char *buf, double x);

#ifdef __cplusplus
}
#endif
#endif
