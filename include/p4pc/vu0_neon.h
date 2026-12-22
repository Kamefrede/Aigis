/* The packed VU0 helpers of src/vu0.c, inline, for the Vita's mirrored units (clang, NEON, native floats): include/p4pc/vu0.h redirects
 * the helpers' names here. The game passes constant registers, lanes and masks, so a call is a load, the operation, the clamp and a
 * store, where the out-of-line helper decoded its arguments every time: about 57 instructions a call, 2 M a flip in a spell's crowded
 * frames (Nyx's fight, flips 2948 and 4009).
 *
 * The operations are the out-of-line helpers' own, with NEON's rounding to nearest in place of the game thread's rounding toward zero:
 * a result can differ in its last bit, as the matrix code of config/rwclean/port/rwc_vu0.c already does. */
#ifndef P4PC_VU0_NEON_H
#define P4PC_VU0_NEON_H

#define P4VN_INLINE static inline __attribute__((always_inline))

typedef float p4vn_f __attribute__((vector_size(16)));
typedef int32_t p4vn_i __attribute__((vector_size(16)));
typedef signed char p4vn_b __attribute__((vector_size(16)));
typedef float p4vn_mf __attribute__((vector_size(16), aligned(4), __may_alias__));
typedef int32_t p4vn_mi __attribute__((vector_size(16), aligned(4), __may_alias__));

#define P4VN_F32X4 41 /* clang's element code of a float32x4_t, for the builtins under arm_neon.h, which is too big for every unit */

P4VN_INLINE p4vn_f p4vn_load(int reg)
{
    return *(const p4vn_mf *)(reg == P4_VU_ACC ? p4pc_vu0.acc.f : p4pc_vu0.vf[reg].f);
}

P4VN_INLINE p4vn_f p4vn_splat(float s)
{
    return (p4vn_f){s, s, s, s};
}

P4VN_INLINE p4vn_f p4vn_operand(int t, int bc)
{
    return bc < 0 ? p4vn_load(t) : p4vn_splat(p4pc_vu0.vf[t].f[bc]);
}

P4VN_INLINE void p4vn_store(int dst, unsigned mask, p4vn_i v)
{
    int32_t *reg = dst == P4_VU_ACC ? p4pc_vu0.acc.i : p4pc_vu0.vf[dst].i;

    if (dst == 0) {
        return;
    }
    if (mask != P4_VU_XYZW) {
        const p4vn_i lanes = {mask & P4_VU_X ? -1 : 0, mask & P4_VU_Y ? -1 : 0, mask & P4_VU_Z ? -1 : 0, mask & P4_VU_W ? -1 : 0};

        v = (v & lanes) | (*(const p4vn_mi *)reg & ~lanes);
    }
    *(p4vn_mi *)reg = v;
}

/* NaN becomes 0 and an overflow the largest float; NEON has flushed denormals already */
P4VN_INLINE void p4vn_store_result(int dst, unsigned mask, p4vn_f v)
{
    const p4vn_f largest = p4vn_splat(3.4028234663852886e38f);
    const p4vn_f number = (p4vn_f)((p4vn_i)v & (((p4vn_i)v & 0x7FFFFFFF) <= 0x7F800000));
    const p4vn_f below = (p4vn_f)__builtin_neon_vminq_v((p4vn_b)number, (p4vn_b)largest, P4VN_F32X4);

    p4vn_store(dst, mask, (p4vn_i)__builtin_neon_vmaxq_v((p4vn_b)below, (p4vn_b)-largest, P4VN_F32X4));
}

P4VN_INLINE void p4_vu0_mul_n(int dst, unsigned mask, int s, int t, int bc)
{
    p4vn_store_result(dst, mask, p4vn_load(s) * p4vn_operand(t, bc));
}

P4VN_INLINE void p4_vu0_add_n(int dst, unsigned mask, int s, int t, int bc)
{
    p4vn_store_result(dst, mask, p4vn_load(s) + p4vn_operand(t, bc));
}

P4VN_INLINE void p4_vu0_sub_n(int dst, unsigned mask, int s, int t, int bc)
{
    p4vn_store_result(dst, mask, p4vn_load(s) - p4vn_operand(t, bc));
}

P4VN_INLINE void p4_vu0_madd_n(int dst, unsigned mask, int s, int t, int bc)
{
    const p4vn_f product = p4vn_load(s) * p4vn_operand(t, bc);

    p4vn_store_result(dst, mask, p4vn_load(P4_VU_ACC) + product);
}

P4VN_INLINE void p4_vu0_msub_n(int dst, unsigned mask, int s, int t, int bc)
{
    const p4vn_f product = p4vn_load(s) * p4vn_operand(t, bc);

    p4vn_store_result(dst, mask, p4vn_load(P4_VU_ACC) - product);
}

P4VN_INLINE void p4_vu0_mulq_n(int dst, unsigned mask, int s)
{
    p4vn_store_result(dst, mask, p4vn_load(s) * p4vn_splat(p4pc_vu0.q));
}

P4VN_INLINE void p4_vu0_itof_n(int dst, unsigned mask, int s)
{
    p4vn_store(dst, mask, (p4vn_i)__builtin_convertvector((p4vn_i)p4vn_load(s), p4vn_f));
}

/* vcvt saturates and gives 0 for NaN; a plain C conversion leaves both undefined */
P4VN_INLINE void p4_vu0_ftoi_n(int dst, unsigned mask, int s)
{
    p4vn_store(dst, mask, (p4vn_i)__builtin_neon_vcvtq_s32_v((p4vn_b)p4vn_load(s), 34));
}

/* a move is no operation of NEON's: denormals and NaN are cleared on the bits */
P4VN_INLINE void p4_vu0_move_n(int dst, unsigned mask, int s)
{
    const p4vn_i v = (p4vn_i)p4vn_load(s);
    const p4vn_i magnitude = v & 0x7FFFFFFF;
    const p4vn_i infinite = magnitude == 0x7F800000;
    const p4vn_i cleared = (magnitude > 0x7F800000) | ((magnitude > 0) & (magnitude < 0x00800000));

    p4vn_store(dst, mask, (v & ~cleared) + infinite); /* one below an infinity's bits is the largest float */
}

P4VN_INLINE p4vn_f p4vn_outer(int s, int t)
{
    const p4vn_f a = p4vn_load(s), b = p4vn_load(t);

    return __builtin_shufflevector(a, a, 1, 2, 0, 3) * __builtin_shufflevector(b, b, 2, 0, 1, 3);
}

P4VN_INLINE void p4_vu0_opmula_n(int s, int t)
{
    p4vn_store_result(P4_VU_ACC, P4_VU_XYZ, p4vn_outer(s, t));
}

P4VN_INLINE void p4_vu0_opmsub_n(int dst, int s, int t)
{
    p4vn_store_result(dst, P4_VU_XYZ, p4vn_load(P4_VU_ACC) - p4vn_outer(s, t));
}

#endif
