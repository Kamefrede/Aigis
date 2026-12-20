#!/usr/bin/env python3
"""The real textures for tools/p3/tests/alpha_scan_test.c: the TMX images of the player's own disc, decoded as tmxDecodeStream
(decomp src/h_sndcom.c) builds the RwImage that func_004d1900 reads.

    python3 -I tools/p3/tests/alpha_scan_vectors.py DISC.iso OUT.bin [--max N]

Every file of DATA.CVM and BTL.CVM is searched for TMX headers (they sit inside the game's archives too), in a fixed order, until N images
(default 4000). Each record of OUT.bin: depth, width, height, stride (int32 little endian), the 1024-byte palette, then height * stride texel
bytes. A 32-bit texel's alpha and a palette entry's are rescaled from the PS2's 0..0x80 as tmxConvertRgba32 and tmxConvertPalette do;
RGB555 palettes have entry 0 clear and the rest opaque; 24-bit and 16-bit images become 32-bit ones at alpha 255; 4-bit texels are one
byte each. OUT.bin holds the disc's pixels: keep it out of git."""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "orpheus_mods"))
import disc as discmod  # noqa: E402

HEADER = 0x40


def alpha(a):
    return 0xFF if a >= 0x7F else ((a * 0x100 - a) & 0xFFFF) >> 7


def decode(stream):
    if len(stream) < HEADER or stream[0] != 2 or stream[1] != 0 or stream[8:12] != b"TMX0":
        return None
    fmt = stream[0x16]
    depth = {0x00: 32, 0x01: 24, 0x02: 16, 0x0A: 16, 0x13: 8, 0x1B: 8, 0x14: 4, 0x24: 4, 0x2C: 4}.get(fmt)
    if depth is None:
        return None
    width, height = struct.unpack_from("<HH", stream, 0x12)
    if width == 0 or height == 0 or width > 2048 or height > 2048:
        return None
    src = HEADER
    palette = bytearray(1024)
    if depth <= 8:
        count, pformat = stream[0x10], stream[0x11]
        bits = {0x00: 32, 0x02: 16, 0x0A: 16}.get(pformat)
        if count == 0 or bits is None:
            return None
        entries = 1 << depth
        need = bits * count * entries >> 3
        if src + need > len(stream):
            return None
        for i in range(entries):
            if bits == 32:
                r, g, b, a = stream[src + 4 * i:src + 4 * i + 4]
                palette[4 * i:4 * i + 4] = bytes((r, g, b, alpha(a)))
            else:
                palette[4 * i + 3] = 0 if i == 0 else 0xFF
        src += need
    out_depth = 32 if depth >= 16 else depth
    stride = width * 4 if out_depth == 32 else (width + 3) & ~3
    pixels = bytearray(stride * height)
    texel_bytes = {32: 4, 24: 3, 16: 2, 8: 1, 4: 0.5}[depth]
    if src + int(width * height * texel_bytes) > len(stream):
        return None
    for y in range(height):
        row = y * stride
        for x in range(width):
            p = y * width + x
            if depth == 32:
                r, g, b, a = stream[src + 4 * p:src + 4 * p + 4]
                pixels[row + 4 * x:row + 4 * x + 4] = bytes((r, g, b, alpha(a)))
            elif depth in (24, 16):
                pixels[row + 4 * x + 3] = 0xFF
            elif depth == 8:
                pixels[row + x] = stream[src + p]
            else:
                byte = stream[src + p // 2]
                pixels[row + x] = (byte >> 4) if p & 1 else (byte & 15)
    return struct.pack("<4i", out_depth, width, height, stride) + bytes(palette) + bytes(pixels)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("iso")
    ap.add_argument("out")
    ap.add_argument("--max", type=int, default=4000)
    a = ap.parse_args()
    disc = discmod.Disc(a.iso)
    disc.check()
    found = 0
    with open(a.out, "wb") as out:
        for label in ("DATA", "BTL"):
            volume = discmod.cvm(disc, label)
            files = {}
            discmod._walk(volume, volume.root[0], volume.root[1], "", files)
            for key in sorted(files):
                if found >= a.max:
                    break
                data = volume.read(key)
                at = data.find(b"TMX0")
                while at != -1 and found < a.max:
                    record = decode(data[at - 8:]) if at >= 8 else None
                    if record is not None:
                        out.write(record)
                        found += 1
                    at = data.find(b"TMX0", at + 4)
    print("alpha_scan_vectors: %d images" % found, file=sys.stderr)


if __name__ == "__main__":
    main()
