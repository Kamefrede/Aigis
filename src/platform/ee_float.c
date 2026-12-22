/* EE add.s, sub.s, div.s and sqrt.s for the decomp mirror: tools/ee_float_cc.py rewrites every float fadd, fsub, fdiv and sqrt there to these
 * (include/p4pc/eefloat.h). Built at -O2 like the rest of the tree; the helpers are bit exact and independent of MXCSR. */
#if defined(__linux__) && defined(__x86_64__) && !defined(__ANDROID__) && defined(__SSE2__)
#define P4_FPTRAP_AVAILABLE 1   /* the P4PC_FPTRAP diagnostic at the end of this file */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif
#endif
#include <string.h>

#include "p4pc/eefloat.h"
#include "p4pc/hostmath.h"

static uint32_t bits_of(float f)
{
    uint32_t u;

    memcpy(&u, &f, sizeof u);
    return u;
}

static float float_of(uint32_t u)
{
    float f;

    memcpy(&f, &u, sizeof f);
    return f;
}

/* P4PC_EE_COUNT (compile-time, dev measurement only, never in a shipping build): counts how often the EE's float rules differ from what the host's plain
 * round-toward-zero / flush-to-zero SSE unit (the same unit an ARM VFP in RZ + flush-to-zero mode would be) does with the same operands, per call of the
 * out-of-line adder, divider and square root. A line `p4pc ee_count: flip N key=value ...` of cumulative counts every 1000 flips (tools/p3/perf/eecount.py).
 * The counters are plain increments on the game thread: the game's results are the same as without the macro. */
#ifdef P4PC_EE_COUNT
#include <stdio.h>
enum {
    EC_ADD, EC_ADD_OPP, EC_ADD_OPP_D2, EC_ADD_DIFF_RZ, EC_ADD_DIFF_OPP, EC_ADD_ZERO_IN, EC_ADD_DENORM_IN, EC_ADD_E255, EC_ADD_FLUSH, EC_ADD_SLOW,
    EC_DIV, EC_DIV_ZERO, EC_DIV_DIFF_RZ, EC_DIV_DENORM_IN, EC_SQRT, EC_SQRT_NEG, EC_SQRT_DIFF_RZ, EC_RSQRT, EC_RSQRT_DIFF_RZ, EC_ADD_CHECKED, EC_ADD_CHECK_BAD, EC_N
};
static const char *const ec_names[EC_N] = {
    "add", "add_opp", "add_opp_d2", "add_diff_rz", "add_diff_opp", "add_zero_in", "add_denorm_in", "add_e255", "add_flush", "add_slow",
    "div", "div_zero", "div_diff_rz", "div_denorm_in", "sqrt", "sqrt_neg", "sqrt_diff_rz", "rsqrt", "rsqrt_diff_rz", "add_checked", "add_check_bad"
};
static uint64_t ec_n[EC_N];

static uint32_t ec_native_add(uint32_t x, uint32_t y)
{
    float a = float_of(x), b = float_of(y), r;

    __asm__("" : "+x"(a), "+x"(b));
    r = a + b;
    __asm__("" : "+x"(r));
    return bits_of(r);
}

static void ec_add(uint32_t x, uint32_t y, uint32_t ee)
{
    const uint32_t ex = (x >> 23) & 255u, ey = (y >> 23) & 255u;
    const int zx = ex == 0u, zy = ey == 0u;

    ec_n[EC_ADD]++;
    if (zx && (x & ((1u << 23) - 1u))) ec_n[EC_ADD_DENORM_IN]++;
    if (zy && (y & ((1u << 23) - 1u))) ec_n[EC_ADD_DENORM_IN]++;
    if (zx || zy) ec_n[EC_ADD_ZERO_IN]++;
    if (ex == 255u || ey == 255u) {
        ec_n[EC_ADD_E255]++;
        return;
    }
    if (!zx && !zy && ((x ^ y) & 0x80000000u)) {
        const int d = (int)ex - (int)ey;

        ec_n[EC_ADD_OPP]++;
        if (d >= 2 || d <= -2) ec_n[EC_ADD_OPP_D2]++;
    }
    if (ee != ec_native_add(x, y)) {
        ec_n[EC_ADD_DIFF_RZ]++;
        if ((x ^ y) & 0x80000000u) ec_n[EC_ADD_DIFF_OPP]++;
    }
    if ((ee & 0x7FFFFFFFu) == 0u && !zx && !zy && (x & 0x7FFFFFFFu) != (y & 0x7FFFFFFFu)) ec_n[EC_ADD_FLUSH]++;
}

static void ec_div(uint32_t x, uint32_t y, uint32_t ee)
{
    float a = float_of(x), b = float_of(y), r;

    ec_n[EC_DIV]++;
    if (((x >> 23) & 255u) == 0u && (x & ((1u << 23) - 1u))) ec_n[EC_DIV_DENORM_IN]++;
    if (((y >> 23) & 255u) == 0u && (y & ((1u << 23) - 1u))) ec_n[EC_DIV_DENORM_IN]++;
    if (((y >> 23) & 255u) == 0u) {
        ec_n[EC_DIV_ZERO]++;
        return;
    }
    if (((x >> 23) & 255u) == 255u || ((y >> 23) & 255u) == 255u) return;
    __asm__("" : "+x"(a), "+x"(b));
    r = a / b;
    __asm__("" : "+x"(r));
    if (bits_of(r) != ee) ec_n[EC_DIV_DIFF_RZ]++;
}

