#!/usr/bin/env python3
"""Checks that tools/p3vita/check-vpk.py takes a good package and refuses each bad one, for its own reason:

    python3 tools/p3vita/check_vpk_test.py

The packages are made here, with a stand-in for check-sce-sys.py that refuses a picture that is not a PNG.
"""
import argparse
import getpass
import importlib.util
import struct
import sys
import tempfile
import warnings
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("check_vpk", HERE / "check-vpk.py")
check_vpk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check_vpk)

COMMIT = "0123456789abcdef0123456789abcdef01234567"
TITLE_ID, VERSION = "ABCD00001", "01.00"
PNG = b"\x89PNG\r\n\x1a\n"
PICTURES = {"icon0.png": PNG + b"icon", "livearea/contents/bg.png": PNG + b"bg", "livearea/contents/startup.png": PNG + b"startup",
            "livearea/contents/template.xml": b"<livearea/>"}
PICTURES_CHECK = """import pathlib, sys
bad = [p.name for p in pathlib.Path(sys.argv[1]).rglob("*.png") if not p.read_bytes().startswith(b"\\x89PNG")]
print("not a PNG:", bad)
sys.exit(bool(bad))
"""


def sfo(**keys):
    keys = dict(sorted(keys.items()))
    names = values = index = b""
    for name, text in keys.items():
        value = text.encode() + b"\0"
        index += struct.pack("<HHIII", len(names), 0x0204, len(value), len(value), len(values))
        names += name.encode() + b"\0"
        values += value
    start = 20 + len(index)
    return struct.pack("<4s4I", b"\0PSF", 0x101, start, start + len(names), len(keys)) + index + names + values


def eboot(extra=b"", size=17 << 20, commit=COMMIT):
    return (b"SCE\0" + commit.encode() + b"\0" + extra + b"\0").ljust(size, b"\0")


def param_sfo(**changes):
    return sfo(**{"TITLE_ID": TITLE_ID, "APP_VER": VERSION, "VERSION": VERSION, "CATEGORY": "gd", **changes})


GOOD = {"eboot.bin": eboot(), "VERSION.txt": f"Game {VERSION}\ncommit {COMMIT[:12]}\n".encode(), "sce_sys/param.sfo": param_sfo(),
        "licenses/MIT.txt": b"Permission is hereby granted", **{f"sce_sys/{n}": data for n, data in PICTURES.items()}}
SHADER = {"shaders/0011.gxp": b"GXP\0"}
USER = getpass.getuser().encode()

# name: (what differs from the good package, None for a file left out; with --shaders; what the check must say, "" when it must pass)
CASES = {
    "good": ({}, False, ""),
    "a help text's folder": ({"eboot.bin": eboot(b"drive_c/users/<you>/AppData")}, False, ""),
    "good with shaders": (SHADER, True, ""),
    "the plugin": ({"p3pmu.skprx": b"SCE\0"}, False, "p3pmu.skprx does not belong"),
    "a shader before pack-shaders.sh": (SHADER, False, "shaders/0011.gxp does not belong"),
    "no shader after it": ({}, True, "no compiled shaders"),
    "a stray file among the shaders": ({**SHADER, "shaders/x.txt": b"x"}, True, "shaders/x.txt does not belong"),
    "a picture the commit lacks": ({"sce_sys/pic0.png": PNG}, False, "sce_sys/pic0.png does not belong"),
    **{f"no {name}": ({name: None}, False, f"{name} is missing") for name in GOOD},
    "an empty file": ({"sce_sys/livearea/contents/template.xml": b""}, False, "template.xml is empty"),
    "another title ID": ({"sce_sys/param.sfo": param_sfo(TITLE_ID="P3VT00001")}, False, "TITLE_ID 'P3VT00001'"),
    "no version": ({"sce_sys/param.sfo": param_sfo(APP_VER="00.00")}, False, "APP_VER '00.00'"),
    "a broken param.sfo": ({"sce_sys/param.sfo": b"PSF"}, False, "cannot be read"),
    "VERSION.txt of another commit": ({"VERSION.txt": f"Game {VERSION}\ncommit ffffffffffff\n".encode()}, False, "VERSION.txt does not name"),
    "an eboot with debug information": ({"eboot.bin": eboot(size=27 << 20)}, False, "debug information"),
    "a cut eboot": ({"eboot.bin": eboot(size=1 << 20)}, False, "a part is missing"),
    "an eboot of another commit": ({"eboot.bin": eboot(commit="f" * 40)}, False, "does not name commit"),
    "an eboot of a dirty tree": ({"eboot.bin": eboot(COMMIT[:12].encode() + b"-dirty")}, False, "a tree with changes"),
    "not an executable": ({"eboot.bin": b"ELF\0" + eboot()[4:]}, False, "not a Vita executable"),
    "a path in the eboot": ({"eboot.bin": eboot(b"/home/someone/src/a.c")}, False, "eboot.bin has 1 strings"),
    "the user's name in the eboot": ({"eboot.bin": eboot(b"built by " + USER)}, False, "eboot.bin has 1 strings"),
    "a path in a picture": ({"sce_sys/icon0.png": PNG + b"tEXt/mnt/d/icon.png"}, False, "icon0.png has 1 strings"),
    "a picture that is not the commit's": ({"sce_sys/icon0.png": PNG + b"other"}, False, "icon0.png is not the commit's"),
    "a licence that is not the commit's": ({"licenses/MIT.txt": b"other"}, False, "licenses/MIT.txt is not the commit's"),
    "a licence the commit lacks": ({"licenses/GPL.txt": b"GPL"}, False, "licenses/GPL.txt does not belong"),
    "a picture the picture check refuses": ({"sce_sys/icon0.png": b"JFIF"}, False, "not a PNG"),
}


def main():
    fails = []
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        check_vpk.PICTURES_CHECK = root / "check-sce-sys.py"
        check_vpk.PICTURES_CHECK.write_text(PICTURES_CHECK)
        for name, data in PICTURES.items():
            path = root / "sce_sys" / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        licence = root / "licenses/MIT.txt"
        licence.parent.mkdir()
        licence.write_bytes(GOOD["licenses/MIT.txt"])
        vpk = root / "test.vpk"
        cases = {name: ([*{**GOOD, **changes}.items()], shaders, want) for name, (changes, shaders, want) in CASES.items()}
        cases["a file twice"] = ([*GOOD.items(), ("VERSION.txt", GOOD["VERSION.txt"])], False, "VERSION.txt is in the package twice")
        for name, (files, shaders, want) in cases.items():
            with warnings.catch_warnings(action="ignore"), zipfile.ZipFile(vpk, "w", zipfile.ZIP_DEFLATED, compresslevel=1) as z:
                for file, data in files:
                    if data is not None:
                        z.writestr(file, data)
            args = argparse.Namespace(title_id=TITLE_ID, version=VERSION, commit=COMMIT, sce_sys=root / "sce_sys", shaders=shaders)
            found = list(check_vpk.problems(vpk, args))
            shown = [p for p in found if want in p] if want else found
            right = bool(shown) == bool(want)
            print(f"{'ok  ' if right else 'FAIL'} {name}: {(shown or found or ['passes'])[0]}")
            if not right:
                fails.append(name)
    print(f"check_vpk_test: {len(cases)} packages, {len(fails)} wrong")
    return bool(fails)


if __name__ == "__main__":
    sys.exit(main())
