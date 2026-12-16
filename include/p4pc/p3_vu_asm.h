/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* The helpers that tools/p3/asm_vu.py's translations of the decomp's inline R5900 asm statements call (VU0 macro mode and MMI on
 * 128-bit general registers). A statement's scratch registers ($2, $3 ...) are P4Mmi128 locals; the VU0 register file is include/p4pc/vu0.h's
 * p4pc_vu0. The memory operands are host pointers: on the i386 host the guest address space is the host's. */
#ifndef P4PC_P3_VU_ASM_H
#define P4PC_P3_VU_ASM_H

#include <stdint.h>
#include <stddef.h>

/* lw: a 32-bit word into the low half of the register, sign-extended to 64 bits (the upper doubleword is left alone). */
static inline void p3a_lw(P4Mmi128 *g, const void *a)
{
    int32_t v;

    __builtin_memcpy(&v, a, 4);
    g->w[0] = (uint32_t)v;
    g->w[1] = v < 0 ? 0xFFFFFFFFu : 0u;
}

static inline void p3a_sw(const P4Mmi128 *g, void *a)
{
    __builtin_memcpy(a, &g->w[0], 4);
}

static inline void p3a_lq(P4Mmi128 *g, const void *a)
{
    __builtin_memcpy(g, a, 16);
}

static inline void p3a_sq(const P4Mmi128 *g, void *a)
{
    __builtin_memcpy(a, g, 16);
}

static inline void p3a_li(P4Mmi128 *g, uint32_t v)
{
    g->w[0] = v;
    g->w[1] = (int32_t)v < 0 ? 0xFFFFFFFFu : 0u;
}

static inline void p3a_addiu(P4Mmi128 *d, const P4Mmi128 *s, int32_t imm)
{
    p3a_li(d, s->w[0] + (uint32_t)imm);
}

/* mfc1 / mtc1: the float is held as the low word of a register local, so both are word moves. */
static inline void p3a_mov32(P4Mmi128 *d, const P4Mmi128 *s)
{
    d->w[0] = s->w[0];
    d->w[1] = (int32_t)s->w[0] < 0 ? 0xFFFFFFFFu : 0u;
}

/* cfc2 rt, $viN: the control register's word (vi22 holds Q's bits). */
static inline void p3a_cfc2(P4Mmi128 *g, int vi)
{
    p3a_li(g, (uint32_t)p4_vu0_cfc2(vi));
}

static inline P4Mmi128 p3a_ppach(P4Mmi128 s, P4Mmi128 t) { return p4_mmi_ppach(s, t); }
static inline P4Mmi128 p3a_ppacb(P4Mmi128 s, P4Mmi128 t) { return p4_mmi_ppacb(s, t); }
static inline P4Mmi128 p3a_pextlb(P4Mmi128 s, P4Mmi128 t) { return p4_mmi_pextlb(s, t); }
static inline P4Mmi128 p3a_pextlh(P4Mmi128 s, P4Mmi128 t) { return p4_mmi_pextlh(s, t); }
static inline P4Mmi128 p3a_pextuw(P4Mmi128 s, P4Mmi128 t) { return p4_mmi_pextuw(s, t); }

/* pcpyld rd, rs, rt: rd[63:0] = rt[63:0], rd[127:64] = rs[63:0]. */
static inline P4Mmi128 p3a_pcpyld(P4Mmi128 s, P4Mmi128 t)
{
    P4Mmi128 r;

    r.w[0] = t.w[0];
    r.w[1] = t.w[1];
    r.w[2] = s.w[0];
    r.w[3] = s.w[1];
    return r;
}

/* pexew rd, rt: words 0 and 2 exchanged. */
static inline P4Mmi128 p3a_pexew(P4Mmi128 t)
{
    P4Mmi128 r;

    r.w[0] = t.w[2];
    r.w[1] = t.w[1];
    r.w[2] = t.w[0];
    r.w[3] = t.w[3];
    return r;
}

/* prot3w rd, rt: rd = { rt.w1, rt.w2, rt.w0, rt.w3 } (the y lane lands in word 0). */
static inline P4Mmi128 p3a_prot3w(P4Mmi128 t)
{
    P4Mmi128 r;

    r.w[0] = t.w[1];
    r.w[1] = t.w[2];
    r.w[2] = t.w[0];
    r.w[3] = t.w[3];
    return r;
}

/* An "r"/"f" operand's value into the low word of its register local (n = sizeof the C object), and a written register back into the C object. */
static inline void p3a_set_bits(P4Mmi128 *g, const void *p, size_t n)
{
    uint32_t v = 0;

    if (n >= 4) {
        __builtin_memcpy(&v, p, 4);
    } else if (n == 2) {
        uint16_t h;
        __builtin_memcpy(&h, p, 2);
        v = h;
    } else if (n == 1) {
        v = *(const uint8_t *)p;
    }
    p3a_li(g, v);
}

static inline void p3a_get_bits(void *p, size_t n, const P4Mmi128 *g)
{
    if (n >= 8) {
        uint64_t v = ((uint64_t)g->w[1] << 32) | g->w[0];
        __builtin_memcpy(p, &v, 8);
    } else if (n == 4) {
        __builtin_memcpy(p, &g->w[0], 4);
    } else if (n == 2) {
        uint16_t h = (uint16_t)g->w[0];
        __builtin_memcpy(p, &h, 2);
    } else if (n == 1) {
        *(uint8_t *)p = (uint8_t)g->w[0];
    }
}

/* An "r" operand that is a C pointer (is_ptr: __builtin_classify_type of it is 5): its register holds the guest address, as the EE's did, and a written one is read
 * back as one. The bits of a host pointer are that address only in the identity model (and in the low half of a 64-bit host's pointer when the block happens to sit
 * at a multiple of 4 GB); the fixed-base build's are not. Any other operand is its bits. */
static inline void p3a_set_operand(P4Mmi128 *g, const void *p, size_t n, int is_ptr)
{
    const void *q;

    if (!is_ptr) {
        p3a_set_bits(g, p, n);
        return;
    }
    __builtin_memcpy(&q, p, sizeof q);
    p3a_li(g, P4_H2G(q));
}

static inline void p3a_get_operand(void *p, size_t n, const P4Mmi128 *g, int is_ptr)
{
    void *q;

    if (!is_ptr) {
        p3a_get_bits(p, n, g);
        return;
    }
    q = P4_G2H(g->w[0]);
    __builtin_memcpy(p, &q, sizeof q);
}

#endif /* P4PC_P3_VU_ASM_H */