static void ec_sqrt(uint32_t x, uint32_t ee)
{
    float a = float_of(x), r;

    ec_n[EC_SQRT]++;
    if (x & 0x80000000u) ec_n[EC_SQRT_NEG]++;
    if (((x >> 23) & 255u) == 0u || ((x >> 23) & 255u) == 255u || (x & 0x80000000u)) return;
    __asm__("" : "+x"(a));
    r = __builtin_sqrtf(a);
    __asm__("" : "+x"(r));
    if (bits_of(r) != ee) ec_n[EC_SQRT_DIFF_RZ]++;
}

static void ec_flip(unsigned flip)
{
    int i;

    if (flip % 1000u != 0u) return;
    fprintf(stderr, "p4pc ee_count: flip %u", flip);
    for (i = 0; i < EC_N; i++) fprintf(stderr, " %s=%llu", ec_names[i], (unsigned long long)ec_n[i]);
    fprintf(stderr, "\n");
}
extern void (*p4pc_ee_count_flip)(unsigned flip);
#endif /* P4PC_EE_COUNT */

/* The add/sub through the host adder (p4pc_ee_add_hw_bits, include/p4pc/eefloat.h), on the game thread once it is in the EE float mode (src/crt.c reads
 * P4PC_EE_ADD_HW and calls p4pc_ee_float_init, which checks the mode): 0 = the integer adder (every host, any other thread), 1 = the host adder, 2 = the host
 * adder checked against the integer one on every call (P4PC_EE_ADD_HW=check: a mismatch is reported through p4pc_ee_add_report and the integer result is
 * returned). */
int p4pc_ee_add_hw = 0;
void (*p4pc_ee_add_report)(uint32_t a, uint32_t b);   /* set by src/crt.c: the trap that names the operands of a mismatch */

/* The host adder is the EE's only in the EE float mode (round toward zero, flush-to-zero, denormals-are-zero): the calling thread has to be in it. */
static int thread_in_ee_mode(void)
{
#if defined(__aarch64__)
    return (p4pc_fpcr_get() & P4PC_FPCR_EE) == P4PC_FPCR_EE;
#elif defined(__SSE2__)
    return (_mm_getcsr() & P4PC_MXCSR_EE) == P4PC_MXCSR_EE;
#else
    return 0;
#endif
}

#if defined(P4_FPTRAP_AVAILABLE)
static void fptrap_init(void);
#else
static void fptrap_init(void) {}
#endif

/* Called once on the game thread, after it is in the EE float mode (src/crt.c). P4PC_FPTRAP (end of this file) arms its float-exception diagnostic here. */
void p4pc_ee_float_init(int mode)
{
    p4pc_ee_add_hw = thread_in_ee_mode() ? mode : 0;
    fptrap_init();
#ifdef P4PC_EE_COUNT
    p4pc_ee_count_flip = ec_flip;
#endif
}

static uint32_t add_checked(uint32_t a, uint32_t b)
{
    const uint32_t want = p4pc_ee_add_bits(a, b);
    const uint32_t got = p4pc_ee_add_hw_bits(a, b);

    if (got != want && p4pc_ee_add_report != NULL) {
        p4pc_ee_add_report(a, b);
    }
    return want;
}

float p4pc_ee_add(float a, float b)
{
    const uint32_t x = bits_of(a);
    const uint32_t y = bits_of(b);

#ifdef P4PC_EE_COUNT
    ec_add(x, y, p4pc_ee_add_bits(x, y));
#endif
    if (p4pc_ee_add_hw == 1) {
        return float_of(p4pc_ee_add_hw_bits(x, y));
    }
    return float_of(p4pc_ee_add_hw == 0 ? p4pc_ee_add_bits(x, y) : add_checked(x, y));
}

float p4pc_ee_sub(float a, float b)
{
    const uint32_t x = bits_of(a);
    const uint32_t y = bits_of(b) ^ 0x80000000u;

#ifdef P4PC_EE_COUNT
    ec_add(x, y, p4pc_ee_add_bits(x, y));
#endif
    if (p4pc_ee_add_hw == 1) {
        return float_of(p4pc_ee_add_hw_bits(x, y));
    }
    return float_of(p4pc_ee_add_hw == 0 ? p4pc_ee_add_bits(x, y) : add_checked(x, y));
}

