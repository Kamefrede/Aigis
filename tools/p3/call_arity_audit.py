#!/usr/bin/env python3
"""Calls in the decomp that pass fewer arguments than the callee's definition takes (docs/p3/M3-REPORT.md, "calls that rely on caller registers").

The decomp is Ghidra output tidied by hand; a call it spells `callee();` often leaves the argument in the register the *caller* already holds it in
(`evtMessageWindowClose(window)` called `FUN_0039f350()` = `evtMessageWindowResetTyped` with `a0` still the window, until the decomp spelled the argument at gate 601). On the PS2 that works; on the host the callee reads a stack slot that nothing wrote.
This tool pairs each function definition (by name, and by the `// FUN_<addr>` marker, so `FUN_`/`func_` aliases reach the definition under its real name) with every call
in the decomp and lists the calls with fewer arguments than parameters. Each is a case for a `config/mirror_fixes_late.txt` row (pass the caller's own argument), or
a callee whose extra parameters the code never reads (the audit cannot tell: it lists, a person decides).

    python tools/p3/call_arity_audit.py [--decomp decomp] [--unit <path part>] [--limit N]
"""
import argparse
import re
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
NOT_TYPE = {"return", "else", "case", "do", "sizeof", "goto", "if", "while", "for", "switch"}
DEF_RE = re.compile(r"^(?P<ret>[A-Za-z_][\w \t\*]*?)[ \t\*](?P<name>[A-Za-z_]\w*)[ \t]*\((?P<params>[^;(){}]*(?:\([^()]*\)[^;(){}]*)*)\)\s*\{", re.M)
MARK_RE = re.compile(r"^[ \t]*//[ \t]*FUN_([0-9A-Fa-f]{8})\b", re.M)


def count_params(s):
    s = s.strip()
    if s in ("", "void"):
        return 0
    if "..." in s:
        return -1
    depth = n = 0
    n = 1
    for c in s:
        if c in "(<[":
            depth += 1
        elif c in ")>]":
            depth -= 1
        elif c == "," and depth == 0:
            n += 1
    return n


def call_args(text, open_idx):
    """The number of top-level arguments of the call whose `(` is at open_idx, and the index after its `)`; None for an unbalanced call."""
    depth, n, i, any_tok = 0, 0, open_idx, False
    while i < len(text):
        c = text[i]
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
            if depth == 0:
                return (n + 1 if any_tok else 0), i + 1
        elif c == "," and depth == 1:
            n += 1
        elif not c.isspace() and depth >= 1:
            any_tok = True
        elif c == '"':
            j = i + 1
            while j < len(text) and text[j] != '"':
                j += 2 if text[j] == "\\" else 1
            i = j
        i += 1
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--decomp", default=str(ROOT / "decomp"))
    ap.add_argument("--unit", default="")
    ap.add_argument("--limit", type=int, default=0)
    a = ap.parse_args()
    src = Path(a.decomp) / "src"
    files = sorted(p for p in src.rglob("*.c") if "_cw" not in p.name)
    texts = {p: p.read_text(encoding="utf-8", errors="replace") for p in files}
    defs = {}            # name -> (nparams, file)
    alias = {}           # FUN_<addr> / func_<addr> -> real name
    for p, t in texts.items():
        for m in DEF_RE.finditer(t):
            name = m["name"]
            if name in NOT_TYPE or m["ret"].strip().split()[-1:] == ["else"]:
                continue
            n = count_params(m["params"])
            if n >= 0 and name not in defs:
                defs[name] = (n, p)
            # the marker that directly precedes the definition (only pragmas and notes between)
            k = m.start()
            for _ in range(8):
                j = t.rfind("\n", 0, max(k - 1, 0)) + 1
                line = t[j:k].strip()
                mk = MARK_RE.match(t[j:k] + "\n")
                if mk:
                    alias["FUN_" + mk[1].lower()] = name
                    alias["func_" + mk[1].lower()] = name
                    break
                if line and not line.startswith(("#pragma", "//", "/*", "*", "#if", "#else", "#endif")) and not line.endswith("*/"):
                    break
                if j == 0:
                    break
                k = j
    found = defaultdict(list)
    for p, t in texts.items():
        if a.unit and a.unit not in p.as_posix():
            continue
        for m in re.finditer(r"(?<![\w.>])([A-Za-z_]\w*)[ \t]*\(", t):
            name = m[1]
            real = alias.get(name, name)
            if real not in defs or name in NOT_TYPE:
                continue
            nparams, dfile = defs[real]
            if nparams == 0:
                continue
            # a call, not a declaration or definition: the token before is not a type name
            before = t[max(0, m.start() - 40):m.start()].rstrip()
            prev = re.search(r"([A-Za-z_]\w*|\S)$", before)
            if prev and re.fullmatch(r"[A-Za-z_]\w*", prev[1]) and prev[1] not in NOT_TYPE:
                continue
            if prev and prev[1] in "*&" and re.search(r"[A-Za-z_]\w*\s*\*+$", before):
                continue
            res = call_args(t, m.end() - 1)
            if res is None:
                continue
            nargs, _ = res
            # a function-pointer parameter list `(*name)(...)` or a prototype inside a body is not a call
            if t[m.end():m.end() + 0] == "" and re.match(r"\s*(?:const\s+)?(?:void|u8|u16|u32|s8|s16|s32|f32|char|int|float|struct|RwV2d|RwV3d|Rw\w+)\b[^,)]*[,)]", t[m.end():m.end() + 80]) and nargs >= 1 and re.search(r";\s*$", t[m.start():t.find("\n", m.start())]):
                continue
            if nargs < nparams:
                line = t.count("\n", 0, m.start()) + 1
                found[(name, real, nparams)].append((nargs, p.relative_to(src).as_posix(), line))
    rows = sorted(found.items(), key=lambda kv: (-len(kv[1]), kv[0][0]))
    print("%d callees have calls that pass fewer arguments than the definition takes (%d calls)" % (len(rows), sum(len(v) for _, v in rows)))
    for (name, real, n), sites in rows[: a.limit or None]:
        where = ", ".join("%s:%d (%d)" % (f, l, k) for k, f, l in sites[:4])
        print("%-28s %-28s takes %d: %s%s" % (name, real if real != name else "", n, where, " ..." if len(sites) > 4 else ""))


if __name__ == "__main__":
    main()
