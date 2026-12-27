#!/usr/bin/env python3
"""Every native and TMX texture of the disc through the port to what GXM and GL are given (disc_textures_test.c): a line for each file with a difference.

    P3VITA_ISO=GAME.iso python3 tools/p3/tests/disc_textures_test.py [--files DIR] [--units UNITS.tsv] [--broken]

It needs gcc -m32 and VITASDK, and exits with 1 when a texture differs.
    --files DIR   the disc's files, as DIR/DATA/... and DIR/BTL/..., instead of P3VITA_ISO
    --units TSV   sweep-list.py --kind picture's output: the totals by its groups too
    --broken      each of BROKEN, one wrong thing in the port or in the decoder, must fail on a few files instead"""
import argparse, collections, os, re, shutil, struct, subprocess, sys, tempfile
from multiprocessing import Pool
from pathlib import Path
import disc

SOUND_AND_FILM = ("ADX", "AFS", "SFD", "IRX", "BD", "HD", "SQ")
LAST = '#include "p4rw_raster.h"\nuint32_t test_last_level(const void *r) { return p4rw_slot_find(r)->lastLevel; }\n'


GL = '#define p4gl_raster_upload unused_upload /* the test asks for the texels itself */\n#include "p4gl_raster.c"\nvoid test_gl_rgba(const P4RwRaster *r, const uint8_t *from, uint8_t *to) { uint8_t lo, hi; convertToRgba8(r, from, to, &lo, &hi); }\n'
TYPES = """#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;
#define TYPES_H
#define K_Assert(file, line) abort()
#define NULL ((void *)0)
#include "tmx.h"
typedef struct HSfdImage { u32 type, width, height, depth, stride; u8 *pixels, *palette; } HSfdImage;
extern HSfdImage *func_004cbe00(u32, u32, u32); extern void func_004cbf20(HSfdImage *);
extern void *RwRasterCreate(s32, s32, s32, u32), *func_004ce200(void *, u8, s32), *func_004cdf30(void *, s32), *func_004cde00(void *), *func_004cde40(void *);
static void tmxCopyViaScratchpad(void *to, const void *from, u32 size) { memcpy(to, from, size & ~15u); }
"""
BROKEN = (  # name, file, text, what replaces it
    ("32-bit alpha doubled as it is read", "src/render/p4gl_native.c", "    return r->stride >= r->width * 4 && p4gl_nativetex_decode_ct32(data, (uint32_t)size, level, r->width, r->height, pixels);",
     "    const int ok = p4gl_nativetex_decode_ct32(data, (uint32_t)size, level, r->width, r->height, pixels);\n"
     "    for (int32_t i = 3; i < r->width * r->height * 4; i += 4) pixels[i] = pixels[i] >= 128 ? 255 : pixels[i] * 2;\n    return ok;"),
    ("no doubling on the Vita", "src/render/gxm/gxm.c", "(a >= 128u ? 255u : a * 2u) << 24", "a << 24"),
    ("no 24 bits on the Vita", "src/render/gxm/gxm.c", "r->depth == 24 &&", "0 &&"),
    ("no doubling on GL", "src/render/p4gl_raster.c", "o[3] = opaque128(row[4 * (size_t)x + 3]);", "o[3] = row[4 * (size_t)x + 3];"),
    ("an image's alpha not halved", "src/render/p4gl_image.c", "c[3] = rasterAlpha(c[3]);", ""),
    ("a palette in index order", "src/render/p4gl_native.c", "kind >= 2 && depth == 8", "0"),
    ("the wrong level", "src/render/p4gl_native.c", "p4gl_nativetex_decode(data, (uint32_t)size, level,", "p4gl_nativetex_decode(data, (uint32_t)size, 0,"),
    ("nibbles swapped", "src/render/p4gl_native.c", "(row[x] | row[x + 1] << 4)", "(row[x] << 4 | row[x + 1])"),
    ("the decoder without PSMT8's column swap", "tools/p3/tests/disc_textures_test.c", "const uint32_t i = (x & 15) ^ (((y >> 1) ^ (y >> 2)) & 1) * 4;", "const uint32_t i = x & 15;"),
    ("the decoder without PSMT4's column swap", "tools/p3/tests/disc_textures_test.c", "const uint32_t i = (x & 7) ^ (((y >> 1) ^ (y >> 2)) & 1) * 4;", "const uint32_t i = x & 7;"),
)


def function(path, name):
    text = open(path).read()
    return re.search(r"^[^\n;#/ ][^\n;]*\b%s\([^;{]*\)\n\{.*?^\}\n" % name, text, re.S | re.M).group(0)


