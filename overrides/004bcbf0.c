/* Carried from Izanagi overrides/003db550.c (func_003db550): P3 004bcbf0 is its identical twin (norm-exact); retargeted by
 * tools/p3/carry_overrides.py. */
/* func_004bcbf0 (212 bytes): queues a render job for an object. arg0 is the object (flags at +8), arg1
 * the parameter block (floats +0x68 and +0x6C). Does nothing when bit 24 of the flags is set or neither
 * bit 2 nor bit 7 is.
 *
 * func_004ca5b0() returns a handle for func_004ca560(&dims, handle), which fills two ints (width and
 * height). The job record is { 0, arg0, ..., float scale } with scale = (float)(width * height) / ((2 * arg1[0x68]) *
 * (2 * arg1[0x6C])) at +0x14. When func_004d11f0() returns non-zero, func_004d0dc0(func_004d11f0(), func_004bcb30,
 * &record) runs. */

extern void p4c_003e8970_003db550(s32 *d, u32 h) __asm__("func_004ca560");
extern u32 p4c_003e89c0_003db550(void) __asm__("func_004ca5b0");
extern void p4c_003ef260_003db550(u32 a, void *cb, void *arg) __asm__("func_004d0dc0");
extern u32 p4c_003ef6d0_003db550(void) __asm__("func_004d11f0");

typedef struct P4Job_003db550 {
    u32 zero;
    u8 *obj;
    u32 pad[3];
    f32 scale;
    u32 callback;   /* +0x18: written by func_004bcae0 (the P4 twin func_003db440: *(u8 **)(arg1+0x18) = func_003db480) and read as arg1[6] by func_003db360 */
} P4Job_003db550;

extern void p4c_003db490_003db550(void) __asm__("func_004bcb30");
/* src/platform/p4rw_mipmap_k.c: the sectors' triangles by texture, for the length of the pass */
extern void p4_mipmap_k_begin(void);
extern void p4_mipmap_k_end(void);

void func_004bcbf0(u8 *arg0, u8 *arg1)
{
    u32 flags;
    s32 dims[8];   /* func_004ca560 fills an RwVideoMode (width, height, depth, flags, refRate, format: 24 bytes); retail has 32 bytes of frame there, a 2-int array let it overwrite the job record's object pointer (0x500 = 1280, the width) */
    P4Job_003db550 job;
    f32 a;
    f32 b;
    u32 handle;

    flags = *(u32 *)(arg0 + 8);
    if ((flags & 0x01000000) == 0x01000000) {
        return;
    }
    if ((flags & 0x84) == 0) {
        return;
    }
    handle = p4c_003e89c0_003db550();
    p4c_003e8970_003db550(dims, handle);
    a = 2.0f * *(f32 *)(arg1 + 0x68);
    b = 2.0f * *(f32 *)(arg1 + 0x6C);
    a = a * b;
    job.obj = arg0;
    job.zero = 0;
    job.scale = (f32)(s32)(dims[1] * dims[0]) / a;
    if (p4c_003ef6d0_003db550() != 0) {
        p4_mipmap_k_begin();
        p4c_003ef260_003db550(p4c_003ef6d0_003db550(), p4c_003db490_003db550, &job);
        p4_mipmap_k_end();
    }
}
