#!/usr/bin/env python3
"""Every call of the game's code against its callee, by the registers that ARM's hard-float calling convention gives each side (docs/bug-classes.md class 34).

    arm_calls.py scan --out UNIT.calls -- <clang command of the unit>     the calls and definitions of one unit, from its unoptimised LLVM IR
    arm_calls.py check --list FILE [--ledger config/arm_call_ledger.tsv]  compares them over all units; exit 1 on a finding that is not in the ledger

LLVM IR carries the coerced arguments of each call beside the callee's own signature, so a struct in a call without a prototype is seen as the backend sees it.
The check places the arguments of both sides (AAPCS-VFP) and reports the first one that the callee reads from another place, or at another width, than the call
wrote it: `<caller> <callee> <argument index> <passed> <read>`. A call that passes too few arguments is class 5's (check_abi.py), not this one's. A call through a
pointer has no callee to compare with: it is reported (callee `*`) when the pointer's type has no prototype and an argument is a struct, 64 bits or floating.
"""
import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

IR_FLAGS = ["-S", "-emit-llvm", "-O0", "-Xclang", "-disable-llvm-passes", "-g0", "-Wno-everything"]
# attributes of an argument that take a parenthesised operand
ATTRIBUTES = re.compile(r"\b(?:noundef|signext|zeroext|inreg|nonnull|returned|noalias|nocapture|readonly|writeonly|readnone|immarg|nofree|nest|swiftself|"
                        r"captures\([^)]*\)|dereferenceable(?:_or_null)?\(\d+\)|align \d+|range\([^)]*\))\s*")


def split_top(text):
    """the comma-separated parts of `text` outside any bracket or string"""
    out, depth, start, quoted = [], 0, 0, False
    for i, ch in enumerate(text):
        if ch == '"':
            quoted = not quoted
        elif quoted:
            continue
        elif ch in "([{<":
            depth += 1
        elif ch in ")]}>":
            depth -= 1
        elif ch == "," and depth == 0:
            out.append(text[start:i].strip())
            start = i + 1
    tail = text[start:].strip()
    return out + [tail] if tail else out


def closing(text, start):
    """the index of the bracket that closes the one at `start`"""
    depth, quoted = 0, False
    for i in range(start, len(text)):
        ch = text[i]
        if ch == '"':
            quoted = not quoted
        elif not quoted and ch in "([{<":
            depth += 1
        elif not quoted and ch in ")]}>":
            depth -= 1
            if depth == 0:
                return i
    raise ValueError(f"unbalanced: {text[start:start + 80]}")


def type_of(argument, structs):
    """the leading IR type of an argument, a struct type written out"""
    a = argument.strip()
    byval = re.search(r"\bbyval\((%[^)]+|\[[^)]+\])\)(?:\s+align (\d+))?", a)
    if byval:
        return f"byval {structs.get(byval[1], byval[1])}"
    if a[0] in "[{<":
        t = a[:closing(a, 0) + 1]
    else:
        t = re.match(r'%"[^"]+"|\S+', a)[0]
    for _ in range(8):
        expanded = re.sub(r'%(?:"[^"]+"|[\w.]+)', lambda m: structs.get(m[0], m[0]), t)
        if expanded == t:
            break
        t = expanded
    return t


CALL = re.compile(r"(?:^\s*|= )(?:tail |musttail |notail )?call (.*)$")
NAME = re.compile(r'@("[^"]+"|[\w.$]+)$')


def symbol(name):
    name = name.strip('"')
    return name[3:] if name.startswith("\\01") else name


def parse_ir(text):
    """{"defs": {name: [types, variadic]}, "calls": [[caller, callee or "*", [types], fixed count or None, result]]}"""
    structs = {m[1]: m[2] for m in re.finditer(r'^(%(?:"[^"]+"|[\w.]+)) = type (.*)$', text, re.M)}
    defs, calls, cur = {}, set(), None
    for line in text.splitlines():
        if line.startswith("define "):
            at = re.search(r'@("[^"]+"|[\w.$]+)\(', line)
            end = closing(line, at.end() - 1)
            params = split_top(line[at.end():end])
            variadic = bool(params) and params[-1] == "..."
            cur = symbol(at[1])
            defs[cur] = [[type_of(p, structs) for p in params if p != "..."], variadic, " internal " in line[:at.start()]]
            continue
        m = CALL.search(line)
        if not m or cur is None:
            continue
        rest = m[1]
        # the callee is the last `@name(` or `%value(` at the top level: everything before it is the result, its attributes and perhaps the function type
        at = re.search(r'(@"[^"]+"|@[\w.$]+|%[\w.]+)\(', re.sub(r'\basm\b.*', "", rest))
        if not at:
            continue
        callee = "*" if at[1].startswith("%") else symbol(at[1][1:])
        if callee.startswith("llvm."):
            continue
        args = [type_of(p, structs) for p in split_top(rest[at.end():closing(rest, at.end() - 1)])]
        head = rest[:at.start()].strip()
        fixed = None
        if head.endswith(")"):                   # `call void (ptr, ...) @f(`: the callee's type is written out when the declaration is variadic
            fn = head[head.rindex("("):]
            fixed = len([p for p in split_top(fn[1:-1]) if p != "..."])
        calls.add((cur, callee, tuple(args), fixed))
    return {"defs": defs, "calls": sorted(calls, key=str)}