/* The inlined adder of tools/ee_float_cc.py (mode addhw) and its table. The mask clears an operand's low bits before the hardware add. For d = the first operand's
 * exponent field minus the second's, p4pc_ee_addmask[d + 255] is the first operand's mask and p4pc_ee_addmask[511 + d + 255] the second's: all ones when the
 * operand's exponent is not two or more below the other's, and for an operand s = (other - own) - 1 >= 1 exponents below it the bits below bit s, the guard-bit
 * adder's truncation (the smaller operand is shifted right by the exponent difference with one guard bit kept, so its low (difference - 1) bits are dropped; the sum of
 * the other operand and the cleared one is representable, so the hardware truncation of it is the EE's); from s = 24 all of it, the sign included (the other operand
 * plus a zero of either sign is the other operand). tests/ee_libm_test.c compares the generated code with p4pc_ee_add_bits on hundreds of millions of operand pairs
 * and the table with this definition. */
#define P4_EE_MASK(s) (0xFFFFFFFFu << (s))
const uint32_t p4pc_ee_addmask[1022] __attribute__((visibility("hidden"))) = {
    /* the first operand: d = -255 .. 255 */
    [0 ... 230] = 0u,   /* s = 254 .. 24 */
    [231] = P4_EE_MASK(23), [232] = P4_EE_MASK(22), [233] = P4_EE_MASK(21), [234] = P4_EE_MASK(20), [235] = P4_EE_MASK(19), [236] = P4_EE_MASK(18),
    [237] = P4_EE_MASK(17), [238] = P4_EE_MASK(16), [239] = P4_EE_MASK(15), [240] = P4_EE_MASK(14), [241] = P4_EE_MASK(13), [242] = P4_EE_MASK(12),
    [243] = P4_EE_MASK(11), [244] = P4_EE_MASK(10), [245] = P4_EE_MASK(9), [246] = P4_EE_MASK(8), [247] = P4_EE_MASK(7), [248] = P4_EE_MASK(6),
    [249] = P4_EE_MASK(5), [250] = P4_EE_MASK(4), [251] = P4_EE_MASK(3), [252] = P4_EE_MASK(2), [253] = P4_EE_MASK(1),   /* s = 23 .. 1 */
    [254 ... 510] = 0xFFFFFFFFu,
    /* the second operand: the same table reversed */
    [511 ... 767] = 0xFFFFFFFFu,
    [768] = P4_EE_MASK(1), [769] = P4_EE_MASK(2), [770] = P4_EE_MASK(3), [771] = P4_EE_MASK(4), [772] = P4_EE_MASK(5), [773] = P4_EE_MASK(6),
    [774] = P4_EE_MASK(7), [775] = P4_EE_MASK(8), [776] = P4_EE_MASK(9), [777] = P4_EE_MASK(10), [778] = P4_EE_MASK(11), [779] = P4_EE_MASK(12),
    [780] = P4_EE_MASK(13), [781] = P4_EE_MASK(14), [782] = P4_EE_MASK(15), [783] = P4_EE_MASK(16), [784] = P4_EE_MASK(17), [785] = P4_EE_MASK(18),
    [786] = P4_EE_MASK(19), [787] = P4_EE_MASK(20), [788] = P4_EE_MASK(21), [789] = P4_EE_MASK(22), [790] = P4_EE_MASK(23),
    [791 ... 1021] = 0u,
};

/* The out-of-line half of the inlined adder: the pairs whose sum has exponent 255, which come from an exponent-255 operand (the EE reads it as +-FLT_MAX). The integer adder,
 * so it needs no float mode; the operands and the result are the floats' bits in integer registers (preserve_all on x86-64 and AArch64, so that the call sites keep every
 * register: the sequence they hold is the cold way of an inline one; 32-bit x86 reaches it through the thunk below). */
#if defined(__x86_64__) || defined(__aarch64__)
#define P4_EE_SLOW_CC __attribute__((noinline, preserve_all))
#else
#define P4_EE_SLOW_CC __attribute__((noinline))
#endif
P4_EE_SLOW_CC uint32_t p4pc_ee_add_slow_bits(uint32_t a, uint32_t b)
{
#ifdef P4PC_EE_COUNT
    ec_n[EC_ADD_SLOW]++;
#endif
    return p4pc_ee_add_bits(a, b);
}

#if defined(__i386__)
/* 32-bit x86 has no calling convention that keeps the float registers, and the sequence's cold call would make every site spill them. tools/ee_float_cc.py calls this thunk
 * from an inline asm that says it clobbers eax only (in: ecx, edx = the operands' bits; out: eax = the sum's bits): it saves xmm0-xmm7, ecx and edx, aligns the stack and
 * calls p4pc_ee_add_slow_bits (cdecl). */
