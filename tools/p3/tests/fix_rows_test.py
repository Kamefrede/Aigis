#!/usr/bin/env python3
"""Host tests of three text fixes against the text they replace, taken from the row files themselves:

  config/mirror_fixes.txt   H_ChkMem_RwMalloc tests the two debug sizes before the task's name (rwmalloc_sizes_test.c)
  config/mirror_fixes.txt   H_Malloc searches its table in one pass (h_malloc_scan_test.c)
  config/p4rw_fixes.txt     _rwFreeListAllocReal finds the first clear bit of an entry map by words and clz (freelist_scan_test.c)

Run (from the repository root): python3 tools/p3/tests/fix_rows_test.py [--mirror-fixes FILE] [--p4rw-fixes FILE]
Exit 0 = passes, 1 = a check failed.
"""
import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
TESTS = ROOT / "tools/p3/tests"


def rows(path, unit):
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        field = line.split("\t")
        if field[0] == unit:
            yield field[1].replace("\\n", "\n"), field[2].replace("\\n", "\n")


def rwmalloc(mirror_fixes, out):
    source = (ROOT / "decomp/src/h_chkmem.c").read_text(encoding="utf-8", errors="surrogateescape").replace("\r\n", "\n")
    function = re.search(r"^void\* H_ChkMem_RwMalloc\(.*?^}\n", source, re.S | re.M).group(0)
    fixed = function
    for old, new in rows(mirror_fixes, "src/h_chkmem.c"):
        fixed = fixed.replace(old, new)
    assert fixed != function, "no row changes H_ChkMem_RwMalloc"
    (out / "retail.inc").write_text(function.replace("H_ChkMem_RwMalloc", "retail_malloc"))
    (out / "port.inc").write_text(fixed.replace("H_ChkMem_RwMalloc", "port_malloc"))


def h_malloc(mirror_fixes, out):
    source = (ROOT / "decomp/src/Kernel/h_malloc.c").read_text(encoding="utf-8", errors="surrogateescape").replace("\r\n", "\n")
    fixed = source
    for old, new in rows(mirror_fixes, "src/Kernel/h_malloc.c"):
        assert fixed.count(old) == 1, "a row of h_malloc.c does not match once"
        fixed = fixed.replace(old, new)
    assert fixed != source, "no row changes h_malloc.c"
    for name, text in (("retail", source), ("port", fixed)):
        parts = [re.search(rf"^[^\n]*\b{f}\([^;]*?\)\n{{.*?^}}\n", text, re.S | re.M).group(0) for f in ("hHeapFindOverlap", "hHeapClaim", "H_Malloc")]
        (out / f"{name}.inc").write_text(re.sub(r"\b(hHeapFindOverlap|hHeapClaim|H_Malloc)\b", rf"{name}_\1", "\n".join(parts)))


def freelist(p4rw_fixes, out):
    found = [r for r in rows(p4rw_fixes, "src/renderware/plcore/bamemory.c")]
    assert len(found) == 2, "expected the two rows of _rwFreeListAllocReal"
    middle = """RwUInt8 *aligned;
        heap[i] = (RwUInt8)(heap[i] | mask);
        aligned = heap;
        freeEntry = aligned + (i << 3) + j;
    """
    for name, side in (("retail", 0), ("port", 1)):
        (out / f"{name}.inc").write_text(found[0][side] + middle + found[1][side])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mirror-fixes", default=ROOT / "config/mirror_fixes.txt")
    ap.add_argument("--p4rw-fixes", default=ROOT / "config/p4rw_fixes.txt")
    args = ap.parse_args()
    failed = False
    for test, prepare, table in (("rwmalloc_sizes_test", rwmalloc, args.mirror_fixes), ("h_malloc_scan_test", h_malloc, args.mirror_fixes),
                                 ("freelist_scan_test", freelist, args.p4rw_fixes)):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            prepare(table, out)
            subprocess.run(["clang", "-m32", "-O1", "-Wno-pointer-sign", f"-I{out}", str(TESTS / f"{test}.c"), "-o", str(out / test)], check=True)
            failed |= subprocess.run([str(out / test)], timeout=100).returncode != 0
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
