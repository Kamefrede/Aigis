/* Force-included into the p4decomp translation units only (CMakeLists.txt).
 *
 * The decomp calls these libc names, and retail binds each one to a guest
 * function (the addresses are the retail ELF's). A host libc pointer must never
 * reach the guest heap, and guest state (strtok's save pointer) must stay in
 * the guest, so each name is renamed to its retail target. Native game-facing
 * callers use the same cores. Only reviewed host-adapter caller/symbol pairs
 * retain host libc; tools/crt_guard.py rejects every other host CRT reference.
 *
 * The heap, string, comparison, conversion, vsprintf and qsort aliases below
 * name their retail entry points. Allocation uses the literal retail EE
 * newlib heap behind the original EE-width boundary. */
#ifndef P4PC_LIBC_RENAME_H
#define P4PC_LIBC_RENAME_H

/* P3: no identical twin for retail 0043ece8 (malloc): the decomp's own body is used */
#define free    func_00520748
#define realloc func_00522f98
#define calloc  func_0051e150
/* Host-equivalent byte operations still enter through EE-width functions.
 * A native size_t callback is not the game's four-byte size_t contract. */
#define memcpy  func_00521250
#define memmove func_00521300
#define memset  func_00521408
#define strlen  func_00524388
#define strncpy func_00524828
#define strncat func_005244c0
#define strstr  func_00524a50
/* P3: no identical twin for retail 00443f18 (strtok): the decomp's own body is used */
#define vsprintf func_005288c8
#define sprintf func_00523ac8
#define printf func_005225a8
#ifdef P3_DECL_PRINTF
/* the decomp's include/libc.h declares it this way; a unit that calls it before including libc.h otherwise declares it implicitly (a
 * conflict). Only those units ask for it (tools/p3_mirror.py UNIT_DEFINES): others declare their own retail view. */
int printf(const char *fmt, ...);
int sprintf(char *buffer, const char *fmt, ...);
#endif
/* P3: no identical twin for retail 00446e88 (vprintf): the decomp's own body is used */
#define sscanf func_00523b40
/* These are matched EE SDK functions, not POSIX struct-stat/process APIs.
 * Keep their game bodies out of the host symbol namespace as well. */
#define fstat func_00503918
#define kill func_00503938

/* The EE conversions use 64-bit accumulation; atoi keeps the low 32 bits.
 * Comparisons return the exact unsigned-byte difference, not only its sign. */
#define atoi func_0051e0f0
#define memcmp func_005211b8
#define strcmp func_00524128
#define strncmp func_00524670

/* Equal-key order affects render-time effect RNG consumption. Use retail's
 * partition/insertion order, not the platform CRT's permitted permutation. */
#define qsort func_005225f8
#ifdef P3_DECL_PRINTF
void qsort(void *base, size_t count, size_t width, int (*compare)(const void *, const void *));
#endif

/* The float libm: retail's cores (src/platform/ee_libm.c, translated from the asm) and not the host's. glibc's sinf under the EE's round-toward-zero MXCSR
 * returns 0.99999994 for sin(pi/2): the "Living Room" caption of the field (FldPanel2dUpdate: `if (!(sinf(x) < 1.0f))`) never opened. */
/* glibc's math.h pastes function names into __DECL_SIMD_<name> after expanding them: give the renamed names the empty declaration it expects. */
#define __DECL_SIMD_func_0052e878
#define __DECL_SIMD_func_0052e6d8
#define __DECL_SIMD_func_0052e930
#define __DECL_SIMD_func_0052e408
#define __DECL_SIMD_func_0052e788
#define sinf  func_0052e878
#define cosf  func_0052e6d8
#define tanf  func_0052e930
#define atanf func_0052e408
#define fabsf func_0052e788
/* A game unit's sqrtf is the EE's sqrt.s in retail (the root of the magnitude, to nearest), never the library function at 0052c398, which only libm calls and
 * which gives a NaN for a negative number: the damage formulas take the root of (attack power - 30). */
float p4pc_ee_sqrt(float a);
#define sqrtf p4pc_ee_sqrt
#define __ieee754_sqrtf func_0052c398
/* Persona 3: libm and runtime entry points the decomp calls by name that Izanagi's table did not rename. Each is a retail function the
 * decomp's own body for is an unverified draft (not compiled), so until a native body exists they bind to the retail address (a trap). */
#define __DECL_SIMD_func_0051e0e0
#define __DECL_SIMD_func_0052e9a0
#define __DECL_SIMD_func_0052e9e8
#define __DECL_SIMD_func_0052ea00
#define __DECL_SIMD_func_0052ea18
#define __DECL_SIMD_func_0052e118
#define abs     func_0051e0e0
#define acosf   func_0052e9e8
#define asinf   func_0052ea00
#define atan2f  func_0052ea18

/* RenderWare's double sin, cos and atan2 (RwSin/RwCos/RwATan2 expand to them here) are retail's float cores too: retail has no double versions
 * (RwMatrixRotate calls sinf and cosf), and glibc's under round-toward-zero returned a NaN for cos(98 degrees) that the EE add read as FLT_MAX. */
