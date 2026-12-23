#ifndef P4PC_NATIVE_FLOAT_H
#define P4PC_NATIVE_FLOAT_H

/* Every unit of an OFF build sees this: the VU0 code takes its native vector route (src/vu0.c, config/rwclean/port/rwc_vu0.c) whatever the
 * thread's mode. The game thread still enters the EE's scalar mode (src/crt.c); VU0's rounding showed no gameplay difference, the scalar mode did. */
#define P4PC_NATIVE_FLOAT 1

/* P4_EE_FLOAT=OFF (cmake/p3/050-flags.cmake) force-includes this into every unit: each call to an EE float helper of eefloat.h and
 * ee_dfloat.h becomes the native operation, whichever header (this tree's or Izanagi's) or generator (tools/p3_mirror.py's sqrt.s,
 * include/p4pc/vu0.h's sqrt/rsqrt, libc_rename.h's pow/log/sqrt/acos/fabs) wrote the call. The rule for the Vita: native floats,
 * PS2 behaviour back only where a measured gameplay difference shows. An object-like macro also renames the declarations, which then
 * redeclare these functions, and covers a helper taken by address. src/platform/ee_float.c and ee_dfloat.c define the helpers
 * themselves and set P4PC_EE_FLOAT_IMPL (cmake/p3/100-port.cmake). The ones that may call libm are out of line in
 * src/platform/native_float.c: tools/gen_port.py refuses a decomp unit that names a libm function (its own libm is the retail one). */
#ifndef P4PC_EE_FLOAT_IMPL
static inline float p4pc_native_add(float a, float b) { return a + b; }
static inline float p4pc_native_sub(float a, float b) { return a - b; }
static inline float p4pc_native_div(float a, float b) { return a / b; }
static inline float p4pc_native_sqrt(float a) { return __builtin_sqrtf(a); }   /* to nearest where the launcher compiles the unit */
float p4pc_native_rsqrt(float a, float b);
double p4pc_native_dsqrt(double x);
double p4pc_native_pow(double x, double y);
double p4pc_native_log(double x);
double p4pc_native_log10(double x);
double p4pc_native_acos(double x);
static inline double p4pc_native_fabs(double x) { return __builtin_fabs(x); }
#define p4pc_ee_add p4pc_native_add
#define p4pc_ee_sub p4pc_native_sub
#define p4pc_ee_div p4pc_native_div
#define p4pc_ee_sqrt p4pc_native_sqrt
#define p4pc_ee_rsqrt p4pc_native_rsqrt
#define p4pc_ee_dsqrt p4pc_native_dsqrt
#define p4pc_ee_pow p4pc_native_pow
#define p4pc_ee_log p4pc_native_log
#define p4pc_ee_log10 p4pc_native_log10
#define p4pc_ee_acos p4pc_native_acos
#define p4pc_ee_fabs p4pc_native_fabs
/* glibc's math.h pastes __DECL_SIMD_ onto each libm name, which libc_rename.h's renames now turn into these (libc_rename.h has the
 * same list for its p4pc_ee_ names). */
#define __DECL_SIMD_p4pc_native_dsqrt
#define __DECL_SIMD_p4pc_native_dsqrtf
#define __DECL_SIMD_p4pc_native_dsqrtl
#define __DECL_SIMD_p4pc_native_dsqrtf16
#define __DECL_SIMD_p4pc_native_dsqrtf32
#define __DECL_SIMD_p4pc_native_dsqrtf64
#define __DECL_SIMD_p4pc_native_dsqrtf128
#define __DECL_SIMD_p4pc_native_dsqrtf32x
#define __DECL_SIMD_p4pc_native_dsqrtf64x
#define __DECL_SIMD_p4pc_native_pow
#define __DECL_SIMD_p4pc_native_powf
#define __DECL_SIMD_p4pc_native_powl
#define __DECL_SIMD_p4pc_native_powf16
#define __DECL_SIMD_p4pc_native_powf32
#define __DECL_SIMD_p4pc_native_powf64
#define __DECL_SIMD_p4pc_native_powf128
#define __DECL_SIMD_p4pc_native_powf32x
#define __DECL_SIMD_p4pc_native_powf64x
#define __DECL_SIMD_p4pc_native_log
#define __DECL_SIMD_p4pc_native_logf
#define __DECL_SIMD_p4pc_native_logl
#define __DECL_SIMD_p4pc_native_logf16
#define __DECL_SIMD_p4pc_native_logf32
#define __DECL_SIMD_p4pc_native_logf64
#define __DECL_SIMD_p4pc_native_logf128
#define __DECL_SIMD_p4pc_native_logf32x
#define __DECL_SIMD_p4pc_native_logf64x
#define __DECL_SIMD_p4pc_native_log10
#define __DECL_SIMD_p4pc_native_log10f
#define __DECL_SIMD_p4pc_native_log10l
#define __DECL_SIMD_p4pc_native_log10f16
#define __DECL_SIMD_p4pc_native_log10f32
#define __DECL_SIMD_p4pc_native_log10f64
#define __DECL_SIMD_p4pc_native_log10f128
#define __DECL_SIMD_p4pc_native_log10f32x
#define __DECL_SIMD_p4pc_native_log10f64x
#define __DECL_SIMD_p4pc_native_acos
#define __DECL_SIMD_p4pc_native_acosf
#define __DECL_SIMD_p4pc_native_acosl
#define __DECL_SIMD_p4pc_native_acosf16
#define __DECL_SIMD_p4pc_native_acosf32
#define __DECL_SIMD_p4pc_native_acosf64
#define __DECL_SIMD_p4pc_native_acosf128
#define __DECL_SIMD_p4pc_native_acosf32x
#define __DECL_SIMD_p4pc_native_acosf64x
#define __DECL_SIMD_p4pc_native_fabs
#define __DECL_SIMD_p4pc_native_fabsf
#define __DECL_SIMD_p4pc_native_fabsl
#define __DECL_SIMD_p4pc_native_fabsf16
#define __DECL_SIMD_p4pc_native_fabsf32
#define __DECL_SIMD_p4pc_native_fabsf64
#define __DECL_SIMD_p4pc_native_fabsf128
#define __DECL_SIMD_p4pc_native_fabsf32x
#define __DECL_SIMD_p4pc_native_fabsf64x
#endif

#endif
