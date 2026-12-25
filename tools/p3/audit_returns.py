#!/usr/bin/env python3
"""Results the decomp never returns but retail's callers read (class 19 of docs/p3/bug-classes.md: "the result lives in eax by accident").

MWCC leaves `$v0` as the last call (or the last computation) left it, so the decomp's matching C may end a function without a `return`, or define a function `void` whose last
statement is a call whose value the caller then returns on. On the i386 host the same C hands the caller whatever `eax` holds at that point: with one compiler and one set of flags it
is often the callee's result (so the port runs), with another frame layout, another optimisation, `-finstrument-functions` (an exit hook call between the callee and the `ret`), or
`-ftrivial-auto-var-init` it is not. `clndAsaSeq` (the calendar task's morning update, datCalendar.c) ends its first branch with `clndStartDay(clndTask);` (void; its last statement
is `K_Fldrc_CreateEverydayScriptTask(clndTask);`): retail returns the everyday-script task that call created, which the calendar waits for (`work->actionTask`: NULL means "nothing to wait for"). Main's builds returned a constant
0, the instrumented build the exit hook's `eax`: a garbage "task" that is never destroyed, and the scene never loaded (bug-classes.md, "Stack-layout sensitivity").

Two checks, both read the mirror's own text and tools/p3/data/retail_sigs.tsv (rv/rf: direct readers, rvt: readers behind a chain of pass-throughs, fpt: a callback in the chain):

  FALL-OFF  a non-void definition on which clang's -Wreturn-type fires (a path ends without `return`), compiled with the flags of the build (needs the build directory: `ninja -t compdb`)
  VOID      a `void` definition of a function whose retail result is read by a caller (rv/rf > 0). Readers only behind a chain of pass-throughs (VOID-CHAIN) or only a callback's
            indirect callers (VOID-CB) are listed with --all: every chain ends at a root, and a root is a FALL-OFF or VOID row above (or a translated function, which returns
            correctly): `return callee(...)` does not compile against a void callee, so fixing the roots types the chain

A script command handler (gScrCmdTable) is never "read by nobody": the VM reads its result, so its VOID and FALL-OFF rows fail whatever the columns say.

Each finding is judged against `config/return_ledger.tsv` (`function<TAB>class<TAB>reason`): a function the retail result of which nobody reads (reason says why) is accepted; anything else
fails. A stale ledger row (the function is no longer found) fails too, so the ledger cannot rot. Exit 0 when every finding is in the ledger.

    python tools/p3/audit_returns.py --build <local>/build/<key>-win32 [--no-compile] [--all] [--tsv out.tsv]

`--no-compile` runs the VOID check only (no compiler needed); `--source DIR` reads the definitions from DIR instead of the mirror (`--source decomp/src --no-compile --all`: the worklist for the decomp's own
source, vendor drafts that are never compiled included). A function whose retail result class is none (`ret=v`: it never writes `$v0`, its callers read their own `$v0` back, e.g. `evtMenuMoveListCursor`) is not a finding. `--all` also lists the findings nobody reads or only a chain or a callback reaches (FALL-OFF-PASSIVE / -CB, VOID-CHAIN / -CB / -PASSIVE).
"""
import argparse
import json
import re
import shlex
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(HERE))
import abi_lib as L  # noqa: E402

ADDR_NAME = re.compile(r"(?:FUN|func|sub|thunk_FUN)_([0-9a-fA-F]{8})\b")


def script_commands():
    """the retail addresses of the script command handlers: the function words of gScrCmdTable (0x007b92b0, 502 rows of {handler, parameter count}).
    The command VM (FUN_0035cf20) calls a handler again next frame while it returns 0, so its result is read although no retail_sigs column says so
    by name: a `void` handler left the register to chance (Orpheus#6: a black screen in the Tartarus tutorial)"""
    out = set()
    for ln in (ROOT / "config" / "retail_fnptr_words.txt").read_text(encoding="utf-8").splitlines():
        f = ln.split(":")[-1].split()
        if len(f) == 2 and re.fullmatch(r"[0-9a-f]{8}", f[0]) and re.fullmatch(r"[0-9a-f]{8}", f[1]):
            word = int(f[0], 16)
            if 0x007B92B0 <= word < 0x007B92B0 + 502 * 8 and (word - 0x007B92B0) % 8 == 0:
                out.add(int(f[1], 16))
    return out


