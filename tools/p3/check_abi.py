#!/usr/bin/env python3
"""Cheap ABI checks of the port's own translations and of the generated mirror (run by the build next to check_literals.py; no executable and no clang needed).

The deep audits (tools/p3/audit_*.py, docs/p3/bug-classes.md) read clang's AST and the retail executable. These need neither, and each is a class that crashed the game:

  override-shape   a function that overrides/*.c defines at a retail address takes fewer integer arguments, a different number of float arguments or leaves another result class than
                   the retail instructions read (tools/p3/data/retail_sigs.tsv, written by tools/p3/retail_sigs.py). The generated overrides cannot differ (they are derived from the same
                   registers); a hand-written or carried override (Izanagi's P4 twin) can: `FldShadowSetup(f32, ptr)` against a callee that reads (ptr, f32).
  table-call       `table[kind].slot();` with no arguments in the mirror: retail leaves the instance in a0 (row 65 of docs/p3/M3-REPORT.md); on i386 K&R `code` slots push nothing.
  indirect-call    the same class beyond `g<Table>[i].slot()` (tools/p3/callshape.py): a call with NO arguments through any pointer declared with an empty parameter list (`s32 (*cb)();`, `typedef int (*NmCallback)();`
                   and the members / variables declared with it): `nmContextManager(ctx)->itemExitCallback();`, the `((NmCallback)node->params[k])()` casts, `callbacks[step]()`. Retail's `jalr` keeps the
                   manager's a0/a1 and the callee reads them; on the host nothing is pushed. A pointer declared `(void)` is not matched.
  call-order       a retail address declared with a float before an integer where its definition has it after (tools/p3/callshape.py; the compile-free reading of audit_callview ORDER against the committed ABI
                   table tools/p3/data/callee_arity.tsv and the mirror's own definitions): `FUN_004c31b0(180.0f, &matrix, &axis, 0)` for RwMatrixRotate(matrix, axis, angle, combine) gave the angle's bits to
                   the matrix pointer (the Velvet Room's first fusion). Only a spelling that the unit calls is a finding.
  call-count       a call (K&R or through a shorter prototype) that passes fewer arguments than the definition declares and retail reads (callee_arity.tsv, retail_sigs.tsv `ni`): the callee reads stack
                   nobody wrote (`btlCameraUpdateStateSkillReciteP();` for `(BtlCamera *camera)`: retail's thunk hands its own a0 on).
  sret             a prototype that returns a struct by value for a function an override defines with an explicit first pointer (row 71): the callee pops the hidden pointer.
  varargs-count    a printf/sprintf call of the mirror whose literal format has more conversions than the call has arguments (`sprintf(buffer, "%d")`: the value retail leaves in a2 is
                   not there on the host; the Velvet Room said `create Personas up to level 1681031168!`). A format that is a NAME (`sprintf(text, sSflPselNumberFormat)`, the Persona-select
                   page counts: class 27) is judged by config/printf_formats.tsv (`name<TAB>conversions`: numbers only, written by tools/p3/audit_nofmt.py --tsv from the decomp's
                   strings and the retail executable); a call with fewer arguments than that is a finding keyed `<file>:<name>`
  u64-param        an override or native signature with a 64-bit integer parameter where retail reads that register as a 32-bit value (retail_sigs `wide`).
  narrow-return    a function of the mirror defined with a u8/s8/u16/s16/bool result that a wider reader can reach: a retail data table holds its address (the AI condition table,
                   config/retail_fnptr_words.txt), the C text takes its address, or a declaration says `s32`/`u32`/`int`: on the host only %al/%ax is set, the rest of %eax is stale
                   (btlCond_MYMP: the party AI took another branch on i386 than on x64). The mirror pass tools/p3_narrow.py widens those definitions; a finding here is one it missed.

A finding is accepted by a row of config/abi_ledger.tsv (`<check> <key> <reason>`); a row that no longer matches anything is reported as stale. `--strict` fails on stale rows too.

    python tools/p3/check_abi.py [--root DIR] [--mirror <build>/gen/decomp] [--strict]
"""
import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools"))
LEDGER = "config/abi_ledger.tsv"
FORMATS = "config/printf_formats.tsv"
SIGS = "tools/p3/data/retail_sigs.tsv"
DEF_RE = re.compile(r"^(?P<ret>[A-Za-z_][\w \t\*]*?)[ \t]+(?P<star>\*?)(?P<name>func_(?P<addr>[0-9a-f]{8}))\((?P<params>[^;{}]*?)\)[ \t]*\r?\n?\{", re.M)
TABLE_CALL_RE = re.compile(r"\b(g[A-Z]\w*)\[[^\]\n]*\]\.(\w+)\(\)")


def load_sigs(root):
    sigs = {}
    p = root / SIGS
    if not p.is_file():
        return sigs
    for line in p.read_text().splitlines():
        if line.startswith(("#", "addr")):
            continue
        f = line.split("\t")
        sigs[int(f[0], 16)] = dict(ni=int(f[2]), nf=int(f[3]), wide=int(f[5]), ret=f[6], rv=int(f[7]), rf=int(f[8]), rsrc=f[12] if len(f) > 12 else "")
    return sigs


