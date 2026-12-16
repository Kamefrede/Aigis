/* Helpers of the code tools/p3/mips2c_ee.py generates (overrides/<addr>.c): a literal R5900 translation of retail game and vendor functions.
 *
 * The generated function keeps the EE's registers as locals (`R[32]` 64-bit general registers, `RH[32]` their upper halves for lq/sq, `F[32]` floats, ACC, FCC, HI, LO).
 * A register that holds an address holds a *guest* address, as on the PS2; every load and store goes through P4_G2H (identity on i386, the guest base on 64-bit
 * hosts), the stack frame is a local array whose guest address is P4_H2G(frame), and a call hands the callee host pointers (P4_G2H) and takes host pointers back
 * (P4_H2G). Float operations are plain C operations: the decomp mirror's launcher (tools/ee_float_cc.py) and the EE float mode give them the EE's rounding. */
#ifndef P4PC_EE_GAME_H
#define P4PC_EE_GAME_H

#include <stdint.h>

#include "p4pc/guest.h"
#include "p4pc/game_profile.h"

#define EE_GP P4_GAME_GP

/* 32-bit results are sign-extended into the 64-bit register, as the hardware does. */
#define EE_S32(x) ((uint64_t)(int64_t)(int32_t)(x))
#define EE_ADDR(base, off) ((uint32_t)((base) + (int64_t)(off)))

#define EE_LB(a) ((uint64_t)(int64_t)*(volatile int8_t *)P4_G2H(a))
#define EE_LBU(a) ((uint64_t) * (volatile uint8_t *)P4_G2H(a))
#define EE_LH(a) ((uint64_t)(int64_t)*(volatile int16_t *)P4_G2H(a))
#define EE_LHU(a) ((uint64_t) * (volatile uint16_t *)P4_G2H(a))
#define EE_LW(a) ((uint64_t)(int64_t)*(volatile int32_t *)P4_G2H(a))
#define EE_LWU(a) ((uint64_t) * (volatile uint32_t *)P4_G2H(a))
#define EE_LD(a) (*(volatile uint64_t *)P4_G2H(a))
#define EE_SB(a, v) (*(volatile uint8_t *)P4_G2H(a) = (uint8_t)(v))
#define EE_SH(a, v) (*(volatile uint16_t *)P4_G2H(a) = (uint16_t)(v))
#define EE_SW(a, v) (*(volatile uint32_t *)P4_G2H(a) = (uint32_t)(v))
#define EE_SD(a, v) (*(volatile uint64_t *)P4_G2H(a) = (uint64_t)(v))
#define EE_LF(a) (*(volatile float *)P4_G2H(a))
#define EE_SF(a, v) (*(volatile float *)P4_G2H(a) = (v))

/* The unaligned doubleword pairs (R5900, little endian): LDR loads the bytes from the address to the end of its aligned doubleword into the low bytes of the register,
 * LDL the bytes from the start of the doubleword to the address into the high bytes; SDR and SDL store the same bytes. The rest of the register is kept. */
static inline uint64_t ee_ldr(uint64_t old, uint32_t a)
{
    uint32_t i;
    uint32_t n = 8u - (a & 7u);

    for (i = 0; i < n; i++)
        old = (old & ~(0xFFull << (8 * i))) | ((uint64_t)*(volatile uint8_t *)P4_G2H(a + i) << (8 * i));
    return old;
}

static inline uint64_t ee_ldl(uint64_t old, uint32_t a)
{
    uint32_t j;
    uint32_t k = a & 7u;

    for (j = 0; j <= k; j++)
        old = (old & ~(0xFFull << (8 * (7 - j)))) | ((uint64_t)*(volatile uint8_t *)P4_G2H(a - j) << (8 * (7 - j)));
    return old;
}

static inline void ee_sdr(uint64_t v, uint32_t a)
{
    uint32_t i;
    uint32_t n = 8u - (a & 7u);

    for (i = 0; i < n; i++)
        *(volatile uint8_t *)P4_G2H(a + i) = (uint8_t)(v >> (8 * i));
}

static inline void ee_sdl(uint64_t v, uint32_t a)
{
    uint32_t j;
    uint32_t k = a & 7u;

    for (j = 0; j <= k; j++)
        *(volatile uint8_t *)P4_G2H(a - j) = (uint8_t)(v >> (8 * (7 - j)));
}

static inline uint32_t ee_bits(float f)
{
    uint32_t u;

    __builtin_memcpy(&u, &f, sizeof u);
    return u;
}

static inline float ee_float(uint32_t u)
{
    float f;

    __builtin_memcpy(&f, &u, sizeof f);
    return f;
}

/* trunc.w.s / cvt.w.s: toward zero, saturating (x86 gives 0x80000000 for every out-of-range value). */
static inline int32_t ee_cvt_w(float v)
{
    if (v >= 2147483648.0f)
        return 0x7FFFFFFF;
    if (v <= -2147483648.0f)
        return (int32_t)0x80000000u;
    return (int32_t)v;
}

static inline float ee_fabs(float v)
{
    return ee_float(ee_bits(v) & 0x7fffffffu);
}

/* A retail tail-call thunk (`addiu sp,-16; sd ra; ld ra; j target; addiu sp,16`) forwards every argument untouched. On the Linux i386 host it is a naked `jmp`:
 * a K&R call `target()` to a function the same translation unit defines is specialised by the compiler with the arguments it sees (none, so zero), and the callee
 * got (0, 0) from `func_0054d1a8(handle, value)`. Elsewhere it is the K&R tail call, and so in every 64-bit-model build (the fixed-base i386 one too): the rewriter
 * finds the thunk by that call, gives it its target's ABI row and makes the jump itself (tools/port64/gptr_rewrite.py tail_thunk_target). */
#if defined(__i386__) && defined(__linux__) && !defined(P4_GUEST64)
#define P3_NAKED __attribute__((naked))
#define P3_TAIL_JMP(sym, call) __asm__ volatile ("jmp " #sym)
#else
#define P3_NAKED
#define P3_TAIL_JMP(sym, call) return call()
#endif

#endif /* P4PC_EE_GAME_H */