def symbol_addrs(decomp):
    """name -> retail address, from the decomp's symbol files (`name = 0xADDR; // type:func`)"""
    out = {}
    for fn in ("symbol_addrs.txt", "symbols_recovered.txt"):
        p = Path(decomp) / "config" / fn
        if not p.is_file():
            continue
        for ln in p.read_text(errors="replace").splitlines():
            m = re.match(r"\s*(\w+)\s*=\s*0x([0-9a-fA-F]+);\s*//\s*type:func", ln)
            if m:
                out[m.group(1)] = int(m.group(2), 16)
    return out


def addr_of(name, lines, i, syms):
    m = ADDR_NAME.fullmatch(name) or ADDR_NAME.search(name)
    if m:
        return int(m.group(1), 16)
    for j in range(i - 1, max(i - 4, -1), -1):          # `// FUN_00180C40` (and aliases) on a line of its own above the definition
        m = re.match(r"^\s*//\s*(?:FUN|func)_([0-9a-fA-F]{8})\b", lines[j])
        if m:
            return int(m.group(1), 16)
    return syms.get(name)


KR_DECL = re.compile(r"^\s*[A-Za-z_][\w \t\*\[\]]*;\s*$")


def definitions(path, syms):
    """(name, return type, line of the name, address, lines) of every function definition of a mirror .c file: a declaration at column 0 (or one leading space: the K&R
    definitions of the decompiler's output) up to its `)`, optional K&R parameter declarations, then a `{` on a line of its own"""
    lines = path.read_text(errors="replace").splitlines()
    n = len(lines)
    out = []
    for i, ln in enumerate(lines):
        if not ln or ln[0] in "\t#/{}*" or (ln[0] == " " and (len(ln) < 2 or ln[1] == " ")) or ";" in ln or "(" not in ln:
            continue
        j = i
        while j < n and j - i < 8 and ")" not in lines[j]:
            j += 1
        if j >= n or ")" not in lines[j] or ";" in lines[j] or "{" in lines[i].split("(")[0]:
            continue
        k = j + 1
        while k < n and k - j < 40 and (KR_DECL.match(lines[k]) or not lines[k].strip()):
            k += 1
        body = lines[j].rstrip().endswith("{") or (k < n and lines[k].strip() == "{")
        if not body:
            continue
        decl = " ".join(x.strip() for x in lines[i:j + 1])
        m = re.match(r"^((?:(?:static|inline|extern|const|unsigned|signed|struct|enum|volatile)\s+)*[A-Za-z_]\w*(?:\s+\w+)*?[\s\*]+)\(?\**([A-Za-z_]\w*)\s*\(", decl)
        if not m:
            continue
        rtype = re.sub(r"\b(static|inline)\b", "", m.group(1)).strip()
        name = m.group(2)
        out.append((name, rtype, i + 1, addr_of(name, lines, i, syms), lines))
    return out


def enclosing(defs, line):
    """the definition whose first line is the last one at or before `line`"""
    best = None
    for d in defs:
        if d[2] <= line:
            best = d
        else:
            break
    return best


def mirror_files(build, root=None):
    root = Path(root) if root else Path(build) / "gen" / "decomp"
    return sorted(root.rglob("*.c"))


def compile_commands(build, ninja):
    p = subprocess.run([ninja, "-C", str(build), "-t", "compdb"], capture_output=True, text=True, check=True)
    out = []
    for e in json.loads(p.stdout):
        f = e["file"].replace("\\", "/")
        if not f.endswith(".c") or "/gen/decomp/" not in f or "p3decomp" not in e.get("output", "") + e.get("command", "") or not e.get("command", ""):
            continue
        out.append((f, e["command"]))
    return out


def syntax_command(cmd, unit):
    """the build's own compile command as a front-end-only run on stdin with -Wreturn-type: the launcher (ee_float_cc.py ...), the output and the instrumentation options are
    dropped, the unit's directory is the first include path (the unit is read from stdin)"""
    toks = shlex.split(cmd.replace("\\", "/"), posix=True)
    k = 0
    for i, t in enumerate(toks):            # `python ee_float_cc.py --modes=.. --printf-root=.. <compiler> args`: the compiler is the first plain word after the launcher
        if t.endswith("ee_float_cc.py"):
            k = i + 1
            while k < len(toks) and toks[k].startswith("--"):
                k += 1
            break
    toks = toks[k:]
    out, i = [], 0
    while i < len(toks):
        t = toks[i]
        if t in ("-MT", "-MF", "-o"):
            i += 2
            continue
        if t in ("-MD", "-MMD", "-c"):
            i += 1
            continue
        if t.startswith(("-finstrument-functions", "-fsanitize-coverage")) or t == unit:
            i += 1
            continue
        out.append(t)
        i += 1
    return out + ["-I" + str(Path(unit).parent), "-fsyntax-only", "-Wreturn-type", "-Wreturn-mismatch", "-Wno-error", "-x", "c", "-"]


