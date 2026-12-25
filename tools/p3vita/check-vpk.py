#!/usr/bin/env python3
"""Checks the package that tools/p3vita/release.sh makes for players:

    check-vpk.py VPK --title-id ABCD00001 --version 01.00 --commit SHA --sce-sys packaging/vita/sce_sys [--shaders]

The package holds the files a player needs and no other (--shaders: also the compiled shaders of pack-shaders.sh), param.sfo and VERSION.txt
name the release, the eboot is the commit's and has no debug information, the licence texts beside sce_sys are all in it, the pictures pass tools/p3vita/livearea/check-sce-sys.py, and no file
names a folder or the user of the machine that built it. Every problem is printed; the exit code is 1 when there is one.
"""
import argparse
import getpass
import re
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

PICTURES_CHECK = Path(__file__).resolve().parent / "livearea/check-sce-sys.py"
REQUIRED = ("eboot.bin", "VERSION.txt", "sce_sys/param.sfo", "sce_sys/icon0.png", "sce_sys/livearea/contents/bg.png",
            "sce_sys/livearea/contents/startup.png", "sce_sys/livearea/contents/template.xml")
OPTIONAL = "sce_sys/pic0.png"
SHADER = re.compile(r"shaders/[^/]+\.gxp")
# The stripped eboot is 17 MB, the one with debug information 27 MB.
EBOOT_BYTES = range(12 << 20, 22 << 20)


def local_paths(data):
    """The strings of `data` that name a folder or the user of this machine."""
    user, home = (re.escape(s.encode()) for s in (getpass.getuser(), str(Path.home())))
    local = re.compile(rb"/(?:home|Users)/\w|/root/|/mnt/|/\.cache/|/canon/(?:src|build)/|" + home + rb"/|\b" + user + rb"\b", re.IGNORECASE)
    return [s.decode() for s in re.findall(rb"[\x20-\x7e]{4,}", data) if local.search(s)]


def read_sfo(data):
    """The keys of a param.sfo: strings and integers."""
    magic, _, keys, values, count = struct.unpack_from("<4s4I", data)
    if magic != b"\0PSF":
        raise ValueError("not a param.sfo")
    out = {}
    for i in range(count):
        key, kind, length, _, value = struct.unpack_from("<HHIII", data, 20 + 16 * i)
        name = data[keys + key:data.index(b"\0", keys + key)].decode()
        raw = data[values + value:values + value + length]
        out[name] = int.from_bytes(raw, "little") if kind == 0x0404 else raw.rstrip(b"\0").decode()
    return out


def contents_problems(names, pic0, licences, shaders):
    expected = {*REQUIRED, *([OPTIONAL] if pic0 else []), *licences}
    packed = {n for n in names if shaders and SHADER.fullmatch(n)}
    yield from (f"{n} is missing" for n in sorted(expected - set(names)))
    yield from (f"{n} does not belong in the package" for n in sorted(set(names) - expected - packed))
    yield from (f"{n} is in the package twice" for n in sorted({n for n in names if names.count(n) > 1}))
    if shaders and not packed:
        yield "there are no compiled shaders"


def sfo_problems(data, title_id, version):
    try:
        sfo = read_sfo(data)
    except (ValueError, struct.error) as e:
        yield f"param.sfo cannot be read: {e}"
        return
    for key, want in (("TITLE_ID", title_id), ("APP_VER", version), ("VERSION", version), ("CATEGORY", "gd")):
        if sfo.get(key) != want:
            yield f"param.sfo has {key} {sfo.get(key)!r}, not {want!r}"


def eboot_problems(data, commit):
    if data[:4] != b"SCE\0":
        yield "eboot.bin is not a Vita executable"
    if len(data) not in EBOOT_BYTES:
        yield f"eboot.bin has {len(data)} bytes, outside {EBOOT_BYTES.start} to {EBOOT_BYTES.stop}: debug information, or a part is missing"
    # Also shows that the strings can be read, so that finding no local path means something.
    if commit.encode() not in data:
        yield f"eboot.bin does not name commit {commit}"
    if commit[:12].encode() + b"-dirty" in data:
        yield "eboot.bin was built from a tree with changes"


def picture_problems(files):
    with tempfile.TemporaryDirectory() as folder:
        for name, data in files.items():
            path = Path(folder, name)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        done = subprocess.run([sys.executable, PICTURES_CHECK, Path(folder, "sce_sys")], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if done.returncode:
        yield f"{PICTURES_CHECK.name} refuses the pictures:\n{done.stdout.rstrip()}"


def problems(vpk, args):
    with zipfile.ZipFile(vpk) as z:
        names = [i.filename for i in z.infolist() if not i.is_dir()]
        files = {n: z.read(n) for n in names}
    packaging = args.sce_sys.parent
    licences = [p.relative_to(packaging).as_posix() for p in (packaging / "licenses").rglob("*") if p.is_file()]
    if not licences:
        yield "the commit has no licence texts"
    yield from contents_problems(names, (args.sce_sys / "pic0.png").is_file(), licences, args.shaders)
    yield from (f"{n} is empty" for n, data in files.items() if not data)
    if "sce_sys/param.sfo" in files:
        yield from sfo_problems(files["sce_sys/param.sfo"], args.title_id, args.version)
    if "eboot.bin" in files:
        yield from eboot_problems(files["eboot.bin"], args.commit)
    stamp = files.get("VERSION.txt", b"").decode(errors="replace")
    if not re.search(rf"\b{re.escape(args.version)}\ncommit {args.commit[:12]}\n", stamp):
        yield f"VERSION.txt does not name version {args.version} and commit {args.commit[:12]}: {stamp!r}"
    pictures = {n: data for n, data in files.items() if n.startswith("sce_sys/") and n != "sce_sys/param.sfo"}
    for name in (*pictures, *(n for n in licences if n in files)):
        source, data = packaging / name, files[name]
        if source.is_file() and source.read_bytes() != data:
            yield f"{name} is not the commit's"
    yield from picture_problems(pictures)
    for name, data in files.items():
        leaks = local_paths(data)
        if leaks:
            yield f"{name} has {len(leaks)} strings that name this machine, such as {leaks[0][:160]!r}"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("vpk", type=Path)
    parser.add_argument("--title-id", required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--sce-sys", required=True, type=Path)
    parser.add_argument("--shaders", action="store_true")
    args = parser.parse_args()
    found = list(problems(args.vpk, args))
    for problem in found:
        print(f"check-vpk.py: {args.vpk.name}: {problem}", file=sys.stderr)
    if found:
        return 1
    print(f"{args.vpk.name}: the package is as expected ({args.vpk.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
