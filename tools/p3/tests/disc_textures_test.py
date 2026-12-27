#!/usr/bin/env python3
"""Every TMX and native texture of the disc through the port to what GXM is given (disc_textures_test.c), a line a file: same, or the differences.
    P3VITA_ISO=GAME.iso python3 tools/p3/tests/disc_textures_test.py > files.txt       needs gcc -m32 and VITASDK; exit 1 when one differs"""
import collections, os, re, struct, subprocess, sys, tempfile
from multiprocessing import Pool
import disc

SOUND_AND_FILM = ("ADX", "AFS", "SFD", "IRX", "BD", "HD", "SQ")
LAST = '#include "p4rw_raster.h"\nuint32_t test_last_level(const void *r) { return p4rw_slot_find(r)->lastLevel; }\n'


def build(out):
    sdk = os.environ.get("VITASDK", "/usr/local/vitasdk") + "/arm-vita-eabi/include"
    os.mkdir(out + "/sdk")
    for name in ("psp2", "psp2common", "vitasdk", "shacccg_ext.h"):
        os.symlink(sdk + "/" + name, out + "/sdk/" + name)
    open(out + "/last.c", "w").write(LAST)
    subprocess.run(["gcc", "-m32", "-no-pie", "-msse2", "-mfpmath=sse", "-std=gnu17", "-O2", "-w", "-D__ARM_NEON", "-D_GNU_SOURCE", "-Itools/p3vita/gxm-host",
                    "-isystem", out + "/sdk", "-Iinclude", "-Isrc/render", "-Isrc/render/packet", "-Isrc/render/gxm", "tools/p3/tests/disc_textures_test.c",
                    out + "/last.c", "src/render/p4rw_raster.c", "src/render/p4gl_native.c", "src/render/p4gl_nativetex.c", "src/render/gxm/png.c",
                    "tools/p3vita/gxm-host/fake.c", "-Wl,--unresolved-symbols=ignore-all", "-lm", "-lpthread", "-o", out + "/test"], check=True)


def textures(b):
    """(kind, what, bytes) of each texture in a file, found by its own header wherever it lies"""
    for m in re.finditer(rb"\x02\x00.{6}TMX0", b, re.S):
        o = m.start()
        size, (w, h, bits) = struct.unpack_from("<I", b, o + 4)[0], struct.unpack_from("<HHB", b, o + 18)
        if bits in (0, 1, 0x13, 0x14):
            yield 1, "tmx %dx%d %02x" % (w, h, bits), b[o:o + max(size, 64 + w * h * 4 if bits == 1 else 0)]
    for m in re.finditer(rb"\x01\0\0\0\x08\0\0\0.{4}PS2\0", b, re.S):
        q = m.start() + 20
        for _ in "nm":
            q += 12 + struct.unpack_from("<I", b, q + 4)[0]
        q += 12
        w, h, depth = struct.unpack_from("<3I", b, q + 12)
        yield 0, "native %dx%dx%d" % (w, h, depth), b[q:q + 88 + struct.unpack_from("<I", b, q + 80)[0]]


def run(job):
    test, volume, paths = job
    v, out = disc.cvm(disc.Disc(os.environ["P3VITA_ISO"]), volume), []
    for path in paths:
        found = list(textures(v.read(path)))
        if found:
            p = subprocess.run([test], input=b"".join(struct.pack("<II", k, len(b)) + b for k, _, b in found), capture_output=True)
            out.append((path, [f[1] for f in found], p.stdout.decode().splitlines(), p.returncode))
    return out


def main():
    totals, bad = collections.Counter(), 0
    with tempfile.TemporaryDirectory() as tmp, Pool(min(12, os.cpu_count())) as pool:
        build(tmp)
        jobs = []
        for volume in ("DATA", "BTL"):
            v, files = disc.cvm(disc.Disc(os.environ["P3VITA_ISO"]), volume), {}
            disc._walk(v, *v.root, "", files)
            paths = sorted((p for p in files if p.rsplit(".", 1)[-1] not in SOUND_AND_FILM), key=lambda p: v.find(p)[0])
            jobs += [(tmp + "/test", volume, paths[n:n + 60]) for n in range(0, len(paths), 60)]
        for path, kinds, lines, status in (row for rows in pool.imap(run, jobs) for row in rows):
            lines += [" no answer"] * (len(kinds) - len(lines))
            wrong = [k + l for k, l in zip(kinds, lines) if set(l.split()) != {"same"}]
            bad += bool(wrong or status)
            for k, l in zip(kinds, lines):
                totals[k.split()[0] + (" same" if set(l.split()) == {"same"} else " other")] += 1
            print(path, len(kinds), "; ".join(wrong) or "same")
    print("disc_textures_test: %s; %d files not the same" % (dict(totals), bad), file=sys.stderr)
    return bad != 0


if __name__ == "__main__":
    sys.exit(main())