def build(out, change=None):
    sdk = os.environ.get("VITASDK", "/usr/local/vitasdk") + "/arm-vita-eabi/include"
    os.makedirs(out + "/sdk")
    for name in ("psp2", "psp2common", "vitasdk", "shacccg_ext.h"):
        os.symlink(sdk + "/" + name, out + "/sdk/" + name)
    root = "."
    if change is not None:
        root = out + "/tree"
        shutil.copytree("src", root + "/src")
        os.makedirs(root + "/tools/p3/tests")
        shutil.copy("tools/p3/tests/disc_textures_test.c", root + "/tools/p3/tests")
        name, path, old, new = change
        text = open(root + "/" + path).read()
        assert old in text, "not applied: " + name
        open(root + "/" + path, "w").write(text.replace(old, new, 1))
    for name, text in (("last.c", LAST), ("gl.c", GL)):
        open(out + "/" + name, "w").write(text)
    sound = [function("decomp/src/h_sndcom.c", "tmx" + n) for n in ("ConvertRgba32", "ConvertRgb24", "ConvertRgb555", "UnpackNibbles", "ConvertPalette", "SwizzlePalette8")]
    open(out + "/game.c", "w").write(TYPES + "".join(sound) + function("overrides/0010e0d0.c", "tmxDecodeStream") + function("decomp/src/uttmx.c", "uttmxCreateRasterFromTmx"))
    r = root + "/src/render/"
    subprocess.run(["gcc", "-m32", "-static", "-msse2", "-mfpmath=sse", "-std=gnu17", "-O2", "-w", "-D__ARM_NEON", "-D_GNU_SOURCE", "-Itools/p3vita/gxm-host",
                    "-isystem", out + "/sdk", "-Iinclude", "-I" + r, "-I" + r + "packet", "-I" + r + "gxm", "-iquote", "decomp/include",
                    root + "/tools/p3/tests/disc_textures_test.c", out + "/last.c", out + "/gl.c", out + "/game.c", r + "p4rw_raster.c", r + "p4gl_native.c",
                    r + "p4gl_nativetex.c", r + "p4gl_image.c", r + "gxm/png.c", "tools/p3vita/gxm-host/fake.c", "-Wl,--unresolved-symbols=ignore-all", "-lm",
                    "-lpthread", "-o", out + "/test"], check=True)


def textures(b):
    """(kind, what, bytes) of each texture in a file, found by its own header wherever it lies; a TMX twice, for its two loaders, and one of 24 bits for the panels' too"""
    for m in re.finditer(rb"\x02\x00.{6}TMX0", b, re.S):
        o = m.start()
        size, (palettes, half, w, h, bits) = struct.unpack_from("<I", b, o + 4)[0], struct.unpack_from("<BBHHB", b, o + 16)
        if bits not in (0, 1, 0x13, 0x14, 0x1b, 0x24, 0x2c) or half not in (0, 2, 10) or not 0 < w <= 1024 or not 0 < h <= 1024:
            yield None, "tmx not read: %dx%d %02x" % (w, h, bits), b""
            continue
        what = "tmx %dx%dx%d%s" % (w, h, {0: 32, 1: 24, 0x13: 8, 0x1b: 8}.get(bits, 4), " 16-bit palette" if half and palettes else "")
        body = b[o:o + max(size, 64 + w * h * 4 if bits == 1 else 0)]
        yield 1, what, body
        yield 2, "image of " + what, body
        if bits == 1:
            yield 3, "panel's " + what, body
    for m in re.finditer(rb"\x01\0\0\0\x08\0\0\0.{4}PS2\0", b, re.S):
        q = m.start() + 20
        for _ in "nm":
            q += 12 + struct.unpack_from("<I", b, q + 4)[0]
        q += 12
        w, h, depth = struct.unpack_from("<3I", b, q + 12)
        yield 0, "native %dx%dx%d" % (w, h, depth), b[q:q + 88 + struct.unpack_from("<I", b, q + 80)[0]]


