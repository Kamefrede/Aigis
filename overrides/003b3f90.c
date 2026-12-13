/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* frFontRasterUploadGlyph, the font glyph raster loader (retail 0x003B3F90): the glyph's 32x32 4-bit pixels go into the entry's raster and the entry's palette (16 colours, 0x40 bytes
 * from the table at 0x006A2130) into its CLUT. Retail writes the pixels in the GS's PSMT4 block order (the 128-halfword table at 0x006A28F0 maps a pixel to its swizzled nibble),
 * because on the PS2 the locked raster memory is GS texture memory. The port's rasters (src/render/p4gl_raster.c) are linear: RwRasterLock gives the shadow the texture is
 * decoded from, two pixels per byte, the even pixel in the low nibble, `(width + 1) / 2` bytes per row (16 for the 32-wide glyph raster). Written swizzled it is noise: the
 * pixels go to their linear place instead; the glyph data (2 pixels per byte, low nibble first, rows of 16 bytes) is copied as it is. */
void frFontRasterUploadGlyph(FrFontRasterEntry* entry, u8* glyphData, int paletteIndex)
{
    RwUInt8* decoded;

    if (glyphData == NULL) {
        printf("font data none!!!!!!!!!!!!!!!!!!!!!!\n");
        K_Assert("frFontRaster.c", 0x179);
        return;
    }
    decoded = func_004ce200(entry->texture, 0, 9);
    memcpy(decoded, glyphData, 0x200);
    func_004cde00(entry->texture);
    decoded = func_004cdf30(entry->texture, 1);
    if (decoded == NULL) {
        K_Assert("frFontRaster.c", 0x1ac);
    }
    FUN_00521250(decoded, sFrFontRasterPalettes + paletteIndex * 0x40, 0x40);
    func_004cde40(entry->texture);
    entry->palette = (short)paletteIndex;
}