SCALARS = {"ptr": (4, 4), "i64": (8, 8), "double": (8, 8), "float": (4, 4), "half": (2, 2)}


def layout(t):
    """(size, alignment, homogeneous floating members or None) of an IR type"""
    if t in SCALARS:
        size, align = SCALARS[t]
        return size, align, [t] if t in ("float", "double") else None
    m = re.fullmatch(r"i(\d+)", t)
    if m:
        size = max(4, (int(m[1]) + 7) // 8)      # an argument narrower than a word takes one
        return size, 4, None
    m = re.fullmatch(r"([\[<])(\d+) x (.*)[\]>]", t)
    if m:
        size, align, members = layout(m[3])
        if re.fullmatch(r"i(8|16)", m[3]):
            size = align = int(m[3][1:]) // 8
        n = int(m[2])
        if m[1] == "<":
            return size * n, 8, ["vector%d" % (size * n)]
        return size * n, align, members * n if members else None
    if t.startswith("{") or t.startswith("<{"):
        off, align, members = 0, 1, []
        for f in split_top(t.strip("<>")[1:-1].strip() if t.startswith("<{") else t[1:-1]):
            size, al, mem = layout(f)
            if re.fullmatch(r"i(8|16)", f):
                size = al = int(f[1:]) // 8
            off = (off + al - 1) // al * al + size
            align = max(align, al)
            members = members + mem if mem is not None and members is not None else None
        if members and (len(set(members)) > 1 or len(members) > 4):
            members = None
        return (off + align - 1) // align * align, align, members
    raise ValueError(f"unknown IR type {t!r}")


def places(types, core_only=False):
    """where AAPCS-VFP puts each argument: a tuple of 4-byte places `r0`..`r3`, `s0`..`s15`, `[sp+N]`. `core_only`: the base convention of a variadic call"""
    free = [True] * 16
    core, stack, out, vfp_full = 0, 0, [], False
    for t in types:
        byval = t.startswith("byval ")
        size, align, members = layout(t[6:] if byval else t)
        align = max(4, min(align, 8))
        words = (size + 3) // 4
        if members and not core_only and not byval:
            if not vfp_full:
                step = 1 if members[0] == "float" else 4 if members[0] == "vector16" else 2
                at = next((i for i in range(0, 17 - words, step) if all(free[i:i + words])), None)
                if at is not None:
                    free[at:at + words] = [False] * words
                    out.append(tuple(f"s{i}" for i in range(at, at + words)))
                    continue
                vfp_full = True
        else:
            if align == 8:
                core = (core + 1) // 2 * 2
            if core < 4 and (core + words <= 4 or stack == 0 and not t.startswith(("i64", "double"))):
                regs = min(words, 4 - core)
                here = [f"r{core + i}" for i in range(regs)]
                here += [f"[sp+{4 * i}]" for i in range(words - regs)]
                stack += 4 * (words - regs)
                core += regs
                out.append(tuple(here))
                continue
            core = 4
        stack = (stack + align - 1) // align * align
        out.append(tuple(f"[sp+{stack + 4 * i}]" for i in range(words)))
        stack += 4 * words
    return out


def compare(args, params, variadic):
    """(index, passed, read) of the first parameter that the call does not write where the callee reads it, or None"""
    passed, read = places(args, variadic), places(params, variadic)
    for i in range(min(len(args), len(params))):
        kinds = {("double" in t) - ("float" in t) for t in (args[i], params[i])} if passed[i][0][0] == "s" else ()
        # 64 bits where the callee reads 32: the low word is in the first register, which is the right value when the callee looks for it there
        low_word = args[i] == "i64" and params[i] in ("i32", "ptr") and passed[i][0] == read[i][0]
        if passed[i] != read[i] and not low_word or len(kinds) > 1:
            return i, f"{args[i]} in {'+'.join(passed[i])}", f"{params[i]} in {'+'.join(read[i])}"
    return None


def wide(t):
    return t in ("i64", "double", "float") or t[0] in "[{<" or t.startswith("byval")


def scan_unit(command, out):
    """write the calls and definitions of the unit that `command` compiles to `out`"""
    ir = subprocess.run([w for w in command if w != "-c"] + [*IR_FLAGS, "-o", "-"], capture_output=True, text=True, errors="replace")
    if ir.returncode:
        sys.exit(f"arm_calls: {ir.stderr}")
    Path(out).write_text(json.dumps(parse_ir(ir.stdout)))


def native_params(row):
    """the IR types of a definition that no scanned unit holds (the port's natives), from its row of abi.json; None where the row does not tell"""
    out = []
    for p in row["params"]:
        if not p or not p.get("ct"):
            return None
        ct = p["ct"].replace("const ", "").strip()
        if p.get("sx") and row.get("own"):       # a struct of floats: the row has the integer that the rewritten mirror passes, a native keeps the struct
            out.append("{ float, float }")
        elif p["cls"] == "ptr" or ct.endswith("*"):
            out.append("ptr")
        elif ct in ("float", "double"):
            out.append(ct)
        else:
            out.append("i64" if re.fullmatch(r"(?:unsigned |signed )?long long(?: int)?|u?int64_t|[us]64", ct) else "i32")
    return out


def findings(files, abi):
    units = [(f, json.loads(Path(f).read_text())) for f in files]
    exported = {}
    for f, u in units:
        for name, (params, variadic, internal) in u["defs"].items():
            if not internal:
                exported[name] = (params, variadic)
    # a second name of a function (the row of its address, or the decompilation's `_u64` view of it) is looked up as the function itself
    out, unknown, indirect = {}, set(), {}
    for f, u in units:
        for caller, callee, args, fixed in u["calls"]:
            if callee == "*":
                if any(wide(t) for t in args):
                    indirect.setdefault((caller, tuple(args)), f)
                continue
            callee = callee.removesuffix("_u64")
            target = u["defs"].get(callee) or exported.get(callee)
            if not target and callee in abi:
                params = native_params(abi[callee])
                target = params is not None and (params, bool(abi[callee].get("va")))
            if not target:
                if any(wide(t) for t in args):
                    unknown.add(callee)
                continue
            bad = compare(args, target[0], target[1])
            if bad:
                out.setdefault((caller, callee, str(bad[0]), bad[1], bad[2]), f)
    return out, unknown, indirect


def cmd_check(a):
    files = Path(a.list).read_text().split()
    found, unknown, indirect = findings(files, json.loads(Path(a.abi).read_text()) if a.abi else {})
    ledger = {}
    if a.ledger and Path(a.ledger).exists():
        for ln in Path(a.ledger).read_text().splitlines():
            if ln and not ln.startswith("#"):
                caller, callee, reason = ln.split("\t")
                ledger[caller, callee] = reason
    new = {k: f for k, f in found.items() if k[:2] not in ledger}
    for k, f in sorted(new.items()):
        print("\t".join((*k, Path(f).name)))
    for row in sorted(set(ledger) - {k[:2] for k in found}):
        print(f"arm_calls: note: the ledger row {' '.join(row)} matches nothing any more")
    if a.unknown:
        Path(a.unknown).write_text("".join(f"{n}\n" for n in sorted(unknown)))
        with open(a.unknown + ".indirect", "w") as o:
            o.writelines(f"{Path(f).name}\t{k[0]}\t{', '.join(k[1])}\n" for k, f in sorted(indirect.items()))
    print(f"arm_calls: {len(files)} units, {len(found)} findings, {len(new)} not in the ledger, {len(unknown)} wide callees without a definition here")
    return 1 if new else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("scan")
    p.add_argument("--out", required=True)
    p.add_argument("command", nargs=argparse.REMAINDER)
    p = sub.add_parser("check")
    p.add_argument("--list", required=True)
    p.add_argument("--abi", help="the build's abi.json: the parameters of the natives")
    p.add_argument("--ledger")
    p.add_argument("--unknown", help="write the callees that no scanned unit defines and that a wide argument reaches")
    a = ap.parse_args()
    if a.cmd == "scan":
        a.command = a.command[1:] if a.command[:1] == ["--"] else a.command
        scan_unit(a.command, a.out)
        return 0
    return cmd_check(a)


if __name__ == "__main__":
    sys.exit(main())
