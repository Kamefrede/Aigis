/* Carried from Izanagi overrides/00396680.c (func_00396680): P3 00465930 is its identical twin (norm-exact); retargeted by
 * tools/p3/carry_overrides.py. */
/* func_00465930 (208 bytes): node-list callback. arg0 is a frame, arg1 a hierarchy record (+4 node
 * count, +0x10 array of 16-byte nodes). The first node whose +0 equals func_00466720(arg0) gets
 * its +0xC set to arg0 (a node after the first match is checked too: the scan continues, so every
 * matching node is set). Then func_004cb270(arg0) runs and func_004cb6e0 walks the frame's
 * children with this function as the callback and arg1 as its argument. Returns arg0.
 *
 * The retail scan compares every frame of the tree with every node, and K_Clump_UpdateObjects attaches the same hierarchy once per
 * atomic: 470,000 comparisons on the flip a battle starts (14 M guest instructions on the Vita). For the length of one attach
 * (func_00466640) the port indexes the nodes by their ID in a hash table, so a frame finds its own nodes at once. Only node +0xC is
 * written during the walk, so the IDs the index read stay valid, and each node still gets every frame of its ID in walk order. A
 * hierarchy of more nodes than the index holds is scanned as retail does. */

#define P3_ATTACH_NODES 512
#define P3_ATTACH_SLOTS 1024

static u8 *p3_attach_hier;
static s16 p3_attach_first[P3_ATTACH_SLOTS];
static s16 p3_attach_next[P3_ATTACH_NODES];

static u32 p3_attach_slot(s32 key)
{
    return ((u32)key * 2654435761u) >> 22;
}

static s32 p3_attach_key(u8 *nodes, s32 node)
{
    return *(s32 *)(nodes + node * 0x10);
}

static void p3_attach_index(u8 *hier)
{
    s32 count = *(s32 *)(hier + 4);
    u8 *nodes = *(u8 **)(hier + 0x10);
    s32 i;
    u32 s;

    p3_attach_hier = NULL;
    if (count > P3_ATTACH_NODES) {
        return;
    }
    for (s = 0; s < P3_ATTACH_SLOTS; s++) {
        p3_attach_first[s] = -1;
    }
    for (i = count - 1; i >= 0; i--) {
        s32 key = p3_attach_key(nodes, i);

        s = p3_attach_slot(key);
        while (p3_attach_first[s] >= 0 && p3_attach_key(nodes, p3_attach_first[s]) != key) {
            s = (s + 1) & (P3_ATTACH_SLOTS - 1);
        }
        p3_attach_next[i] = p3_attach_first[s];
        p3_attach_first[s] = (s16)i;
    }
    p3_attach_hier = hier;
}

static void p3_attach_frame(u8 *frame, u8 *hier)
{
    u8 *nodes = *(u8 **)(hier + 0x10);
    s32 key = func_00466720(frame);
    u32 s = p3_attach_slot(key);
    s32 node;

    while (p3_attach_first[s] >= 0 && p3_attach_key(nodes, p3_attach_first[s]) != key) {
        s = (s + 1) & (P3_ATTACH_SLOTS - 1);
    }
    for (node = p3_attach_first[s]; node >= 0; node = p3_attach_next[node]) {
        *(u8 **)(nodes + node * 0x10 + 0xC) = frame;
    }
}

u8 *func_00465930(u8 *arg0, u8 *arg1)
{
    s32 i;

    if (arg1 == p3_attach_hier) {
        p3_attach_frame(arg0, arg1);
    } else {
        i = 0;
        if (0 < *(s32 *)(arg1 + 4)) {
            s32 off = 0;

            do {
                u8 *node = *(u8 **)(arg1 + 0x10) + off;
                s32 key = *(s32 *)node;

                if (key == func_00466720(arg0)) {
                    *(u8 **)(node + 0xC) = arg0;
                }
                i += 1;
                off += 0x10;
            } while (i < *(s32 *)(arg1 + 4));
        }
    }
    func_004cb270(arg0);
    func_004cb6e0(arg0, func_00465930, arg1);
    return arg0;
}
