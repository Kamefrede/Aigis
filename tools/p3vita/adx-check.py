#!/usr/bin/env python3
"""Decodes every ADX stream of the disc with the port's decoder and with the retail one, and tells the files where they differ.

    P3VITA_ISO=disc.iso adx-check.py [--table OUT.tsv] [--only TEXT] [--flags "-O2 -m32"]

The retail decoder is the machine code of the game's executable, run instruction by instruction in adx-check.c. Compared for each file: what the header readers give,
the predictor's coefficients, the frames until the end mark, every sample, the decoder's state after them, a second pass from the loop's start, and the mono
option. The sound of the movies (*.SFD) is taken out and decoded as the movie player does (src/movie/sfd_demux.c and adx_dec.c) and compared by its samples.
sound-cmp.c's own decoder is compared too ("model"). The result is a line for each file that differs, then the counts. --table keeps a line for each file: name, verdict, channels, rate, cutoff, header
version, loops, loop start and end, samples in the header, samples decoded, the coefficients, then differing samples and the largest difference for the
stream, the mono option and the model. A movie has the first time stamps of its sound and of its picture (90 kHz) for the loop, and only the stream's differences.

Exit code: 0 all files are the same, 1 some differ, 2 it could not run.
"""
import argparse
import collections
import concurrent.futures
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "p3" / "tests"))
import disc  # noqa: E402

SECTOR = disc.SECTOR
PAC_HEADER, PAC_ALIGN = 0x100, 64
LAUNCHED = ("src/cri/nadx_coef.c", "src/platform/ee_libm.c")       # with the EE's add, divide and root, as cmake/p3/100-port.cmake builds them
PLAIN = ("src/cri/nadx_decode.c", "src/cri/adx_hdr.c", "src/movie/adx_dec.c", "src/movie/sfd_demux.c")
ALIKE = ("same", "silent")     # silent: a movie without a sound track
FLAGS = ["-std=gnu17", "-fno-strict-aliasing", "-fwrapv", "-ffp-contract=off", "-include", "p4pc/compat.h", "-Iinclude", "-Isrc/movie", "-Isrc/platform/files"]


def files(volume, extent, path=""):
    for name, (sector, size, folder) in sorted(volume._dir(*extent).items()):
        if folder:
            yield from files(volume, (sector, size), path + name + "/")
        else:
            yield path + name, volume.base + sector * SECTOR, size


def read(volume, at, size):
    volume.fh.seek(at)
    return volume.fh.read(size)


def archive(volume, at, size):
    """The members of an AFS that hold something."""
    magic, count = struct.unpack("<4sI", read(volume, at, 8))
    if magic != b"AFS\0" or 8 + 8 * count > size:
        raise SystemExit("adx-check: a damaged archive")
    table = struct.unpack("<%dI" % (2 * count), read(volume, at + 8, 8 * count))
    return [(i, at + table[2 * i], table[2 * i + 1]) for i in range(count) if table[2 * i + 1]]


def battle_lines(data):
    """The sounds of the .acx packs in a battle model: (pack, number, place, size)."""
    at = 0
    while at + PAC_HEADER <= len(data) and data[at]:
        name = data[at:data.index(b"\0", at)].decode("latin-1").upper()
        size, = struct.unpack_from("<I", data, at + PAC_HEADER - 4)
        at += PAC_HEADER
        if name.endswith(".ACX"):
            count, = struct.unpack_from(">I", data, at + 4)
            for i in range(count):
                place, length = struct.unpack_from(">2I", data, at + 8 + 8 * i)
                if length:
                    yield name.rsplit("/")[-1], i, at + place, length
        at += (size + PAC_ALIGN - 1) // PAC_ALIGN * PAC_ALIGN


def streams(image):
    """(place, size, name) of every ADX stream."""
    for label in ("BGM", "DATA", "BTL"):
        volume = disc.cvm(image, label)
        for path, at, size in files(volume, volume.root):
            name = label + "/" + path
            if path.endswith((".ADX", ".SFD")):
                yield at, size, name
            elif path.endswith(".AFS"):
                for i, place, length in archive(volume, at, size):
                    yield place, length, "%s %d" % (name, i)
            elif path.endswith(".PAC") and label == "BTL":
                for pack, i, place, length in battle_lines(read(volume, at, size)):
                    yield at + place, length, "%s/%s %d" % (name, pack, i)