#define __DECL_SIMD_p4pc_rw_sin
#define __DECL_SIMD_p4pc_rw_sinf
#define __DECL_SIMD_p4pc_rw_sinl
#define __DECL_SIMD_p4pc_rw_sinf16
#define __DECL_SIMD_p4pc_rw_sinf32
#define __DECL_SIMD_p4pc_rw_sinf64
#define __DECL_SIMD_p4pc_rw_sinf128
#define __DECL_SIMD_p4pc_rw_sinf32x
#define __DECL_SIMD_p4pc_rw_sinf64x
#define __DECL_SIMD_p4pc_rw_cos
#define __DECL_SIMD_p4pc_rw_cosf
#define __DECL_SIMD_p4pc_rw_cosl
#define __DECL_SIMD_p4pc_rw_cosf16
#define __DECL_SIMD_p4pc_rw_cosf32
#define __DECL_SIMD_p4pc_rw_cosf64
#define __DECL_SIMD_p4pc_rw_cosf128
#define __DECL_SIMD_p4pc_rw_cosf32x
#define __DECL_SIMD_p4pc_rw_cosf64x
#define __DECL_SIMD_p4pc_rw_atan2
#define __DECL_SIMD_p4pc_rw_atan2f
#define __DECL_SIMD_p4pc_rw_atan2l
#define __DECL_SIMD_p4pc_rw_atan2f16
#define __DECL_SIMD_p4pc_rw_atan2f32
#define __DECL_SIMD_p4pc_rw_atan2f64
#define __DECL_SIMD_p4pc_rw_atan2f128
#define __DECL_SIMD_p4pc_rw_atan2f32x
#define __DECL_SIMD_p4pc_rw_atan2f64x
#define sin   p4pc_rw_sin
#define cos   p4pc_rw_cos
#define atan2 p4pc_rw_atan2

/* RenderWare's squared-length roots use the retail integer sqrtf core, whose
 * nearest result on these nonnegative normal/zero inputs is the EE sqrt.s
 * result (RwV3dNormalize, 003e40b0). The generic RW approximation could produce
 * length 1.00007 and an out-of-domain heading acos. Disable those tables; the
 * EE launcher supplies the reciprocal division's nearest rounding. */
extern float sqrtf(float);
#define rwSqrtMacro(_root, _input) (*(_root) = sqrtf(_input))
#define rwInvSqrtMacro(_recip, _input) (*(_recip) = 1.0f / sqrtf(_input))
#define rwSqrtInvSqrtMacro(_root, _recip, _input) \
    do { \
        float p4_len = sqrtf(_input); \
        *(_root) = p4_len; \
        *(_recip) = (p4_len > 0.0f) ? 1.0f / p4_len : p4_len; \
    } while (0)

/* Double pow/log/sqrt run the literal retail cores in ee_dlibm.c through
 * ee_dfloat.c's register-class adapters. Their operations are software-double
 * fp-bit arithmetic, including truncation, FTZ and retail NaN propagation. */
#define __DECL_SIMD_p4pc_ee_pow
#define __DECL_SIMD_p4pc_ee_powf
#define __DECL_SIMD_p4pc_ee_powl
#define __DECL_SIMD_p4pc_ee_powf16
#define __DECL_SIMD_p4pc_ee_powf32
#define __DECL_SIMD_p4pc_ee_powf64
#define __DECL_SIMD_p4pc_ee_powf128
#define __DECL_SIMD_p4pc_ee_powf32x
#define __DECL_SIMD_p4pc_ee_powf64x
#define __DECL_SIMD_p4pc_ee_log
#define __DECL_SIMD_p4pc_ee_logf
#define __DECL_SIMD_p4pc_ee_logl
#define __DECL_SIMD_p4pc_ee_logf16
#define __DECL_SIMD_p4pc_ee_logf32
#define __DECL_SIMD_p4pc_ee_logf64
#define __DECL_SIMD_p4pc_ee_logf128
#define __DECL_SIMD_p4pc_ee_logf32x
#define __DECL_SIMD_p4pc_ee_logf64x
#define pow p4pc_ee_pow
#define log p4pc_ee_log
#define sqrt p4pc_ee_dsqrt
/* acos and fabs on a double (the field camera, the scene yaw, the effect waves): retail takes and returns the double as raw bits in a GPR (func_0052e9a0 -> func_00528ae0,
 * func_0052e118), but the decomp spells them `f64 acos(f64)`, whose result an i386 caller reads from st(0): the bits came back in edx:eax and the caller read an empty
 * x87 stack (NaN: MT_Scene_GetDirectionYaw made every path yaw NaN and MT_Scene_WrapAngles then spun forever). The adapters of ee_dfloat.c convert the registers. */
#define __DECL_SIMD_p4pc_ee_acos
#define __DECL_SIMD_p4pc_ee_acosf
#define __DECL_SIMD_p4pc_ee_acosl
#define __DECL_SIMD_p4pc_ee_acosf16
#define __DECL_SIMD_p4pc_ee_acosf32
#define __DECL_SIMD_p4pc_ee_acosf64
#define __DECL_SIMD_p4pc_ee_acosf128
#define __DECL_SIMD_p4pc_ee_acosf32x
#define __DECL_SIMD_p4pc_ee_acosf64x
#define __DECL_SIMD_p4pc_ee_fabs
#define __DECL_SIMD_p4pc_ee_fabsf
#define __DECL_SIMD_p4pc_ee_fabsl
#define __DECL_SIMD_p4pc_ee_fabsf16
#define __DECL_SIMD_p4pc_ee_fabsf32
#define __DECL_SIMD_p4pc_ee_fabsf64
#define __DECL_SIMD_p4pc_ee_fabsf128
#define __DECL_SIMD_p4pc_ee_fabsf32x
#define __DECL_SIMD_p4pc_ee_fabsf64x
#define acos p4pc_ee_acos
#define fabs p4pc_ee_fabs

#endif /* P4PC_LIBC_RENAME_H */