#define P4_ASM_STR2(x) #x
#define P4_ASM_STR(x) P4_ASM_STR2(x)
#define P4_ASM_SYM(name) P4_ASM_STR(__USER_LABEL_PREFIX__) name
__asm__(".text\n"
        ".p2align 4\n"
        ".globl " P4_ASM_SYM("p4pc_ee_add_slow_thunk") "\n"
#ifdef __ELF__
        ".hidden " P4_ASM_SYM("p4pc_ee_add_slow_thunk") "\n"
        ".type " P4_ASM_SYM("p4pc_ee_add_slow_thunk") ",@function\n"
#endif
        P4_ASM_SYM("p4pc_ee_add_slow_thunk") ":\n"
        "    pushl %ebp\n"
        "    movl %esp, %ebp\n"
        "    pushl %ecx\n"
        "    pushl %edx\n"
        "    andl $-16, %esp\n"
        "    subl $144, %esp\n"
        "    movups %xmm0, 16(%esp)\n"
        "    movups %xmm1, 32(%esp)\n"
        "    movups %xmm2, 48(%esp)\n"
        "    movups %xmm3, 64(%esp)\n"
        "    movups %xmm4, 80(%esp)\n"
        "    movups %xmm5, 96(%esp)\n"
        "    movups %xmm6, 112(%esp)\n"
        "    movups %xmm7, 128(%esp)\n"
        "    movl %ecx, 0(%esp)\n"
        "    movl %edx, 4(%esp)\n"
        "    call " P4_ASM_SYM("p4pc_ee_add_slow_bits") "\n"
        "    movups 16(%esp), %xmm0\n"
        "    movups 32(%esp), %xmm1\n"
        "    movups 48(%esp), %xmm2\n"
        "    movups 64(%esp), %xmm3\n"
        "    movups 80(%esp), %xmm4\n"
        "    movups 96(%esp), %xmm5\n"
        "    movups 112(%esp), %xmm6\n"
        "    movups 128(%esp), %xmm7\n"
        "    leal -8(%ebp), %esp\n"
        "    popl %edx\n"
        "    popl %ecx\n"
        "    popl %ebp\n"
        "    ret\n"
#ifdef __ELF__
        ".size " P4_ASM_SYM("p4pc_ee_add_slow_thunk") ", .-" P4_ASM_SYM("p4pc_ee_add_slow_thunk") "\n"
#endif
);
#endif

/* P4_EE_FLOAT_OPS=...,addhwchk: every fast-path sum of the inlined adder is compared with the integer adder here before it is returned; a difference goes to the
 * report hook (src/crt.c: a trap naming the operands), without one it traps. A build to run a whole walk through, not a shipping mode. */
void p4pc_ee_add_verify(float a, float b, float r)
{
#ifdef P4PC_EE_COUNT
    /* a counting build with addhwchk: the mismatches are counted (and the first ones printed), not trapped on (tools/p3/perf/eecount.py) */
    ec_n[EC_ADD_CHECKED]++;
    if (bits_of(r) != p4pc_ee_add_bits(bits_of(a), bits_of(b))) {
        if (ec_n[EC_ADD_CHECK_BAD]++ < 8) {
            fprintf(stderr, "p4pc ee_count: addhw MISMATCH a=%08x b=%08x hw=%08x ee=%08x\n", (unsigned)bits_of(a), (unsigned)bits_of(b), (unsigned)bits_of(r),
                    (unsigned)p4pc_ee_add_bits(bits_of(a), bits_of(b)));
        }
    }
    return;
#endif
    if (bits_of(r) != p4pc_ee_add_bits(bits_of(a), bits_of(b))) {
        if (p4pc_ee_add_report != NULL) {
            p4pc_ee_add_report(bits_of(a), bits_of(b));
        }
        __builtin_trap();
    }
}

/* The divider, x87 hosts: operands with a normal exponent (1..254: no zero, denormal, Inf or NaN, which the EE reads as zero or +-FLT_MAX) divide in extended precision and
 * narrow once to float, nearest (the control word p4pc_fpu_ee_mode sets: 64-bit precision, nearest; a 53-bit one gives the same float, a double of 53 bits being enough for a
 * single rounding of a quotient of two floats), which is what p4pc_ee_div_bits does after its clamps; a result whose exponent is not 1..254 (zero or denormal: the EE flushes it
 * to a signed zero; Inf: the EE clamps it to +-FLT_MAX) and every other operand take p4pc_ee_div_bits. Where the quotient lies in the float range the narrowed value is the
 * clamped one bit for bit (tests/ee_div_test.c: tools/p3/tests, hundreds of millions of operand pairs against p4pc_ee_div_bits and the integer divider). */
#if (defined(__i386__) || defined(__x86_64__)) && !defined(P4PC_EE_COUNT)
float p4pc_ee_div(float a, float b)
{
    const uint32_t x = bits_of(a);
    const uint32_t y = bits_of(b);

    if ((((x >> 23) & 255u) - 1u) < 254u && (((y >> 23) & 255u) - 1u) < 254u) {
        long double q = (long double)a / (long double)b;
        float f;

        __asm__("" : "+t"(q));
        f = (float)q;
        if ((((bits_of(f) >> 23) & 255u) - 1u) < 254u) {
            return f;
        }
    }
    return float_of(p4pc_ee_div_bits(x, y));
}
#else
float p4pc_ee_div(float a, float b)
{
    const uint32_t r = p4pc_ee_div_bits(bits_of(a), bits_of(b));

#ifdef P4PC_EE_COUNT
    ec_div(bits_of(a), bits_of(b), r);
#endif
    return float_of(r);
}
#endif

/* A clip's time in frames (config/mirror_fixes_late.txt, mdlManager.c), with the EE's nearest division in a P4_EE_FLOAT=OFF build too: rounded toward
 * zero, the 44 frames of The Answer's field gun swing read 43.999996, and a swing that missed waited for its frame 44 for ever. */
