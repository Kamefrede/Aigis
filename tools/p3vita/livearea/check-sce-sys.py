#!/usr/bin/env python3
"""check-sce-sys.py DIR: fails unless DIR is a sce_sys a real Vita installs.

The console refuses a package whose PNGs are not the exact size, 8 bits, indexed (colour type 3) and free of a tRNS chunk. The emulator
takes them all.
"""

import struct
import sys
import xml.etree.ElementTree as ElementTree
import zlib
from pathlib import Path

SIZES = {
    "icon0.png": (128, 128),
    "pic0.png": (960, 544),
    "livearea/contents/bg.png": (840, 500),
    "livearea/contents/startup.png": (280, 158),
}
OPTIONAL = {"pic0.png"}
TEMPLATE = "livearea/contents/template.xml"


def png_faults(path, size):
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        return ["not a PNG"]
    faults, kinds, at = [], [], 8
    while at < len(data):
        if at + 12 > len(data):
            return faults + ["cut short"]
        length, kind = struct.unpack_from(">I4s", data, at)
        end = at + 12 + length
        if end > len(data):
            return faults + ["cut short"]
        body = data[at + 8 : end - 4]
        if struct.unpack_from(">I", data, end - 4)[0] != zlib.crc32(kind + body):
            faults.append(f"{kind.decode('latin-1')} chunk is damaged")
        if not kinds and (kind != b"IHDR" or length != 13):
            return faults + ["does not start with a header"]
        if kind == b"IHDR":
            width, height, bits, colour = struct.unpack_from(">IIBB", body)
            if (width, height) != size:
                faults.append(f"is {width}x{height}, not {size[0]}x{size[1]}")
            if bits != 8:
                faults.append(f"has {bits} bits, not 8")
            if colour != 3:
                faults.append(f"has colour type {colour}, not 3 (indexed)")
        kinds.append(kind)
        at = end
    if b"tRNS" in kinds:
        faults.append("has a tRNS chunk")
    faults += [f"has no {kind.decode()} chunk" for kind in (b"IHDR", b"PLTE", b"IDAT", b"IEND") if kind not in kinds]
    return faults


def template_faults(path):
    try:
        root = ElementTree.parse(path).getroot()
    except ElementTree.ParseError as error:
        return [f"is not well formed: {error}"]
    names = [(element.text or "").strip() for element in root.iter() if element.tag == "image" or element.tag.endswith("-image")]
    if not names:
        return ["names no image"]
    return [f"names {name or 'an empty image'}, which does not exist" for name in names if not (path.parent / name).is_file()]


def check(root):
    faults = []
    for name, size in SIZES.items():
        path = root / name
        if path.is_file():
            faults += [f"{name}: {fault}" for fault in png_faults(path, size)]
        elif name not in OPTIONAL:
            faults.append(f"{name}: missing")
    known = {root / name for name in SIZES}
    faults += [f"{path.relative_to(root)}: no known size" for path in sorted(root.rglob("*")) if path.suffix.lower() == ".png" and path not in known]
    template = root / TEMPLATE
    faults += [f"{TEMPLATE}: {fault}" for fault in template_faults(template)] if template.is_file() else [f"{TEMPLATE}: missing"]
    return faults


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: check-sce-sys.py DIR")
    faults = check(Path(sys.argv[1]))
    if faults:
        sys.exit("\n".join(faults))
    print(f"{sys.argv[1]}: ok")


if __name__ == "__main__":
    main()
