#!/usr/bin/env python3
"""Compare the restricted Luau profile's transcripts across targets (docs/p3/MODAPI-SCRIPT.md "Proof").

  python3 tools/p3/luau/compare.py OUT_DIR... [--golden DIR] [--bless]

Every OUT_DIR is a build.sh/run.sh output directory (units.txt, scripts.txt, corpus.txt, vmcorpus.txt, fpdirty.txt).
Lines starting with "raw " (raw NaN bits: informative, CPU-dependent, never observable in the profile) are ignored.
Every remaining byte must equal the golden transcript (tools/p3/tests/p3script/golden/<name>.txt) and therefore every
other target. --bless writes the golden files from the first OUT_DIR. Exit 0 = all identical.
"""
import argparse
import hashlib
import os
import sys

NAMES = ["units", "scripts", "corpus", "vmcorpus", "fpdirty"]


def canon(path):
    with open(path, "rb") as f:
        data = f.read()
    return b"".join(line for line in data.splitlines(keepends=True) if not line.startswith(b"raw "))


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument("outs", nargs="+")
    ap.add_argument("--golden", default=os.path.join(here, "..", "tests", "p3script", "golden"))
    ap.add_argument("--bless", action="store_true")
    a = ap.parse_args()
    if a.bless:
        os.makedirs(a.golden, exist_ok=True)
        for n in NAMES:
            with open(os.path.join(a.golden, n + ".txt"), "wb") as f:
                f.write(canon(os.path.join(a.outs[0], n + ".txt")))
    bad = 0
    for n in NAMES:
        gold = canon(os.path.join(a.golden, n + ".txt"))
        for out in a.outs:
            p = os.path.join(out, n + ".txt")
            if not os.path.exists(p):
                print(f"MISSING {p}")
                bad += 1
                continue
            got = canon(p)
            same = got == gold
            print(f"{'same' if same else 'DIFF'} {n:9s} {hashlib.sha256(got).hexdigest()[:16]} {out}")
            if not same:
                bad += 1
                gl, ol = gold.splitlines(), got.splitlines()
                for i in range(max(len(gl), len(ol))):
                    g = gl[i] if i < len(gl) else b"<end>"
                    o = ol[i] if i < len(ol) else b"<end>"
                    if g != o:
                        print(f"  first difference at line {i + 1}:\n    golden: {g[:200]!r}\n    target: {o[:200]!r}")
                        break
        if any(b"RESULT FAIL" in canon(os.path.join(o, n + ".txt")) for o in a.outs if os.path.exists(os.path.join(o, n + ".txt"))):
            print(f"FAIL {n}: a target reported RESULT FAIL")
            bad += 1
    print("COMPARE PASS" if bad == 0 else f"COMPARE FAIL ({bad})")
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
