#!/usr/bin/env python3
"""Indirect calls (a function pointer, a callback field, a table slot) whose C argument list is shorter than what retail's `jalr` hands the callee (class 10 for calls whose target is not a name).

On MIPS a call with fewer arguments than the callee reads finds the caller's registers in place, and a callback's caller usually hands on the a0/a1 it was entered with
(`lw v0,0x14(a1); lw v0,0x18(v0); jalr v0` after the manager's own (context, node)). The decomp spells such a call from the registers it saw DEFINED before the `jalr`, so an argument that
is only passed on, never written, is missing from the C call: `nmContextManager(ctx)->itemExitCallback();` (the Velvet Room's first fusion crashed on it) and four `NmCallback` casts.
On i386 a K&R `()` pointer pushes exactly the arguments written and the target reads stack that nobody set. `audit_callview` and `audit_arity` look at calls with a NAME (a definition to compare
with); this looks at the calls without one, from the retail side: for every function of the mirror that has indirect calls, each retail `jalr` of that function and which of a0..a3 it leaves
(def = written in the function, ent = the function's own incoming value, both, none), against the C calls of the same function.

  MORE    a retail `jalr` has a defined / incoming a<k> beyond the arguments the C call passes (the count of the C call is the K&R argument count; a prototyped pointer type is checked by
          the compiler, so only the calls whose pointer type has no parameter list or whose parameter list is shorter are listed)
          verdict per call: `ent` (the missing register is the function's own incoming argument: a pass-through), `def` (retail writes it before the call), `both`

    python tools/p3/audit_indirect.py --abi <build>/abi --elf SLUS_216.21 [--all] [--tsv out.tsv]

By default only calls whose pointer type is unprototyped (`()`) are listed; --all adds every indirect call whose C argument count is below a retail jalr's defined count.
The target of a callback is not known here: a finding is a candidate, read the targets' retail asm (asmf.py) for the register before acting on it."""
import argparse
import collections
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import abi_lib as L  # noqa: E402


def jalr_sites(RC, addr):
    """[{pc, ints: {k: state}}] of every `jalr` of the retail function at addr"""
    M = RC.M
    fn = RC.fn(addr)
    out = []
    reach = None
    for k, i in enumerate(fn.ins):
        if i.mn != "jalr":
            continue
        if reach is None:
            reach = RC.tr.reaching(fn)
        # the register state at the jalr itself (the delay slot may still write an argument register: `jalr v0; move a0, s0`), so take the state after the delay slot
        st = reach[k + 1] if k + 1 < len(reach) and reach[k + 1] is not None else (reach[k] or {})
        ints = {}
        for idx, r in enumerate(M.ARG_INT):
            d = st.get(r, frozenset())
            ints[idx] = "none" if not d else "ent" if d == {-1} else "both" if -1 in d else "def"
        out.append({"pc": i.pc, "ints": ints})
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--abi", required=True)
    ap.add_argument("--decomp", default=None)
    ap.add_argument("--elf", required=True)
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--tsv", default="")
    a = ap.parse_args()
    F = L.Facts(a.abi, a.decomp)
    RC = L.RetailCalls(a.elf)
    by_fn = collections.defaultdict(list)
    for c in F.calls:
        if c["indirect"] and c.get("ina"):
            by_fn[int(c["ina"], 16)].append(c)
    rows = []
    for addr, calls in sorted(by_fn.items()):
        try:
            sites = jalr_sites(RC, addr)
        except Exception as e:                # a function the reader cannot cut
            print("# %08x: %s" % (addr, e), file=sys.stderr)
            continue
        if not sites:
            continue
        for c in calls:
            knr = c["proto"] is False or not c.get("ncallee")
            if not knr and not a.all:
                continue
            n = len([x for x in c["args"] if x[0] not in ("f", "d")])
            npar = c.get("ncallee") or 0
            have = max(n, npar if not knr else 0)
            miss = []
            for s in sites:
                m = []
                for k in range(have, 4):
                    st = s["ints"][k]
                    if st != "none":
                        m.append("a%d:%s" % (k, st))
                    else:
                        break               # a gap ends the run: a2 defined with a1 untouched-and-undefined is a different register's leftover
                if m:
                    miss.append("%06x[%s]" % (s["pc"] & 0xFFFFFF, ",".join(m)))
            if miss:
                rows.append((addr, c, n, miss, len(sites)))
    out = open(a.tsv, "w") if a.tsv else None
    print("audit_indirect: %d indirect calls with retail registers beyond their arguments" % len(rows))
    for addr, c, n, miss, ns in rows:
        line = "MORE %08x %-34s %s:%d args=%d callee=%s retail jalr x%d: %s" % (addr, c["in"], F.short(c["file"]), c["line"], n, c["text"][:70].replace("\n", " "), ns, " ".join(miss))
        print(line)
        if out:
            out.write(line + "\n")


if __name__ == "__main__":
    main()
