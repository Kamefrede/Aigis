#!/usr/bin/env python3
"""Text fixes of the mirrored P4 RenderWare library (config/p4rw_fixes.txt), applied after Izanagi's mirror and the literal retarget (cmake/p3/065-p4rw.cmake).

The library is the Persona 4 decomp's RenderWare units, read-only: where its C is wrong for the 64-bit host and right on i386 (a `void` function that retail returns a pointer
from: on i386 `eax` is the result either way, on x86-64 the compiler's result of a void function is whatever the caller's adapter made of it), the mirrored copy is
corrected here, and so is C whose port is too slow for a frame (an indirect call the port routes through an adapter where retail's target is known). One row per fix: `unit<TAB>old<TAB>new<TAB>reason[<TAB>count]` (`\n` in old/new is a newline); a row whose text is not found exactly `count` times
(default 1) fails the build: the pinned P4 decomp changed.

    p4rw_fixes.py --gen <build>/gen/p4rw --rows config/p4rw_fixes.txt
"""
import argparse
import sys
from pathlib import Path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--gen", required=True)
    ap.add_argument("--rows", required=True)
    a = ap.parse_args()
    root = Path(a.gen) / "decomp"
    by_unit = {}
    for n, line in enumerate(Path(a.rows).read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        f = line.split(chr(9))
        if len(f) < 4:
            sys.exit(f"{a.rows}:{n}: expected unit, old, new, reason")
        by_unit.setdefault(f[0], []).append((n, f[1].replace(chr(92) + "n", chr(10)), f[2].replace(chr(92) + "n", chr(10)), int(f[4]) if len(f) > 4 else 1))
    for unit, rows in by_unit.items():
        path = root / unit
        if not path.is_file():
            sys.exit(f"{a.rows}: {unit} is not in the mirror {root}")
        raw = path.read_bytes().decode("utf-8", errors="surrogateescape")
        crlf = "\r\n" in raw
        text = raw.replace("\r\n", "\n")
        for n, old, new, count in rows:
            if text.count(old) != count:
                sys.exit(f"{a.rows}:{n}: expected {count} match(es) of the old text in {unit}, found {text.count(old)} (the pinned P4 decomp changed?)")
            text = text.replace(old, new)
        path.write_bytes((text.replace("\n", "\r\n") if crlf else text).encode("utf-8", errors="surrogateescape"))
    print(f"p4rw_fixes: {sum(len(r) for r in by_unit.values())} fixes in {len(by_unit)} units")


if __name__ == "__main__":
    main()
