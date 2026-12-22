/* The TMX texture decoder with the port's row copies (overrides/0010e0d0.c, overrides/0010dee0.c) against retail's: random version-2
 * streams of every pixel format, odd widths, strides past the row, empty and negative sizes and unaligned streams, decoded by both, must
 * give the same answer and the same bytes in the pixels, the row padding and the palette. The retail side is the byte-matching
 * decompilation's own C (decomp/src/h_sndcom.c), copied below.
 *
 * Build and run (from the repository root):
 *   clang -m32 -std=gnu89 -O1 -Wall -Wextra -Werror -iquote decomp/include tools/p3/tests/tmx_decode_test.c -o tmx_decode_test && ./tmx_decode_test
 * -DDECODE_FILE='"path"' or -DNIBBLES_FILE='"path"' tests another version of an override: a broken one must fail.
 * Exit 0 = passes, 1 = a check failed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tmx.h"

/* h_uttmx_types.h, whose other includes clash with the host's */
typedef struct HSfdImage
{
    u32 type;
    u32 width;
    u32 height;
    u32 depth;
    u32 stride;
    u8* pixels;
    u8* palette;
} HSfdImage;

#ifndef DECODE_FILE
#define DECODE_FILE "../../../overrides/0010e0d0.c"
#endif
#ifndef NIBBLES_FILE
#define NIBBLES_FILE "../../../overrides/0010dee0.c"
#endif
#define TMX_VERSION_2 2

enum { PIXEL_BYTES = 1 << 17, PALETTE_BYTES = 1024, MARK = 0xA5 };

typedef struct { HSfdImage image; u8 pixels[PIXEL_BYTES]; u8 palette[PALETTE_BYTES]; } Decoded;
static Decoded retail, port, *current;
static s32 padding;

/* RwImageCreate and RwImageAllocatePixels, into the side under test */
static HSfdImage* func_004cbe00(s32 width, s32 height, s32 depth)
{
    memset(current, MARK, sizeof *current);
    current->image.width = width;
    current->image.height = height;
    current->image.depth = depth;
    return &current->image;
}
static void func_004cbf20(HSfdImage* image)
{
    image->stride = image->width * (image->depth == 32 ? 4 : 1) + padding;
    image->pixels = current->pixels;
    image->palette = current->palette;
}

/* retail's, used by both sides */
static void tmxConvertRgba32(HSfdImage* image, const u8* source)
{
    u8* dst;
    s32 height;
    s32 width;
    s32 x;
    s32 y;
    u32 alpha;
    u32 opaque;
    dst = image->pixels;
    width = image->width;
    height = image->height;
    opaque = 0xFF;
    y = 0;
    while (y < height)
    {
        x = 0;
        while (x < width)
        {
            u8* pixel = dst + (x * 4);

            pixel[0] = source[0];
            pixel[1] = source[1];
            pixel[2] = source[2];
            alpha = source[3];
            if ((s32)alpha >= 0x7F)
            {
                pixel[3] = opaque;
            }
            else
            {
                pixel[3] = (u8)((u32)(u16)((alpha * 0x100) - alpha) >> 7);
            }
            source += 4;
            x++;
        }
        dst += image->stride;
        y++;
    }
}

static void tmxConvertRgb24(HSfdImage* image, const u8* source)
{
    u8* dst;
    s32 x;
    s32 y;
    s32 width;
    s32 height;

    dst = image->pixels;
    width = image->width;
    height = image->height;
    y = 0;
    while (y < height)
    {
        x = 0;
        while (x < width)
        {
            u8* pixel = dst + (x * 4);
            pixel[0] = source[0];
            pixel[1] = source[1];
            pixel[2] = source[2];
            pixel[3] = 0xFF;
            source += 3;
            x++;
        }
        dst += image->stride;
        y++;
    }
}

static void tmxConvertRgb555(HSfdImage* image, const u8* source)
{
    u8* dst;
    s32 width;
    s32 height;
    const u16* pixels;
    s32 y;
    s32 x;
    u32 opaque;
    dst = image->pixels;
    width = image->width;
    height = image->height;
    pixels = (const u16*)source;
    opaque = 0xFF;
    y = 0;
    while (y < height)
    {
        x = 0;
        while (x < width)
        {
            u8* pixel = dst + (x * 4);

            pixel[0] = (u8)((pixels[0] & 0x1F) << 3);
            pixel[1] = (u8)(((pixels[0] >> 5) & 0x1F) << 3);
            pixel[2] = (u8)(((pixels[0] >> 10) & 0x1F) << 3);
            pixel[3] = opaque;
            pixels++;
            x++;
        }
        dst += image->stride;
        y++;
    }
}

static void tmxConvertPalette(HSfdImage* image, const u8* source)
{
    u8* dst;
    s32 i;
    s32 count;
    s32 alpha;
    s32 opaque;

    dst = image->palette;
    count = image->depth;
    i = 0;
    count = 1 << count;
    opaque = 0xff;
    for (; i < count; i++)
    {
        dst[i * 4] = source[i * 4];
        dst[i * 4 + 1] = source[i * 4 + 1];
        dst[i * 4 + 2] = source[i * 4 + 2];
        dst[i * 4 + 3] = source[i * 4 + 3];
        alpha = dst[i * 4 + 3];
        if (alpha >= 0x7f)
        {
            dst[i * 4 + 3] = opaque;
        }
        else
        {
            dst[i * 4 + 3] = (u16)((alpha * 0x100 - alpha) / 0x80);
        }
    }
}

