#!/usr/bin/env python3
"""Host test of the row of config/p4rw_fixes.txt that gives a light's link in a clump its own offset (clump_light_test.c).

The functions come from the RenderWare library that the build mirrors (P3_P4RW_DECOMP), once with the row's old text and once with its new one:
the old text must fail and the new one must pass.

Run (from the repository root): python3 tools/p3/tests/clump_light_test.py --library DIR [--p4rw-fixes FILE]
Exit 0 = passes, 1 = a check failed.
"""
import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from fix_rows_test import ROOT, TESTS, rows

UNIT = "src/renderware/world/baclump.c"
FUNCTIONS = ("ClumpInitLightExt", "DestroyClumpLight", "func_003c0050", "RpLightGetClump", "RpClumpAddLight", "RpClumpRemoveLight")


def excerpt(source, declarations):
    parts = ["#define RpClumpForAllLights func_003c0050",
             re.search(r"^typedef struct RpClumpLightExt .*?^};\n", source, re.S | re.M).group(0),
             declarations,
             re.search(r"^#define _rpClumpLightListExtOffset .*\n", source, re.M).group(0)]
    parts += re.findall(r"^#define CLUMPLIGHTEXTFROM.*?[^\\]\n", source, re.S | re.M)
    for name in FUNCTIONS:
        parts.append(re.search(rf"^[^\n;*/#]*\*\s*{name}\s*\([^;{{]*?\)\n{{.*?^}}\n", source, re.S | re.M).group(0))
    return "\n".join(parts)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--library", type=Path, required=True)
    ap.add_argument("--p4rw-fixes", default=ROOT / "config/p4rw_fixes.txt")
    args = ap.parse_args()
    source = (args.library / UNIT).read_text(encoding="utf-8", errors="surrogateescape").replace("\r\n", "\n")
    [(old, new)] = [row for row in rows(args.p4rw_fixes, UNIT) if "_rpClumpLightExtOffset" in row[0]]
    assert source.count(old) == 1, "the row does not match once"
    results = {}
    for side, text in (("old", old), ("new", new)):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            (out / "clump.inc").write_text(excerpt(source, text))
            subprocess.run(["clang", "-m32", "-O1", f"-I{out}", str(TESTS / "clump_light_test.c"), "-o", str(out / "test")], check=True)
            print(f"{side} text of the row:", flush=True)
            results[side] = subprocess.run([str(out / "test")], timeout=100).returncode
    sys.exit(0 if results["old"] == 1 and results["new"] == 0 else 1)


if __name__ == "__main__":
    main()