def kinds(plist):
    plist = plist.strip()
    if plist in ("", "void"):
        return []
    out = []
    for p in plist.split(","):
        p = p.strip()
        if "*" in p:
            out.append("p")
        elif re.search(r"\b(float|f32)\b", p):
            out.append("f")
        elif re.search(r"\b(double|f64)\b", p):
            out.append("d")
        elif re.search(r"\b(u64|s64|uint64_t|int64_t|long long|unsigned long long)\b", p):
            out.append("q")
        else:
            out.append("i")
    return out


def override_findings(root, sigs):
    found = []
    for path in sorted((root / "overrides").glob("*.c")):
        text = path.read_text(encoding="utf-8", errors="replace")
        if "Generated by tools/p3/mips2c_ee.py" in text:
            continue                       # derived from the same registers
        for m in DEF_RE.finditer(text):
            addr = int(m["addr"], 16)
            r = sigs.get(addr)
            if r is None:
                continue
            ks = kinds(m["params"])
            nint = sum(2 if k == "q" else 1 for k in ks if k not in ("f", "d"))
            nfl = sum(1 for k in ks if k in ("f", "d"))
            ret = m["ret"].strip().split()[-1] if m["ret"].strip() else "int"
            rk = "v" if ret == "void" and not m["star"] and "*" not in m["ret"] else "f" if ret in ("float", "f32") else "i"
            key = "%s:%08x" % (path.name, addr)
            if nfl != r["nf"] and r["nf"] <= 4:
                found.append(("override-shape", key, "%d float parameters, retail reads %d" % (nfl, r["nf"])))
            if nint < min(r["ni"], 4) and "..." not in m["params"]:
                found.append(("override-shape", key, "%d integer parameters, retail reads %d" % (nint, r["ni"])))
            if rk == "v" and r["ret"] in ("i", "f") and ((r["rv"] and "v" in r["rsrc"]) or (r["rf"] and "f" in r["rsrc"])):
                found.append(("override-shape", key, "void, retail returns a value its callers read"))
            for i, k in enumerate(k for k in ks if k not in ("f", "d")):
                if k == "q" and not (r["wide"] >> i) & 1:
                    found.append(("u64-param", key, "a 64-bit parameter %d where retail uses a 32-bit value" % (i + 1)))
    return found


def mirror_findings(mirror):
    found = []
    if not mirror or not mirror.is_dir():
        return found
    for path in sorted((mirror / "src").rglob("*.c")):
        text = path.read_text(encoding="utf-8", errors="replace")
        for m in TABLE_CALL_RE.finditer(text):
            key = "%s:%s.%s" % (path.relative_to(mirror).as_posix(), m[1], m[2])
            found.append(("table-call", key, "a call through a table slot with no arguments"))
    return found


PRINTF_RE = re.compile(r"(?<![\w.>])(sprintf|printf|FUN_00523ac8|func_00523ac8|FUN_005225a8|func_005225a8)[ 	]*\(")
CONV_RE = re.compile(r"%(?:[-+ #0]*)(?:\*|\d+)?(?:\.(?:\*|\d+))?(?:hh|h|ll|l|L|z|j|t)?([diouxXcsSpfFeEgGaAn%])")
STR_RE = re.compile(r'"((?:[^"\\]|\\.)*)"')


def call_args(text, i):
    """the top-level arguments of the call whose `(` is at text[i] (strings and nested brackets skipped), or None"""
    depth, cur, out, j, quote = 0, [], [], i, None
    while j < len(text):
        c = text[j]
        if quote:
            cur.append(c)
            if c == chr(92):
                j += 1
                cur.append(text[j] if j < len(text) else "")
            elif c == quote:
                quote = None
        elif c in chr(34) + chr(39):
            quote = c
            cur.append(c)
        elif c in "([{":
            depth += 1
            if depth > 1:
                cur.append(c)
        elif c in ")]}":
            depth -= 1
            if depth == 0:
                out.append("".join(cur).strip())
                return out
            cur.append(c)
        elif c == "," and depth == 1:
            out.append("".join(cur).strip())
            cur = []
        else:
            cur.append(c)
        j += 1
    return None


def load_formats(root):
    """config/printf_formats.tsv: the number of conversions of every non-literal printf format name (tools/p3/audit_nofmt.py --tsv)"""
    out = {}
    p = root / FORMATS
    if p.is_file():
        for line in p.read_text().splitlines():
            if line and not line.startswith("#"):
                f = line.split("\t")
                out[f[0]] = int(f[1])
    return out


NAME_RE = re.compile(r"(?:\(\s*(?:const\s+)?(?:char|u8|s8|void)\s*\*\s*\)\s*)?&?\s*([A-Za-z_]\w*)(?:\s*\[\s*0\s*\])?")