float p4pc_anim_frames(float time, float frame_duration)
{
    return p4pc_ee_div(time, frame_duration);
}

float p4pc_ee_sqrt(float a)
{
    const uint32_t r = p4pc_ee_sqrt_bits(bits_of(a));

#ifdef P4PC_EE_COUNT
    ec_sqrt(bits_of(a), r);
#endif
    return float_of(r);
}

float p4pc_ee_rsqrt(float a, float b)
{
#ifdef P4PC_EE_COUNT
    ec_n[EC_RSQRT]++;
#endif
#if defined(__SIZEOF_INT128__) || defined(__i386__) || defined(__x86_64__)
    return float_of(p4pc_ee_rsqrt_bits(bits_of(a), bits_of(b)));
#else
    __builtin_trap();   /* no 128-bit integers and no x87 (a 32-bit ARM target): eefloat.h has no rsqrt for it yet */
#endif
}

/* ---- P4PC_FPTRAP: host float exceptions as a diagnostic (Linux x86-64) -------------------------------------------------------------------------------
 *
 * The EE has no NaN, no Inf and no float exceptions: its add/sub/mul/div/sqrt clamp (include/p4pc/eefloat.h). Code that reaches the host's SSE unit with an
 * operand pair that makes a host NaN, Inf or overflow is therefore either an EE-emulation helper doing it on purpose (this file, eefloat.h, ee_libm.c,
 * ee_dlibm.c, vu0.c: the host adder overflowing to +-FLT_MAX under round-toward-zero, a clamped divide) or a place where the port computes something the PS2
 * never would (a float-to-int conversion of an out-of-range value, a division by an uninitialised value, a host-only matrix). P4PC_FPTRAP=log|abort unmasks the
 * invalid-operation, divide-by-zero and overflow exceptions in MXCSR on the game thread (P4PC_FPTRAP_KINDS=invalid,div0,overflow selects among them); the
 * SIGFPE handler then names the instruction and its caller, lets the instruction complete with the exceptions masked (one single-step) and re-arms the trap, so
 * a run lists every site instead of stopping at the first. `abort` hands the first site in the port's own code to the crash handler instead (CI mode for a
 * program that has been cleaned up). tools/fptrap_report.py resolves the sites to functions and files and separates the EE-emulation helpers from the rest.
 *
 * A thread other than the game thread inherits the unmasked MXCSR from its creator; when a fault there is not in this executable (a GL driver, llvmpipe's
 * generated code, FFmpeg) that thread is switched back to masked exceptions for good: it is not the port's code. Sites in the executable are reported from any
 * thread. Everything is off unless P4PC_FPTRAP is set, and no other platform has the code. Output: `p4pc: fptrap: ... site=exe+0x.. caller=exe+0x..` lines on
 * stderr as sites first appear, every site again with its hit count in a summary at exit, and the same lines appended to $P4PC_FPTRAP_LOG when that names a
 * file. */
#if defined(P4_FPTRAP_AVAILABLE)
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <ucontext.h>
#include <unistd.h>

static uintptr_t fptrap_exe_lo, fptrap_exe_hi;   /* the executable's mapped range, from /proc/self/maps at init (the linker symbols for it have no placement in the port tables) */

/* the Linux x86-64 gregset slots (sys/ucontext.h names them REG_RIP and REG_EFL only under _GNU_SOURCE, which the forced include has already passed) */
#define FPTRAP_REG_RIP 16
#define FPTRAP_REG_EFL 17
#define FPTRAP_SITES 4096
#define FPTRAP_IE 0x01u
#define FPTRAP_ZE 0x04u
#define FPTRAP_OE 0x08u
#define FPTRAP_IM 0x0080u
#define FPTRAP_ZM 0x0200u
#define FPTRAP_OM 0x0400u
#define FPTRAP_ALL_MASKS 0x1F80u

typedef struct FpTrapSite {
    uintptr_t pc, caller;   /* offsets from the executable's start (absolute for a pc in a library), pc 0 = free slot */
    uint32_t kinds, hits;   /* FPTRAP_IE|ZE|OE seen; times seen */
    int game, foreign;      /* first seen on the game thread; the faulting pc is in a library (`caller` is the nearest frame in this executable) */
    int packed;             /* the faulting instruction is a packed SSE operation: an unused lane of a vectorised expression can raise it (see fptrap_packed) */
} FpTrapSite;

static FpTrapSite fptrap_sites[FPTRAP_SITES];
static volatile int fptrap_lock;
static int fptrap_mode;                /* 0 off, 1 log, 2 abort */
static unsigned fptrap_unmask;         /* the MXCSR mask bits kept clear (exception unmasked) */
static pthread_t fptrap_game;
static int fptrap_logfd = -1;
static char fptrap_prog[64] = "?";   /* basename of /proc/self/exe: offsets only mean something against that binary */
static unsigned fptrap_foreign_threads, fptrap_total_hits, fptrap_foreign_hits;
static struct sigaction fptrap_old_fpe, fptrap_old_trap;
static __thread int fptrap_stepping;
static __thread unsigned fptrap_saved_csr;

