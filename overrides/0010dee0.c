/* tmxUnpackNibbles (retail 0x0010dee0): a 4-bit TMX row's bytes to one texel a byte, low nibble first. Retail writes a texel at a time;
 * where both sides are word aligned the port spreads four source bytes to eight texels at once (tools/p3/tests/tmx_decode_test.c). */
void tmxUnpackNibbles(HSfdImage* image, const u8* source)
{
    u8* row = image->pixels;
    const s32 height = image->height;
    const s32 count = (s32)image->width >> 1;
    s32 x;
    s32 y;

    for (y = 0; y < height; y++)
    {
        x = 0;
        if ((((uintptr_t)row | (uintptr_t)source) & 3) == 0)
        {
            for (; x + 4 <= count; x += 4)
            {
                const u32 packed = *(const u32*)source;
                u32 low = packed & 0xFFFFu;
                u32 high = packed >> 16;

                low = (low | (low << 8)) & 0x00FF00FFu;
                high = (high | (high << 8)) & 0x00FF00FFu;
                ((u32*)(row + x * 2))[0] = (low | (low << 4)) & 0x0F0F0F0Fu;
                ((u32*)(row + x * 2))[1] = (high | (high << 4)) & 0x0F0F0F0Fu;
                source += 4;
            }
        }
        for (; x < count; x++)
        {
            row[x * 2] = source[0] & 0x0F;
            row[x * 2 + 1] = source[0] >> 4;
            source++;
        }
        row += image->stride;
    }
}
