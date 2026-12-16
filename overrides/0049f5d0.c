/* Carried from Izanagi overrides/003cf140.c (func_003cf140): P3 0049f5d0 is its identical twin (norm-exact); retargeted by
 * tools/p3/carry_overrides.py. */
/* PS2All nodeBody (retail 0x0049F5D0). The retail body opens a sky2 DMA packet and then calls
 * func_0049faa0 with a stack packet {privateData, 0, atomic}. The port drops the DMA packet
 * and keeps the same packet shape, so the GL draw in func_0049faa0 is the only draw path.
 * node is the RxPipelineNode (privateData at +20); params is the RxPipelineNodeParam (dataParam
 * at +0, the atomic). */
typedef s32 (*P3NodeBodyFn)(void *node, void *data, s32 nI);

extern s32 func_0049faa0(void *packet, void *unused, s32 nI);
extern s32 func_00471220(void *node, void *data, s32 nI);

s32 func_0049f5d0(void *node, void *params, s32 nI)
{
    void *packet[3];
    u8 *priv = *(u8 **)((u8 *)node + 20);

    (void)nI;
    /* A G3 2D pipeline (the Rt2d fill node, 0x00471220): its slot-1 body is the 2D fill,
     * not an RpAtomic. Run it and skip the atomic node body, which only knows atomics.
     * The node data holds a guest code address (docs/port64.md): cast the word to a
     * function pointer so the 64-bit mirror resolves it through the function table
     * (p4_fn_g2h), and compare it with this function's own address. */
    if (priv != NULL && (P3NodeBodyFn)*(void **)(priv + 16) == (P3NodeBodyFn)func_00471220) {
        return func_00471220(node, NULL, 0);
    }
    packet[0] = priv;
    packet[1] = NULL;
    packet[2] = *(void **)params;
    return func_0049faa0(packet, NULL, 0);
}