static void tmxSwizzlePalette8(HSfdImage* image, s32 bitDepth)
{
    u8* pixels = image->palette;
    s32 count;
    s32 i;

    if (bitDepth != 8)
    {
        return;
    }

    i = 0;
    count = 1 << bitDepth;
    while (i < count)
    {
        if (((i % 0x20) >= 8) && ((i % 0x20) < 16))
        {
            u8* pixel = pixels + (i * 4);
            u8 r = pixel[0];
            u8 g = pixel[1];
            u8 b = pixel[2];
            u8 a = pixel[3];

            pixel[0] = pixel[0x20];
            pixel[1] = pixel[0x21];
            pixel[2] = pixel[0x22];
            pixel[3] = pixel[0x23];
            pixel[0x20] = r;
            pixel[0x21] = g;
            pixel[0x22] = b;
            pixel[0x23] = a;
        }
        i++;
    }
}

/* retail 0x0010dee0 and 0x0010e0d0 */
static void retail_unpack_nibbles(HSfdImage* image, const u8* source)
{
    // measured: opt_propagation off nd 10 -> 0.
    u8* dst;
    s32 height;
    s32 width;
    s32 x;
    s32 y;
    s32 count;


    dst = image->pixels;
    width = image->width;
    height = image->height;
    y = 0;
    count = width >> 1;
    while (y < height)
    {
        x = 0;
        while (x < count)
        {
            u8* pixel = dst + (x * 2);

            pixel[0] = source[0] & 0x0F;
            pixel[1] = (source[0] >> 4) & 0x0F;
            source++;
            x++;
        }
        dst += image->stride;
        y++;
    }
}

static HSfdImage* retail_decode_stream(u8* stream)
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
        s32 x;
        s32 y;

        output = image->pixels;
        width = image->width;
        height = image->height;
        for (y = 0; y < height; y++)
        {
            for (x = 0; x < width; x++)
            {
                output[x] = *source;
                source++;
            }
            output += image->stride;
        }
        break;
    }
    case TMX_PSMT4:
    case TMX_PSMT4HL:
    case TMX_PSMT4HH:
        retail_unpack_nibbles(image, source);
        break;
    }
    return image;
}

#include NIBBLES_FILE
#include DECODE_FILE

static u32 seed = 12345u;
static u32 next(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

int main(void)
{
    static const u8 formats[] = {0, 1, 2, 0x0a, 0x13, 0x13, 0x13, 0x1b, 0x14, 0x14, 0x14, 0x24, 0x2c, 0x33};
    static const u8 palettes[] = {0, 2, 0x0a, 0x13};
    static u8 buffer[PIXEL_BYTES + 4096];
    int fails = 0;
    long n;

    for (n = 0; n < 60000; n++) {
        u8* stream = buffer + next() % 4u;
        TmxHeader* header = (TmxHeader*)stream;
        const s32 width = next() % 40u == 0 ? -(s32)(next() % 6u) : (s32)(next() % 80u);
        const s32 height = next() % 40u == 0 ? -(s32)(next() % 6u) : (s32)(next() % 40u);
        HSfdImage *a, *b;
        u32 i;

        for (i = 0; i < 0x40u + 1024u + 80u * 40u * 4u + 4u; i++) buffer[i] = (u8)next();
        stream[0] = 2;
        stream[1] = 0;
        memcpy(stream + 8, "TMX0", 4);
        if (next() % 100u == 0) stream[next() % 2u ? 0 : 8 + next() % 4u] ^= 1u;
        stream[0x10] = (u8)(next() % 2u);
        stream[0x11] = palettes[next() % sizeof palettes];
        header->width = (u16)width;
        header->height = (u16)height;
        stream[0x16] = formats[next() % sizeof formats];
        padding = next() % 2u ? (s32)(next() % 9u) : 0;
        if (width < 0 || height < 0) {
            /* the header's sizes are unsigned, so only the unpacker can meet a negative one */
            for (i = 0; i < 2; i++) {
                current = i ? &port : &retail;
                func_004cbf20(func_004cbe00(width, height, 4));
                if (i) tmxUnpackNibbles(&port.image, stream);
                else retail_unpack_nibbles(&retail.image, stream);
            }
        } else {
            current = &retail;
            memset(&retail, 0, sizeof retail);
            a = retail_decode_stream(stream);
            current = &port;
            memset(&port, 0, sizeof port);
            b = tmxDecodeStream(stream);
            if ((a == NULL) != (b == NULL)) fails++;
        }
        retail.image.pixels = port.image.pixels;
        retail.image.palette = port.image.palette;
        if (memcmp(&retail, &port, sizeof port) != 0 && fails++ < 5)
            fprintf(stderr, "tmx_decode_test: FAIL %ld: format %02x %dx%d padding %d\n", n, stream[0x16], (int)width, (int)height, (int)padding);
    }
    fprintf(stderr, "tmx_decode_test: %ld streams, %d differ\n", n, fails);
    return fails != 0;
}
