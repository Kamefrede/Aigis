#!/usr/bin/env python3
"""Compares the replay's DATE variants pixel by pixel (design-capture-replay.md section 5).

    compare.py DIR     DIR holds stencil.png, native.png and notest.png from ux0:data/p3replay/

The shadow mask is every pixel the no-test variant changed from the background (153, 153, 153). Inside it the script counts the pixels where the
stencil and native routes differ (RGB and alpha apart), their largest difference, and where each route differs from the no-test baseline (the
pixels a mesh covers more than once, which a correct DATE route draws once).
"""
import struct
import sys
import zlib
from pathlib import Path

BACKGROUND = (153, 153, 153)


def load(path):
    data = path.read_bytes()
    at, idat = 8, b""
    while at < len(data):
        length, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + length]
        at += 12 + length
        if kind == b"IHDR":
            width, height, _, colour_type = struct.unpack(">IIBB", body[:10])
        elif kind == b"IDAT":
            idat += body
    bpp = {2: 3, 6: 4}[colour_type]
    raw = zlib.decompress(idat)
    stride = width * bpp
    rows, prev, i = [], bytearray(stride), 0
    for _ in range(height):
        kind, row = raw[i], bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        for x in range(stride):
            left = row[x - bpp] if x >= bpp else 0
            corner = prev[x - bpp] if x >= bpp else 0
            if kind == 1:
                row[x] = (row[x] + left) & 255
            elif kind == 2:
                row[x] = (row[x] + prev[x]) & 255
            elif kind == 3:
                row[x] = (row[x] + (left + prev[x]) // 2) & 255
            elif kind == 4:
                pa, pb, pc = abs(prev[x] - corner), abs(left - corner), abs(left + prev[x] - 2 * corner)
                row[x] = (row[x] + (left if pa <= pb and pa <= pc else prev[x] if pb <= pc else corner)) & 255
        rows.append(row)
        prev = row
    return width, height, bpp, rows


def pixel(image, x, y):
    _, _, bpp, rows = image
    return tuple(rows[y][x * bpp:x * bpp + 4])


def main():
    folder = Path(sys.argv[1])
    stencil, native, notest = (load(folder / f"{name}.png") for name in ("stencil", "native", "notest"))
    width, height = notest[0], notest[1]
    mask = rgb_diff = alpha_diff = worst = stencil_vs_base = native_vs_base = 0
    for y in range(height):
        for x in range(width):
            base = pixel(notest, x, y)
            if base[:3] == BACKGROUND:
                continue
            mask += 1
            a, b = pixel(stencil, x, y), pixel(native, x, y)
            delta = max(abs(p - q) for p, q in zip(a[:3], b[:3]))
            rgb_diff += delta > 0
            alpha_diff += a[3] != b[3]
            worst = max(worst, delta)
            stencil_vs_base += a[:3] != base[:3]
            native_vs_base += b[:3] != base[:3]
    print(f"shadow pixels {mask}; stencil vs native: RGB differs on {rgb_diff} (largest {worst}), alpha on {alpha_diff}; "
          f"differs from no test: stencil {stencil_vs_base}, native {native_vs_base}")


if __name__ == "__main__":
    main()
