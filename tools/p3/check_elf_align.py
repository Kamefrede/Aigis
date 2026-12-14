#!/usr/bin/env python3
"""check_elf_align.py: every native library of an Android build must load on a 16 KiB-page kernel.

    python3 tools/p3/check_elf_align.py [--min 16384] PATH...

A PATH is an APK (every lib/<abi>/*.so entry inside it is checked, and a stored, uncompressed entry must also start on a --min boundary
in the zip, which is what lets the loader map it straight from the APK), a directory (every *.so under it) or one ELF file.
Each ELF's PT_LOAD segments must have p_align >= --min (16384 = 16 KiB, Android 15+ devices with 16 KiB pages,
https://developer.android.com/guide/practices/page-sizes). zipalign and `apksigner verify` look only at the zip offsets; an ELF linked
for 4 KiB pages (p_align 4096: NDK r27 and older without -Wl,-z,max-page-size=16384) passes them and still runs in the kernel's
compatibility mode (or not at all). Exit 0 when every library passes, 1 when one does not (each failure is printed), 2 on bad input.
Used by tools/p3/android_apk.sh (the build fails on a misaligned library) and tools/p3/android_sign.py.
"""
import argparse
import struct
import sys
import zipfile
from pathlib import Path

PT_LOAD = 1


def load_aligns(data):
    """The p_align of every PT_LOAD segment of the ELF image `data`; ValueError when it is not an ELF file."""
    if len(data) < 52 or data[:4] != b"\x7fELF":
        raise ValueError("not an ELF file")
    cls, enc = data[4], data[5]
    if cls not in (1, 2) or enc not in (1, 2):
        raise ValueError("unknown ELF class/encoding %d/%d" % (cls, enc))
    e = "<" if enc == 1 else ">"
    if cls == 2:
        phoff, = struct.unpack_from(e + "Q", data, 0x20)
        phentsize, phnum = struct.unpack_from(e + "HH", data, 0x36)
    else:
        phoff, = struct.unpack_from(e + "I", data, 0x1C)
        phentsize, phnum = struct.unpack_from(e + "HH", data, 0x2A)
    if phnum == 0 or phoff + phentsize * phnum > len(data):
        raise ValueError("no program headers")
    out = []
    for i in range(phnum):
        off = phoff + i * phentsize
        p_type, = struct.unpack_from(e + "I", data, off)
        if p_type != PT_LOAD:
            continue
        if cls == 2:
            p_align, = struct.unpack_from(e + "Q", data, off + 0x30)
        else:
            p_align, = struct.unpack_from(e + "I", data, off + 0x1C)
        out.append(p_align)
    if not out:
        raise ValueError("no PT_LOAD segment")
    return out


def check_elf(name, data, minimum, problems):
    try:
        aligns = load_aligns(data)
    except ValueError as err:
        problems.append("%s: %s" % (name, err))
        return None
    bad = [a for a in aligns if a < minimum]
    if bad:
        problems.append("%s: PT_LOAD p_align %s < %d (link it with -Wl,-z,max-page-size=%d)" % (name, ", ".join(hex(a) for a in aligns), minimum, minimum))
    return min(aligns)


def data_offset(zf, info):
    """Where the bytes of a zip entry start in the file (after its local header)."""
    fp = zf.fp
    fp.seek(info.header_offset)
    head = fp.read(30)
    name_len, extra_len = struct.unpack_from("<HH", head, 26)
    return info.header_offset + 30 + name_len + extra_len


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--min", type=int, default=16384, help="the least PT_LOAD alignment (default 16384)")
    ap.add_argument("paths", nargs="+")
    a = ap.parse_args()
    problems = []
    checked = 0
    for p in map(Path, a.paths):
        if not p.exists():
            print("check_elf_align: %s does not exist" % p, file=sys.stderr)
            return 2
        if p.is_dir():
            files = sorted(p.rglob("*.so"))
            if not files:
                problems.append("%s: no .so files" % p)
            for f in files:
                al = check_elf(str(f), f.read_bytes(), a.min, problems)
                checked += 1
                print("check_elf_align: %s p_align %s" % (f, "?" if al is None else al))
        elif zipfile.is_zipfile(p):
            with zipfile.ZipFile(p) as zf:
                libs = [i for i in zf.infolist() if i.filename.startswith("lib/") and i.filename.endswith(".so")]
                if not libs:
                    problems.append("%s: no lib/*.so entries" % p)
                for info in libs:
                    name = "%s!%s" % (p.name, info.filename)
                    al = check_elf(name, zf.read(info), a.min, problems)
                    checked += 1
                    where = ""
                    if info.compress_type == zipfile.ZIP_STORED:
                        off = data_offset(zf, info)
                        where = ", stored at %d" % off
                        if off % a.min:
                            problems.append("%s: stored at offset %d, not a multiple of %d (zipalign -P %d)" % (name, off, a.min, a.min // 1024))
                    print("check_elf_align: %s p_align %s%s" % (name, "?" if al is None else al, where))
        else:
            al = check_elf(str(p), p.read_bytes(), a.min, problems)
            checked += 1
            print("check_elf_align: %s p_align %s" % (p, "?" if al is None else al))
    for line in problems:
        print("check_elf_align: FAIL %s" % line, file=sys.stderr)
    print("check_elf_align: %d libraries, %s" % (checked, "%d problems" % len(problems) if problems else "all PT_LOAD p_align >= %d" % a.min))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