DECODERS = ((0x53a410, 0x53a5ec), (0x53a5f0, 0x53a9b4), (0x53a9b8, 0x53acfc))    # mono, stereo to mono, stereo


def retail_header(elf):
    """The decoders' instructions as the macros of adx-check.c."""
    table, = struct.unpack_from("<I", elf, 28)
    count, = struct.unpack_from("<H", elf, 44)
    parts = [struct.unpack_from("<5I", elf, table + 32 * i) for i in range(count)]

    def word(at):
        return next(struct.unpack_from("<I", elf, place + at - start)[0] for kind, place, start, _, size in parts if kind == 1 and start <= at < start + size)

    lines = []
    for first, end in DECODERS:
        lines.append("FUNCTION(%x)" % first)
        for at in range(first, end, 4):
            w = word(at)
            if w == 0x03e00008:
                lines.append("RETURN(%x, %08x)" % (at, word(at + 4)))
            elif w >> 26 in (1, 4, 5, 6, 7, 20, 21, 22, 23):
                target = at + 4 + ((w & 0xffff) - ((w & 0x8000) << 1)) * 4
                lines.append("BRANCH(%x, %08x, %08x, %x, %x)" % (at, w, word(at + 4), target, at + 8))
            else:
                lines.append("STEP(%x, %08x)" % (at, w))
        lines.append("at_%x: unknown(0x%x, 0); }" % (end, end))
    return "\n".join(lines) + "\n"


def build(folder, extra):
    def compile(source, launcher=()):
        out = os.path.join(folder, Path(source).stem + ".o")
        subprocess.run([*launcher, "clang", "-O2", *FLAGS, "-I" + folder, *extra, "-c", source, "-o", out], cwd=ROOT, check=True)
        return out

    launcher = [sys.executable, str(ROOT / "tools" / "ee_float_cc.py"), "--modes=div,sqrt,addhw"]
    jobs = [(s, launcher) for s in LAUNCHED] + [(s, ()) for s in PLAIN + ("src/platform/ee_float.c", "tools/p3vita/adx-check.c", "tools/p3vita/sound-cmp.c")]
    with concurrent.futures.ThreadPoolExecutor() as pool:
        objects = list(pool.map(lambda job: compile(*job), jobs))
    program = os.path.join(folder, "adx-check")
    subprocess.run(["clang", *extra, *objects, "-o", program, "-lm"], check=True)
    return program


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--table")
    parser.add_argument("--only", default="", help="only the streams whose name has this text")
    parser.add_argument("--flags", default="", help="more flags for the compiler")
    a = parser.parse_args()
    path = os.environ.get("P3VITA_ISO")
    if not path:
        raise SystemExit("adx-check: set P3VITA_ISO to the disc image")
    image = disc.Disc(path)
    image.check()
    with tempfile.TemporaryDirectory() as folder:
        elf, code = os.path.join(folder, "retail.elf"), image.iso.read(disc.ELF)
        Path(elf).write_bytes(code)
        Path(folder, "adx-check-retail.h").write_text(retail_header(code))
        program = build(folder, a.flags.split())
        chosen = sorted((s for s in streams(image) if a.only in s[2]), key=lambda s: -s[1])     # the longest first, so that no process ends up alone with one
        text = "\n".join("%d %d %s" % s for s in chosen)
        done = subprocess.run([program, path, elf, str(os.cpu_count())], input=text, stdout=subprocess.PIPE, text=True)
    rows = sorted(line.split("\t") for line in done.stdout.splitlines())
    if done.returncode or len(rows) != len(chosen):
        print("adx-check: %d of %d streams were compared" % (len(rows), len(chosen)), file=sys.stderr)
        return 2
    if a.table:
        Path(a.table).write_text("".join("\t".join(row) + "\n" for row in rows))
    counts = collections.Counter()
    for row in rows:
        counts["movies" if row[0].endswith(".SFD") else row[0].split("/")[0], row[1]] += 1
        if row[1] not in ALIKE:
            print("\t".join(row))
    for (label, verdict), count in sorted(counts.items()):
        print("%s: %d %s" % (label, count, verdict))
    return 1 if any(row[1] not in ALIKE for row in rows) else 0


if __name__ == "__main__":
    sys.exit(main())
