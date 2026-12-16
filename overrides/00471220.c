/* P3_UNMARKED
 * G3_2DFill pipeline node body (retail 0x00471220). The retail body builds and kicks the
 * PS2 GS sprite packet for the Rt2d brush in the globals 0x0095ef88..0x0095efc4
 * (func_0046bd00 -> func_00470e10 -> func_004aae60 -> func_004c2f30). The decomp has no
 * body for it (the address was a TRAP in this build, so Rt2d 2D fills produced no draw).
 * The port draws the same rectangle with Im2D; see src/render/p4gl_rt2d.c. */
extern int32_t p4gl_rt2d_fill_draw(void);

int32_t func_00471220(void *node, void *data, int32_t nI)
{
    (void)node;
    (void)data;
    (void)nI;
    p4gl_rt2d_fill_draw();
    return 1;
}