def run_one(item):
    """(unit, [(file, line, message)], did-not-compile): the unit is fed to the front end without its `#line` directives (the pasted unity parts carry their own numbering), so
    every line of a diagnostic is a line of the mirror file"""
    f, cmd = item
    argv = syntax_command(cmd, f)
    text = "\n".join("" if re.match(r"\s*#\s*line\b", ln) else ln for ln in Path(f).read_text(errors="replace").split("\n"))
    p = subprocess.run(argv, input=text, capture_output=True, text=True, errors="replace")
    hits = []
    for ln in p.stderr.splitlines():
        m = re.match(r"^(.+?):(\d+):(\d+): (?:warning|error): (.*)\[-Wreturn-(?:type|mismatch)\]\s*$", ln.replace("\\", "/"))
        if m:
            hits.append((f if m.group(1) in ("<stdin>", "-") else m.group(1), int(m.group(2)), m.group(4).strip()))
    return f, hits, (p.returncode != 0 and not hits and "error:" in p.stderr)


def load_ledger(path):
    rows = {}
    if Path(path).is_file():
        for ln in Path(path).read_text().splitlines():
            if not ln.strip() or ln.startswith("#"):
                continue
            f = ln.split("\t")
            if len(f) >= 3:
                rows[(f[0], f[1])] = f[2]
    return rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default="", help="the build directory (gen/decomp is the mirror)")
    ap.add_argument("--source", default="", help="read the definitions from this directory of .c files instead of the mirror (the decomp's own src/: with --no-compile, the list a decomp lane fixes at the source)")
    ap.add_argument("--decomp", default="")
    ap.add_argument("--ninja", default="ninja")
    ap.add_argument("--ledger", default=str(ROOT / "config" / "return_ledger.tsv"))
    ap.add_argument("--no-compile", action="store_true")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--tsv", default="")
    ap.add_argument("-j", type=int, default=2)
    a = ap.parse_args()
    build = Path(a.build)
    decomp = a.decomp or str(ROOT / "decomp")
    syms = symbol_addrs(decomp)
    RS = L.load_retail()
    ledger = load_ledger(a.ledger)
    found = []          # (class, name, addr, rtype, file, line, detail)
    defs_by_file = {}
    by_addr = {}        # retail address -> (name, return type) of the mirror's definition
    if not a.build and not (a.source and a.no_compile):
        ap.error("--build is required (except with --source and --no-compile)")
    for p in mirror_files(build, a.source):
        ds = definitions(p, syms)
        defs_by_file[str(p).replace("\\", "/")] = ds
        for name, rtype, line, addr, _ in ds:
            if addr is not None:
                by_addr.setdefault(addr, (name, rtype))
    handed = {}         # g -> the functions whose result g returns on
    for f, r in RS.items():
        for g in r["thby"]:
            handed.setdefault(g, []).append(f)

    def chain(addr, depth=0, seen=None):
        """the callees whose result `addr` returns on, with the mirror's return type, and for a `void` one what it returns on in turn"""
        seen = seen if seen is not None else {addr}
        out = []
        for f in sorted(handed.get(addr, ())):
            if f in seen or RS[f]["ret"] in ("v", "-"):
                continue
            seen.add(f)
            nm, rt = by_addr.get(f, ("%08x" % f, "?"))
            out.append("%s%s(%s)" % ("  " * depth + "-> " if depth else "", nm, rt))
            if rt == "void" and depth < 4:
                out += chain(f, depth + 1, seen)
        return out
    # VOID: a void definition whose retail result is read
    for f, ds in defs_by_file.items():
        for name, rtype, line, addr, _ in ds:
            if rtype != "void" or addr is None:
                continue
            r = RS.get(addr)
            if not r or r["ret"] in ("v", "-"):
                continue
            cls = "VOID" if r["rv"] + r["rf"] else ("VOID-CHAIN" if r["rvt"] else ("VOID-CB" if r["fpt"] else "VOID-PASSIVE"))
            how = "read by %d caller(s)%s%s" % (r["rv"] + r["rf"], " through a chain of pass-throughs (rvt=%d)" % r["rvt"] if r["rvt"] > r["rv"] + r["rf"] else "",
                                               ", a callback (the indirect callers are audit_fnptr's)" if r["fpt"] else "")
            found.append((cls, name, addr, rtype, f, line, "retail ret=%s rsrc=%s: %s" % (r["ret"], r["rsrc"], how)))
    # FALL-OFF: clang's -Wreturn-type
    nerr = 0
    if not a.no_compile:
        cmds = compile_commands(build, a.ninja)
        print("audit_returns: -Wreturn-type over %d units (-j%d)" % (len(cmds), a.j), file=sys.stderr)
        with ThreadPoolExecutor(max_workers=a.j) as ex:
            for f, hits, bad in ex.map(run_one, cmds):
                nerr += bad
                for hf, line, msg in hits:
                    if hf != f:         # a function of an included header
                        if hf not in defs_by_file:
                            hp = next((q for q in (Path(hf), Path(build) / "gen" / "decomp" / hf) if q.is_file()), None)
                            defs_by_file[hf] = definitions(hp, syms) if hp else []
                        ds = defs_by_file[hf]
                    else:
                        ds = defs_by_file.get(f) or definitions(Path(f), syms)
                    d = enclosing(ds, line)
                    if d is None:
                        found.append(("FALL-OFF", "?", None, "?", hf, line, msg))
                        continue
                    name, rtype, dline, addr, _ = d
                    r = RS.get(addr) if addr is not None else None
                    if r is None:
                        cls, detail = "FALL-OFF", "no retail row (a port function or an unmapped name): " + msg
                    elif r["ret"] in ("v", "-"):
                        cls, detail = "FALL-OFF-PASSIVE", "retail returns nothing"
                    elif r["rvt"] or r["fpt"]:
                        cls = "FALL-OFF" if r["rvt"] else "FALL-OFF-CB"
                        detail = "retail ret=%s rsrc=%s: read by %d caller(s)%s%s" % (r["ret"], r["rsrc"], r["rv"] + r["rf"],
                                                                                    " (rvt=%d, through pass-throughs)" % r["rvt"] if r["rvt"] > r["rv"] + r["rf"] else "",
                                                                                    ", a callback" if r["fpt"] else "")
                    else:
                        cls, detail = "FALL-OFF-PASSIVE", "retail ret=%s rsrc=%s: no caller reads it" % (r["ret"], r["rsrc"])
                    found.append((cls, name, addr, rtype, hf, line, detail))
    for k, (cls, name, addr, rtype, f, line, detail) in enumerate(found):
        if addr is not None and cls in ("FALL-OFF", "VOID") and RS.get(addr, {}).get("rv", 0) + RS.get(addr, {}).get("rf", 0) > 0:
            c = chain(addr)
            if c:
                found[k] = (cls, name, addr, rtype, f, line, detail + "; returns on the result of " + ", ".join(c))
    commands = script_commands()
    for k, (cls, name, addr, rtype, f, line, detail) in enumerate(found):
        if addr in commands and cls in ("VOID-CHAIN", "VOID-CB", "VOID-PASSIVE", "FALL-OFF-CB", "FALL-OFF-PASSIVE"):
            found[k] = (cls.split("-CHAIN")[0].split("-CB")[0].split("-PASSIVE")[0], name, addr, rtype, f, line, "a script command (the VM reads its result): " + detail)
    seen = set()
    bad = []
    rows = []
    for cls, name, addr, rtype, f, line, detail in sorted(found, key=lambda x: (x[0], x[4], x[5])):
        key = (cls, name)
        if key in seen:
            continue
        seen.add(key)
        base = re.sub(r"-(PASSIVE|CB|CHAIN)$", "", cls)
        accepted = (name, base) in ledger or (name, cls) in ledger
        soft = cls.endswith(("-PASSIVE", "-CB", "-CHAIN"))
        if soft and not a.all:
            continue
        status = "ledger" if accepted else ("info" if soft else "NEW")
        rows.append((cls, name, "%08x" % addr if addr is not None else "-", f.split("/gen/decomp/")[-1] + ":" + str(line), status, detail))
        if status == "NEW":
            bad.append(name)
    for r in rows:
        print("%-16s %-34s %-9s %-44s %-8s %s" % r)
    stale = [k for k in ledger if not any(n == k[0] and re.sub(r"-(PASSIVE|CB|CHAIN)$", "", c) == k[1] for c, n in seen)]
    for k in stale:
        print("STALE ledger row: %s %s (not found any more: delete it)" % k)
    if a.tsv:
        Path(a.tsv).write_text("".join("\t".join(r) + "\n" for r in rows))
    if nerr:
        print("audit_returns: %d unit(s) did not compile for the front end alone (their findings may be missing)" % nerr, file=sys.stderr)
    print("audit_returns: %d finding(s), %d not in %s%s" % (len(rows), len(bad), Path(a.ledger).name, "" if not stale else ", %d stale ledger row(s)" % len(stale)))
    return 1 if bad or stale else 0


if __name__ == "__main__":
    sys.exit(main())
