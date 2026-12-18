/* Carried from Izanagi overrides/00397390.c (func_00397390): P3 00466640 is its identical twin (norm-exact); retargeted by
 * tools/p3/carry_overrides.py. */
/* func_00466640 (196 bytes): binds a hierarchy record (arg0: +4 node count, +0x10 array of
 * 16-byte nodes, +0x14 the root frame) to its frame tree. Every node whose +0 equals
 * func_00466720(root) gets +0xC = root; then func_004cb270(root) runs and func_004cb6e0 walks the
 * root's children with func_00465930 as the callback and arg0 as its argument. Returns arg0.
 * The port finds the nodes of each frame through the index of overrides/00465930.c, built here and dropped after the walk. */

u8 *func_00465930(u8 *arg0, u8 *arg1);

u8 *func_00466640(u8 *arg0)
{
    u8 *root;

    root = *(u8 **)(arg0 + 0x14);
    p3_attach_index(arg0);
    func_00465930(root, arg0);
    p3_attach_hier = NULL;
    return arg0;
}
