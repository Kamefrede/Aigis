/* tmxDecodeStream (retail 0x0010e0d0): retail's, but an 8-bit texture's rows are copied whole instead of a texel at a time
 * (tools/p3/tests/tmx_decode_test.c). The image is freshly allocated, so its rows never overlap the stream. */
HSfdImage* tmxDecodeStream(u8* stream)
{
    HSfdImage* image;
    s32 depth;
    const u8* source;
    s32 paletteBytes;
    s32 paletteBits;
    s32 paletteCount;
    s32 paletteFormat;

    source = stream + 0x40;
    if (stream[0] != TMX_VERSION_2 || stream[1] != 0 ||
        stream[8] != 'T' || stream[9] != 'M' ||
        stream[10] != 'X' || stream[11] != '0')
    {
        return 0;
    }
    switch (stream[0x16])
    {
    case 0:
        depth = 32;
        break;
    case 1:
        depth = 24;
        break;
    case TMX_PSMCT16:
    case TMX_PSMCT16S:
        depth = 16;
        break;
    case TMX_PSMT8:
    case TMX_PSMT8H:
        depth = 8;
        break;
    case TMX_PSMT4:
    case TMX_PSMT4HL:
    case TMX_PSMT4HH:
        depth = 4;
        break;
    default:
        depth = 0;
        break;
    }
    if (depth == 0)
    {
        return 0;
    }
    if (depth >= 16)
    {
        depth = 32;
    }
    image = func_004cbe00(((TmxHeader*)stream)->width, ((TmxHeader*)stream)->height, depth);
    func_004cbf20(image);
    paletteCount = stream[0x10];
    if (paletteCount != 0)
    {
        paletteFormat = stream[0x11];
        switch (paletteFormat)
        {
        case 0:
            paletteBits = 32;
            break;
        case TMX_PSMCT16:
        case TMX_PSMCT16S:
            paletteBits = 16;
            break;
        default:
            paletteBits = 0;
            break;
        }
        paletteBytes = (paletteBits * (paletteCount * (1 << depth))) >> 3;
        switch (paletteFormat)
        {
        case 0:
            tmxConvertPalette(image, source);
            break;
        case TMX_PSMCT16:
        case TMX_PSMCT16S:
        {
            u8* palette;
            s32 count;
            s32 i;
            s32 opaque;

            palette = image->palette;
            count = image->depth;
            i = 0;
            count = 1 << count;
            opaque = 255;
            for (; i < count; i++)
            {
                const u16* input = (const u16*)(source + i * 2);
                u8* output = palette + i * 4;
                u8 alpha;

                output[0] = (*input & 31) * 8;
                output[1] = ((*input >> 5) & 31) * 8;
                output[2] = ((*input >> 10) & 31) * 8;
                alpha = i == 0 ? 0 : opaque;
                output[3] = alpha;
            }
            break;
        }
        }
        tmxSwizzlePalette8(image, depth);
        source += paletteBytes;
    }
    switch (stream[0x16])
    {
    case 0:
        tmxConvertRgba32(image, source);
        break;
    case 1:
        tmxConvertRgb24(image, source);
        break;
    case TMX_PSMCT16:
    case TMX_PSMCT16S:
        tmxConvertRgb555(image, source);
        break;
    case TMX_PSMT8:
    case TMX_PSMT8H:
    {
        u8* output;
        s32 width;
        s32 height;
        s32 y;

        output = image->pixels;
        width = image->width;
        height = image->height;
        for (y = 0; y < height; y++)
        {
            if (width > 0)
            {
                memcpy(output, source, width);
                source += width;
            }
            output += image->stride;
        }
        break;
    }
    case TMX_PSMT4:
    case TMX_PSMT4HL:
    case TMX_PSMT4HH:
        tmxUnpackNibbles(image, source);
        break;
    }
    return image;
}