def varargs_findings(mirror, root=ROOT):
    found = []
    if not mirror or not mirror.is_dir():
        return found
    formats = load_formats(root)
    strip = re.compile(r"/" + chr(92) + "*.*?" + chr(92) + "*/|//[^" + chr(10) + "]*", re.S)
    for path in sorted((mirror / "src").rglob("*.c")):
        text = strip.sub(lambda m: " " * len(m.group(0)), path.read_text(encoding="utf-8", errors="replace"))
        for m in PRINTF_RE.finditer(text):
            args = call_args(text, m.end() - 1)
            if not args:
                continue
            fixed = 2 if m[1].endswith(("sprintf", "00523ac8")) else 1
            if len(args) < fixed:
                continue
            if not args[fixed - 1].startswith(chr(34)):
                nm = NAME_RE.fullmatch(args[fixed - 1].strip())
                if nm and nm[1] in formats and len(args) - fixed < formats[nm[1]]:
                    found.append(("varargs-count", "%s:%s" % (path.relative_to(mirror).as_posix(), nm[1]), "%s has %d conversions in the format %s (config/printf_formats.tsv) and %d arguments" % (m[1], formats[nm[1]], nm[1], len(args) - fixed)))
                continue
            lit = "".join(STR_RE.findall(args[fixed - 1]))
            want = [c for c in CONV_RE.findall(lit) if c != "%"]
            if len(args) - fixed < len(want):
                line = text.count(chr(10), 0, m.start()) + 1
                found.append(("varargs-count", "%s:%d" % (path.relative_to(mirror).as_posix(), line), "%s has %d conversions in %s and %d arguments" % (m[1], len(want), lit[:30], len(args) - fixed)))
    return found


def sret_findings(root, mirror):
    found = []
    if not mirror or not mirror.is_dir():
        return found
    defs = {}
    for path in sorted((root / "overrides").glob("*.c")):
        for m in DEF_RE.finditer(path.read_text(encoding="utf-8", errors="replace")):
            ks = kinds(m["params"])
            if ks and ks[0] == "p" and m["ret"].strip() == "void" and not m["star"]:
                defs[m["name"]] = path.name
    if not defs:
        return found
    rx = re.compile(r"^[ \t]*(?:extern[ \t]+)?(?:struct[ \t]+)?(Rw[VQ]\w*|Rt\w+|YVec\w+|CampVec\w+)[ \t]+(" + "|".join(map(re.escape, defs)) + r")\(", re.M)
    for path in sorted((mirror / "src").rglob("*.c")):
        for m in rx.finditer(path.read_text(encoding="utf-8", errors="replace")):
            found.append(("sret", "%s:%s" % (path.relative_to(mirror).as_posix(), m[2]), "returns %s by value, the override takes an explicit pointer" % m[1]))
    return found


def narrow_findings(root, mirror):
    if not mirror or not mirror.is_dir():
        return []
    import p3_narrow
    return p3_narrow.findings(mirror, root)


def callshape_findings(root, mirror):
    if not mirror or not mirror.is_dir():
        return []
    sys.path.insert(0, str(ROOT / "tools" / "p3"))
    import callshape
    if callshape.selftest(quiet=True):
        sys.exit("check_abi: callshape.py --selftest fails: the call-shape checks no longer find the spellings of docs/p3/bug-classes.md class 10")
    return callshape.findings(mirror, root, cache=Path(mirror).parent / "callshape.cache.json")


def read_ledger(root):
    rows = {}
    p = root / LEDGER
    if p.is_file():
        for n, line in enumerate(p.read_text().splitlines(), 1):
            if not line.strip() or line.startswith("#"):
                continue
            f = line.split("\t")
            if len(f) < 3:
                sys.exit("%s:%d: expected <check>TAB<key>TAB<reason>" % (LEDGER, n))
            rows[(f[0], f[1])] = f[2]
    return rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=str(ROOT))
    ap.add_argument("--mirror", default="")
    ap.add_argument("--strict", action="store_true")
    a = ap.parse_args()
    root = Path(a.root)
    mirror = Path(a.mirror) if a.mirror else None
    sigs = load_sigs(root)
    found = override_findings(root, sigs) + mirror_findings(mirror) + sret_findings(root, mirror) + varargs_findings(mirror, root) + narrow_findings(root, mirror) + callshape_findings(root, mirror)
    ledger = read_ledger(root)
    bad = [f for f in found if (f[0], f[1]) not in ledger]
    stale = [k for k in ledger if k not in {(f[0], f[1]) for f in found}]
    for c, k, why in bad:
        print("check_abi: %s %s: %s (docs/p3/bug-classes.md; fix it, or record it in %s)" % (c, k, why, LEDGER))
    if stale:
        print("check_abi: %d ledger rows no longer match (remove them): %s" % (len(stale), ", ".join("%s %s" % k for k in stale[:4])))
    print("check_abi: %d findings, %d accepted by %s, %d new" % (len(found), len(found) - len(bad), LEDGER, len(bad)))
    sys.exit(1 if bad or (a.strict and stale) else 0)


if __name__ == "__main__":
    main()