static int fptrap_in_exe(uintptr_t pc) { return pc >= fptrap_exe_lo && pc < fptrap_exe_hi; }

static void fptrap_emit(const char *line, size_t n)
{
    ssize_t ignored = write(STDERR_FILENO, line, n);

    (void)ignored;
    if (fptrap_logfd >= 0) {
        ignored = write(fptrap_logfd, line, n);
    }
}

/* /proc/self/maps into a static buffer, with raw system calls: the module lookup below runs in a signal handler. */
static size_t fptrap_read_maps(char *maps, size_t cap)
{
    size_t len = 0;
    ssize_t got;
    const int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC); /* path-audit-ok: Linux-only diagnostic, a fixed /proc path */

    if (fd < 0) {
        return 0;
    }
    while (len < cap - 1 && (got = read(fd, maps + len, cap - 1 - len)) > 0) {
        len += (size_t)got;
    }
    close(fd);
    maps[len] = 0;
    return len;
}

/* The executable's range: every mapping of the file /proc/self/exe names; the end is that of its last executable one. */
static void fptrap_find_exe(void)
{
    static char maps[1 << 16];
    char path[256];
    const ssize_t n = readlink("/proc/self/exe", path, sizeof path - 1);
    size_t len;
    char *line, *end;

    if (n <= 0) {
        return;
    }
    path[n] = 0;
    len = fptrap_read_maps(maps, sizeof maps);
    for (line = maps; line < maps + len; line = end + 1) {
        unsigned long lo, hi;
        char perms[8];
        int at = 0;

        end = strchr(line, '\n');
        if (end == NULL) {
            end = maps + len;
        }
        *end = 0;
        if (sscanf(line, "%lx-%lx %7s %*s %*s %*s %n", &lo, &hi, perms, &at) >= 3 && at > 0 && strcmp(line + at, path) == 0) {
            if (fptrap_exe_lo == 0 || lo < fptrap_exe_lo) {
                fptrap_exe_lo = lo;
            }
            if (perms[2] == 'x' && hi > fptrap_exe_hi) {
                fptrap_exe_hi = hi;
            }
        }
    }
}

/* The module of an address outside the executable, from /proc/self/maps. */
static void fptrap_module(uintptr_t pc, char *name, size_t cap)
{
    static char maps[1 << 16];
    const size_t len = fptrap_read_maps(maps, sizeof maps);
    char *line, *end;

    name[0] = 0;
    for (line = maps; line < maps + len; line = end + 1) {
        unsigned long lo, hi;

        end = strchr(line, '\n');
        if (end == NULL) {
            end = maps + len;
        }
        *end = 0;
        if (sscanf(line, "%lx-%lx", &lo, &hi) == 2 && pc >= lo && pc < hi) {
            char *slash = strchr(line, '/');

            if (slash == NULL) {
                slash = strchr(line, '[');
            }
            if (slash != NULL) {
                const char *base = strrchr(slash, '/');

                snprintf(name, cap, "%s+0x%lx", base != NULL ? base + 1 : slash, (unsigned long)(pc - lo));
            } else {
                snprintf(name, cap, "anon+0x%lx", (unsigned long)(pc - lo));
            }
            return;
        }
    }
}

static void fptrap_describe(char *out, size_t n, uintptr_t pc)
{
    if (fptrap_in_exe(pc)) {
        snprintf(out, n, "exe+0x%lx", (unsigned long)(pc - fptrap_exe_lo));
    } else {
        char module[96];

        fptrap_module(pc, module, sizeof module);
        snprintf(out, n, "%s", module[0] ? module : "unknown");
    }
}

static void fptrap_row(char *line, size_t cap, const FpTrapSite *s, const char *label)
{
    char site[128], caller[128];

    fptrap_describe(site, sizeof site, s->foreign ? s->pc : s->pc + fptrap_exe_lo);
    if (s->caller != 0) {
        fptrap_describe(caller, sizeof caller, s->caller + fptrap_exe_lo);
    } else {
        snprintf(caller, sizeof caller, "none");
    }
    {
        char kinds[40];

        snprintf(kinds, sizeof kinds, "%s%s%s%s%s", (s->kinds & FPTRAP_IE) ? "invalid" : "", (s->kinds & FPTRAP_IE) && (s->kinds & (FPTRAP_ZE | FPTRAP_OE)) ? "+" : "",
                 (s->kinds & FPTRAP_ZE) ? "div0" : "", (s->kinds & FPTRAP_ZE) && (s->kinds & FPTRAP_OE) ? "+" : "", (s->kinds & FPTRAP_OE) ? "overflow" : "");
        snprintf(line, cap, "p4pc: fptrap: %s site=%s caller=%s kinds=%s thread=%s%s hits=%u prog=%s packed=%d\n", label, site, caller, kinds, s->game ? "game" : "other",
                 s->foreign ? " lib" : "", s->hits, fptrap_prog, s->packed);
    }
}