def made_up():
    """Two native textures of 32 bits with every alpha, one of them with a second level, and the same texels as a TMX"""
    def native(levels):
        gif = b""
        for w, px in levels:
            gif += struct.pack("<16I", 3, 0x10000000, 0xe, 0, 0, 0, 0x51, 0, w, w, 0x52, 0, 0, 0, 0x53, 0) + struct.pack("<4I", len(px) // 16, 0x08000000, 0, 0) + px
        w = levels[0][0]
        head = struct.pack("<16I", w, w, 32, 0x20504 | (0x8000 if len(levels) > 1 else 0), 0, 0, 0, len(levels) - 1 << 2, 0, 0, 0, 0, len(gif), 0, 0, 0)
        return struct.pack("<3I", 1, 64, 0x1c02000a) + head + struct.pack("<3I", 1, len(gif), 0x1c02000a) + gif
    big = b"".join(bytes((i, 255 - i, i * 7 % 256, i)) for i in range(256))
    yield 0, "native made up", native([(16, big)])
    yield 0, "native made up, 2 levels", native([(16, big), (8, big[1::2][:128] + big[:128])])
    tmx = struct.pack("<BBHI4sIBBHHB41x", 2, 0, 0, 64 + len(big), b"TMX0", 0, 0, 0, 16, 16, 0) + big
    yield 1, "tmx made up", tmx
    yield 2, "image of tmx made up", tmx


def answers(test, found):
    """what the C program says of each texture"""
    found = [f for f in found if f[0] is not None]
    p = subprocess.run([test], input=b"".join(struct.pack("<II", k, len(b)) + b for k, _, b in found), capture_output=True)
    lines = p.stdout.decode().splitlines()
    return [(f[1], (lines[n].split() if n < len(lines) else []) or ["no answer"]) for n, f in enumerate(found)]


def run(job):
    test, folder, volume, paths = job
    if folder is None:
        v = disc.cvm(disc.Disc(os.environ["P3VITA_ISO"]), volume)
    out = []
    for path in paths:
        found = list(textures(open("%s/%s/%s" % (folder, volume, path), "rb").read() if folder else v.read(path)))
        out.append((path, answers(test, found), [f[1] for f in found if f[0] is None]))
    return out


def files_of(folder):
    """(volume, its paths in the order they lie on the disc)"""
    for volume in ("DATA", "BTL"):
        if folder:
            root = Path(folder, volume)
            paths = sorted(str(p.relative_to(root)) for p in root.rglob("*") if p.is_file())
        else:
            v, files = disc.cvm(disc.Disc(os.environ["P3VITA_ISO"]), volume), {}
            disc._walk(v, *v.root, "", files)
            paths = sorted(files, key=lambda p: v.find(p)[0])
        yield volume, [p.lstrip("/") for p in paths if p.rsplit(".", 1)[-1] not in SOUND_AND_FILM]


def kind_of(what):
    size = re.search(r"\d+x\d+x(\d+)", what)
    return what[:size.start()] + size.group(1) + " bits" + what[size.end():] if size else what


def table(title, totals):
    print("%s\tsame\tother" % title)
    for name in sorted({n for n, _ in totals}):
        print("%s\t%d\t%d" % (name, totals[name, True], totals[name, False]))


def broken(folder):
    failed = 0
    few = [(volume, [p for p in paths if re.search(r"SKILL/036\.BED|MODEL/NPC/N0160|CARD/PB\.BIN|EVENT/E140/E144_001\.PM1", p)]) for volume, paths in files_of(folder)]
    for change in (None, *BROKEN):
        with tempfile.TemporaryDirectory() as tmp:
            build(tmp + "/b", change)
            rows = answers(tmp + "/b/test", made_up()) + [a for f in few for _, row, _ in run((tmp + "/b/test", folder, *f)) for a in row]
        wrong = sum(set(a) != {"same"} for _, a in rows)
        good = (wrong == 0) == (change is None)
        failed += not good
        print("%s: %s: %d of %d differ" % ("ok" if good else "FAILED", change[0] if change else "as it is", wrong, len(rows)))
    return failed != 0


def main():
    args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    args.add_argument("--files")
    args.add_argument("--units")
    args.add_argument("--broken", action="store_true")
    args = args.parse_args()
    if args.broken:
        return broken(args.files)
    units = {}
    if args.units:
        for line in open(args.units).read().splitlines()[1:]:
            kind, name, _, _, group, _ = (line.split("\t") + [""] * 6)[:6]
            if kind == "picture":
                units[name] = group
    totals, groups, unread, files, bad = collections.Counter(), collections.Counter(), collections.Counter(), 0, 0
    with tempfile.TemporaryDirectory() as tmp, Pool(min(12, os.cpu_count())) as pool:
        build(tmp + "/b")
        test = tmp + "/b/test"
        jobs = [(test, args.files, volume, paths[n:n + 60]) for volume, paths in files_of(args.files) for n in range(0, len(paths), 60)]
        for path, rows, skipped in [("made up", answers(test, made_up()), [])] + [row for rows in pool.imap(run, jobs) for row in rows]:
            wrong = [what + " " + " ".join(a) for what, a in rows if set(a) != {"same"}]
            files += bool(rows)
            bad += bool(wrong)
            unread.update(skipped)
            for what, a in rows:
                totals[kind_of(what), set(a) == {"same"}] += 1
                group = units.get(path.rsplit(".", 1)[0].lower())
                if group:
                    groups[group, set(a) == {"same"}] += 1
            if wrong:
                print(path, len(rows), "; ".join(wrong))
    table("kind", totals)
    if units:
        table("group", groups)
        print("groups with no texture found: %s" % ", ".join(sorted(set(units.values()) - {g for g, _ in groups})))
    print("disc_textures_test: %d textures of %d files, %d files with a difference; headers not read: %s" % (sum(totals.values()), files, bad, dict(unread)), file=sys.stderr)
    return bad != 0


if __name__ == "__main__":
    sys.exit(main())
