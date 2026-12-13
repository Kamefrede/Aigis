#!/usr/bin/env python3
"""Calls that pass fewer arguments than the retail callee reads, with what retail does at the call site (the classes: calls without the instance argument in a0, pass-through
parameters dropped).

The decomp spells `callee();` where retail leaves the caller's own `a0` in place (`evtMessageWindowClose(window)` called `FUN_0039f350()` = `evtMessageWindowResetTyped` with the window still in `a0`, until the decomp spelled the argument at gate 601): on MIPS the
callee finds its argument, on the host it reads a stack word that nothing wrote. tools/p3/call_arity_audit.py lists the calls with fewer arguments than the *definition*
takes; this one compares with the *retail callee* (tools/p3/data/retail_sigs.tsv: the argument registers its instructions read) and then reads the retail call site of the
retail caller (`--elf`): for every register the call leaves out, does the retail caller hand on its own incoming value (PASS: the decomp dropped a pass-through: fix the call),
compute the value before the call (DEF: the decomp lost the argument: read the asm), or leave a clobbered register (NONE: the callee does not really read it)?

    python tools/p3/audit_arity.py --abi <build>/abi --elf SLUS_216.21 [--verdict PASS,DEF] [--tsv out.tsv]
"""
import argparse
import collections
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import abi_lib as L  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--abi", required=True)
    ap.add_argument("--decomp", default=None)
    ap.add_argument("--elf", required=True)
    ap.add_argument("--verdict", default="")
    ap.add_argument("--unit-kind", default="mirror")
    ap.add_argument("--tsv", default="")
    a = ap.parse_args()
    F = L.Facts(a.abi, a.decomp)
    RS = L.load_retail()
    RC = L.RetailCalls(a.elf)
    kinds = set(a.unit_kind.split(","))
    want = set(a.verdict.split(",")) if a.verdict else None
    rows = []
    seen = set()
    for c in F.calls:
        if c["ukind"] not in kinds or c["a"] is None or not c.get("ina") or c["a"] not in RS:
            continue
        r = RS[c["a"]]
        if c.get("variadic"):
            continue
        sret = 1 if (c.get("res") or "v")[0] == "s" else 0       # a struct returned by value: retail's hidden pointer is the first integer argument
        if r["ni"] - sret >= 8 or r["ni"] == 0 and r["nf"] == 0:
            continue
        pi = sret + len([x for x in c["args"] if x[0] not in ("f", "d")])
        pf = len([x for x in c["args"] if x[0] in ("f", "d")])
        pw = sum(1 for x in c["args"] if x[0] in ("q", "d"))
        if c["callee"] and (c["callee"].startswith(("FUN_00523ac8", "func_00523ac8")) or c.get("variadic")):
            continue
        if pi >= r["ni"] and pf >= r["nf"]:
            continue
        key = (c["file"], c["line"], c["callee"], c["text"])
        if key in seen:
            continue
        seen.add(key)
        caller = int(c["ina"], 16)
        sites = RC.sites(caller, c["a"])
        if not sites:
            rows.append(("NOSITE", c, r, pi, pf, ""))
            continue
        verdicts = set()
        detail = []
        for st in sites:
            miss = [("a%d" % i, st["ints"][i]) for i in range(pi, min(r["ni"], 4))] + [("f%d" % i, st["flts"][i]) for i in range(pf, min(r["nf"], 8))]
            detail.append(",".join("%s=%s" % m for m in miss))
            states = {s for _, s in miss}
            verdicts.add("PASS" if states <= {"ent", "none"} and "ent" in states else "DEF" if "def" in states or "both" in states else "NONE")
        v = "PASS" if verdicts == {"PASS"} else "DEF" if "DEF" in verdicts else "MIXED" if len(verdicts) > 1 else next(iter(verdicts))
        rows.append((v, c, r, pi, pf, "|".join(sorted(set(detail)))))
    cnt = collections.Counter(x[0] for x in rows)
    print("arity: %d calls pass fewer arguments than the retail callee reads: %s" % (len(rows), dict(cnt)))
    out = open(a.tsv, "w") if a.tsv else None
    for v, c, r, pi, pf, detail in sorted(rows, key=lambda x: (x[0], x[1]["file"], x[1]["line"])):
        if want and v not in want:
            continue
        line = "%-6s %s:%d in %s (%s) calls %s %08x retail ni=%d nf=%d pushed i=%d f=%d  %s | %s" % (
            v, F.short(c["file"]), c["line"], c["in"], c["ina"], c["callee"], c["a"], r["ni"], r["nf"], pi, pf, detail, c["text"].replace("\n", " ")[:90])
        print(line)
        if out:
            out.write(line + "\n")


if __name__ == "__main__":
    main()