/* Is the instruction at p a packed SSE arithmetic operation (no F3/F2 scalar prefix)? A compiler that vectorises `a / b` with two real lanes and two lanes it filled with
 * zeros or leftovers makes the unit raise invalid or divide-by-zero for a lane the program never computes with: the scalar sites are what the port computes, a packed
 * site needs a look at the lanes. Legacy-encoded SSE only (the build has no AVX baseline): prefixes, REX, 0F, opcode. */
static int fptrap_packed(const unsigned char *p)
{
    int i, scalar = 0;

    for (i = 0; i < 6; i++) {
        const unsigned char b = p[i];

        if (b == 0xF3 || b == 0xF2) {
            scalar = 1;
        } else if (b == 0x66 || (b >= 0x40 && b <= 0x4F)) {
            continue;
        } else if (b == 0x0F) {
            const unsigned char op = p[i + 1];

            return !scalar && (op == 0x51 || (op >= 0x58 && op <= 0x5F) || op == 0xC2);
        } else {
            return 0;
        }
    }
    return 0;
}

static FpTrapSite *fptrap_find(uintptr_t pc, uintptr_t caller, int *fresh)
{
    const uintptr_t h = (pc * 0x9E3779B97F4A7C15ull) ^ (caller * 0xC2B2AE3D27D4EB4Full);
    unsigned i;

    for (i = 0; i < FPTRAP_SITES; i++) {
        FpTrapSite *s = &fptrap_sites[(h + i) % FPTRAP_SITES];

        if (s->pc == pc && s->caller == caller && s->pc != 0) {
            *fresh = 0;
            return s;
        }
        if (s->pc == 0) {
            s->pc = pc;
            s->caller = caller;
            *fresh = 1;
            return s;
        }
    }
    *fresh = 0;
    return NULL;
}

static void fptrap_chain(struct sigaction *old, int sig, siginfo_t *info, void *ctx)
{
    if (old->sa_flags & SA_SIGINFO) {
        old->sa_sigaction(sig, info, ctx);
    } else if (old->sa_handler == SIG_DFL || old->sa_handler == SIG_IGN) {
        signal(sig, SIG_DFL);
        raise(sig);
    } else {
        old->sa_handler(sig);
    }
}

static void fptrap_on_fpe(int sig, siginfo_t *info, void *ctx)
{
    ucontext_t *uc = ctx;
    const uintptr_t pc = (uintptr_t)uc->uc_mcontext.gregs[FPTRAP_REG_RIP];
    struct _libc_fpstate *fp = uc->uc_mcontext.fpregs;
    const int game = pthread_equal(pthread_self(), fptrap_game);
    unsigned kinds = 0;

    if (info->si_code != FPE_FLTDIV && info->si_code != FPE_FLTOVF && info->si_code != FPE_FLTINV) {
        fptrap_chain(&fptrap_old_fpe, sig, info, ctx);   /* an integer divide, an underflow or inexact trap: not ours */
        return;
    }
    kinds = info->si_code == FPE_FLTINV ? FPTRAP_IE : info->si_code == FPE_FLTDIV ? FPTRAP_ZE : FPTRAP_OE;
    if (fp != NULL) {
        kinds |= fp->mxcsr & (FPTRAP_IE | FPTRAP_ZE | FPTRAP_OE);
    }
    if (!fptrap_in_exe(pc) && !game) {
        /* a driver or library on another thread: not the port's code. Mask that thread for good. */
        if (fp != NULL) {
            fp->mxcsr = (fp->mxcsr | FPTRAP_ALL_MASKS) & ~0x3Fu;
        }
        __atomic_add_fetch(&fptrap_foreign_threads, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&fptrap_foreign_hits, 1, __ATOMIC_RELAXED);
        return;
    }
    {
        void *frames[12];
        const int count = backtrace(frames, 12);
        const int foreign = !fptrap_in_exe(pc);
        uintptr_t site_pc = foreign ? pc : pc - fptrap_exe_lo, caller = 0;
        int i, fresh = 0;
        FpTrapSite *s;
        char line[512];

        /* backtrace() starts in the handler: find the interrupted frame (the first frame at the faulting pc, or for a library the first one in the executable) */
        for (i = 0; i < count; i++) {
            const uintptr_t f = (uintptr_t)frames[i];

            if (foreign ? fptrap_in_exe(f) : (f >= pc && f - pc < 16)) {
                const int next = foreign ? i : i + 1;

                if (next < count && fptrap_in_exe((uintptr_t)frames[next])) {
                    caller = (uintptr_t)frames[next] - fptrap_exe_lo;
                }
                break;
            }
        }
        while (__atomic_exchange_n(&fptrap_lock, 1, __ATOMIC_ACQUIRE)) {
        }
        s = fptrap_find(site_pc, caller, &fresh);
        if (s != NULL) {
            if (fresh) {
                s->game = game;
                s->foreign = foreign;
                s->packed = !foreign && fptrap_packed((const unsigned char *)pc);
            }
            s->kinds |= kinds;
            s->hits++;
            if (fresh) {
                fptrap_row(line, sizeof line, s, "new");
            }
        }
        fptrap_total_hits++;
        __atomic_store_n(&fptrap_lock, 0, __ATOMIC_RELEASE);
        if (s != NULL && fresh) {
            fptrap_emit(line, strlen(line));
            if (fptrap_mode == 2 && !foreign) {
                fptrap_chain(&fptrap_old_fpe, sig, info, ctx);
                return;
            }
        }
    }
    /* let this one instruction complete with the exceptions masked, then trap again */
    if (fp != NULL) {
        fptrap_saved_csr = fp->mxcsr & ~0x3Fu;
        fp->mxcsr = (fp->mxcsr | FPTRAP_ALL_MASKS) & ~0x3Fu;
        uc->uc_mcontext.gregs[FPTRAP_REG_EFL] |= 0x100;
        fptrap_stepping = 1;
    }
}

static void fptrap_on_trap(int sig, siginfo_t *info, void *ctx)
{
    ucontext_t *uc = ctx;

    if (!fptrap_stepping) {
        fptrap_chain(&fptrap_old_trap, sig, info, ctx);
        return;
    }
    fptrap_stepping = 0;
    uc->uc_mcontext.gregs[FPTRAP_REG_EFL] &= ~0x100ll;
    if (uc->uc_mcontext.fpregs != NULL) {
        uc->uc_mcontext.fpregs->mxcsr = fptrap_saved_csr;
    }
}

static void fptrap_summary(void)
{
    unsigned i, sites = 0;
    char line[512];

    for (i = 0; i < FPTRAP_SITES; i++) {
        const FpTrapSite *s = &fptrap_sites[i];

        if (s->pc != 0) {
            sites++;
            fptrap_row(line, sizeof line, s, "site");
            fptrap_emit(line, strlen(line));
        }
    }
    snprintf(line, sizeof line, "p4pc: fptrap: summary sites=%u hits=%u foreign_hits=%u foreign_threads=%u\n", sites, fptrap_total_hits, fptrap_foreign_hits,
             fptrap_foreign_threads);
    fptrap_emit(line, strlen(line));
}

/* Arm the calling thread: clear the mask bits of the exceptions to trap on. */
static void fptrap_arm(void) { _mm_setcsr(_mm_getcsr() & ~fptrap_unmask); }

static void fptrap_init(void)
{
    const char *mode = getenv("P4PC_FPTRAP"), *kinds = getenv("P4PC_FPTRAP_KINDS"), *log = getenv("P4PC_FPTRAP_LOG");
    struct sigaction action;
    void *frame;

    if (mode == NULL || mode[0] == 0 || strcmp(mode, "0") == 0 || fptrap_mode != 0) {
        return;
    }
    fptrap_mode = strcmp(mode, "abort") == 0 ? 2 : 1;
    if (kinds == NULL || kinds[0] == 0) {
        fptrap_unmask = FPTRAP_IM | FPTRAP_ZM | FPTRAP_OM;
    } else {
        fptrap_unmask = (strstr(kinds, "invalid") ? FPTRAP_IM : 0u) | (strstr(kinds, "div0") ? FPTRAP_ZM : 0u) | (strstr(kinds, "overflow") ? FPTRAP_OM : 0u);
    }
    fptrap_game = pthread_self();
    fptrap_find_exe();
    if (fptrap_exe_hi == 0) {
        fprintf(stderr, "p4pc: fptrap: cannot find the executable in /proc/self/maps, trap off\n");
        fptrap_mode = 0;
        return;
    }
    {
        char path[256];
        const ssize_t n = readlink("/proc/self/exe", path, sizeof path - 1);

        if (n > 0) {
            const char *base;

            path[n] = 0;
            base = strrchr(path, '/');
            snprintf(fptrap_prog, sizeof fptrap_prog, "%s", base != NULL ? base + 1 : path);
        }
    }
    if (log != NULL && log[0] != 0) {
        fptrap_logfd = open(log, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644); /* path-audit-ok: Linux-only diagnostic, a developer-chosen log file */
    }
    backtrace(&frame, 1);   /* load the unwinder now, while allocating is still safe */
    memset(&action, 0, sizeof action);
    action.sa_sigaction = fptrap_on_fpe;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    sigaction(SIGFPE, &action, &fptrap_old_fpe);
    action.sa_sigaction = fptrap_on_trap;
    sigaction(SIGTRAP, &action, &fptrap_old_trap);
    atexit(fptrap_summary);
    fptrap_arm();
    fprintf(stderr, "p4pc: fptrap: %s, trapping %s%s%s(MXCSR %08x)\n", fptrap_mode == 2 ? "abort at the first site" : "logging sites",
            (fptrap_unmask & FPTRAP_IM) ? "invalid " : "", (fptrap_unmask & FPTRAP_ZM) ? "div0 " : "", (fptrap_unmask & FPTRAP_OM) ? "overflow " : "", _mm_getcsr());
}

/* The number of distinct sites recorded so far (tests/fptrap_test.py). */
unsigned p4pc_fptrap_sites(void)
{
    unsigned i, n = 0;

    for (i = 0; i < FPTRAP_SITES; i++) {
        n += fptrap_sites[i].pc != 0;
    }
    return n;
}
#endif
