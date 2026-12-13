#!/usr/bin/env python3
"""Compile-free reading of the call-shape audits (tools/p3/audit_callview.py ORDER, audit_arity, audit_fnptr) for the build: class 10 of docs/p3/bug-classes.md.

On MIPS an argument is a register of its class (a0.. for integers and pointers, f12.. for floats) and a call with fewer arguments than the callee reads finds the caller's
registers in place. On the i386 / win32 / win64 hosts every argument is a stack word (or a register slot) in declaration order and nothing is left in place, so three spellings
are bugs there that the decomp's matching C does not see:

  call-order      a function of a retail address is declared (and called) with a float before an integer where its definition has it after (the decomp spelled the float
                  first: `FUN_004c31b0(180.0f, &matrix, &axis, 0)` against `RwMatrixRotate(matrix, axis, angle, combine)`: the angle's bits were the matrix pointer, the
                  first fusion of the Velvet Room faulted at 0x43340000). The reference is the committed ABI table tools/p3/data/callee_arity.tsv (the classes of every C
                  definition, corrected to the clean layer's for the owned functions: rwclean_seam_abi's `stale` check) and any definition of the address in the mirror.
                  The reading is by class only (float against not-float at each position): a pointer / integer difference does not move a word on these hosts.
  call-count      a call (K&R, or through a prototype shorter than the definition) passes fewer arguments than both the definition declares and the retail instructions read
                  (tools/p3/data/retail_sigs.tsv `ni`): the callee reads stack that nobody wrote. Every site the audits (audit_arity: the retail call site's own verdict) reviewed
                  is in config/abi_ledger.tsv.
  indirect-call   a call with NO arguments through a function pointer whose type has no parameter list (`s32 (*cb)();`, `typedef int (*NmCallback)();` and the fields and
                  variables declared with them): retail's `jalr` leaves the manager's own a0/a1 live and the callee reads them (nmContextManager(ctx)->itemExitCallback(): the callback
                  read a NULL node), and on the host a K&R `()` pushes nothing. Pointers whose declaration says `(void)` are not matched.

The facts are the text of the generated mirror (`<build>/gen/decomp/{src,include}`), so the check sees what the compiler sees after every mirror pass, on every target. The deep
versions (clang's AST, retail call sites) are the audits named above; `audit_callview.py --canon` and `audit_indirect.py` list what this cannot see.

    python tools/p3/callshape.py --mirror <build>/gen/decomp [--root DIR]
    python tools/p3/callshape.py --selftest
"""
import argparse
import re
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
ARITY = "tools/p3/data/callee_arity.tsv"
SIGS = "tools/p3/data/retail_sigs.tsv"
ADDR_NAME = re.compile(r"^(?:FUN|func)_([0-9a-fA-F]{8})(?:_|$)")
IDENT_CALL = re.compile(r"\b([A-Za-z_]\w*)[ \t]*\(")
SKIP_WORDS = {"if", "while", "for", "switch", "return", "sizeof", "else", "do", "case", "defined", "typedef", "__attribute__", "__asm__", "asm", "__builtin_va_arg"}
FLOAT_BASE = {"float": "f", "f32": "f", "double": "d", "f64": "d"}
Q_BASE = {"u64", "s64", "uint64_t", "int64_t", "Uint64", "Sint64", "u128", "s128"}
QUALS = {"const", "volatile", "unsigned", "signed", "struct", "union", "enum", "register", "extern", "static", "inline", "restrict", "__restrict"}


_STRIP = re.compile(r"/\*.*?\*/|//[^\n]*|\"(?:\\.|[^\"\\\n])*\"|'(?:\\.|[^'\\\n])*'", re.S)


def _blank(m):
    s = m.group(0)
    if s[0] in "\"'":
        return s[0] + "x" * (len(s) - 2) + s[-1]        # a literal keeps its length, but no comma, parenthesis or name of it is read
    return re.sub(r"[^\n]", " ", s)


def strip_comments(text):
    """the text with /* */ and // comments blanked (newlines kept, so a line number survives) and the contents of string and character literals replaced by `x`"""
    return _STRIP.sub(_blank, text)


def match_paren(text, i):
    """index just past the `)` that closes the `(` at text[i], or -1"""
    depth, j, n, quote = 0, i, len(text), None
    while j < n:
        c = text[j]
        if quote:
            if c == chr(92):
                j += 1
            elif c == quote:
                quote = None
        elif c == '"' or c == "'":
            quote = c
        elif c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                return j + 1
        j += 1
    return -1


def split_top(s):
    parts, depth, cur, quote = [], 0, [], None
    j = 0
    while j < len(s):
        c = s[j]
        if quote:
            cur.append(c)
            if c == chr(92):
                j += 1
                cur.append(s[j] if j < len(s) else "")
            elif c == quote:
                quote = None
        elif c == '"' or c == "'":
            quote = c
            cur.append(c)
        else:
            if c in "([{":
                depth += 1
            elif c in ")]}":
                depth -= 1
            if c == "," and depth == 0:
                parts.append("".join(cur).strip())
                cur = []
            else:
                cur.append(c)
        j += 1
    tail = "".join(cur).strip()
    if tail or parts:
        parts.append(tail)
    return parts


def float_types(texts):
    """{typedef name: 'f' / 'd'} of float / double (f32, RwReal, Float32, ...): a closure over `typedef <float type> <name>;` in the mirror's text"""
    ft = dict(FLOAT_BASE)
    rx = re.compile(r"\btypedef[ \t]+(?:const[ \t]+)?(\w+)[ \t]+(\w+)[ \t]*;")
    pairs = [(m[1], m[2]) for t in texts for m in rx.finditer(t)]
    for _ in range(4):
        grew = False
        for base, name in pairs:
            if base in ft and name not in ft:
                ft[name] = ft[base]
                grew = True
        if not grew:
            break
    return ft


def kind_of_param(p, ft, ptrs):
    """'f' float, 'd' double, 'q' 64-bit integer, 'p' pointer, 'i' any other word; None for `...`"""
    p = p.strip()
    if p == "...":
        return None
    if "(" in p or "*" in p or "[" in p:
        return "p"
    words = [w for w in re.findall(r"[A-Za-z_]\w*", p) if w not in QUALS]
    # `f32 x` / `f32`: the type is the first word; a lone word is the type of an unnamed parameter
    t = words[0] if words else "int"
    if t in ptrs:
        return "p"
    if t in ft:
        return ft[t]
    if t in Q_BASE or (t == "long" and "long" in words[1:2]):
        return "q"
    return "i"


def parse_params(ptext, ft, ptrs):
    """(kinds, variadic) of a parameter list text; kinds None for an unprototyped `()`"""
    p = ptext.strip()
    if p == "":
        return None, False
    if p == "void":
        return [], False
    ks, va = [], False
    for part in split_top(p):
        k = kind_of_param(part, ft, ptrs)
        if k is None:
            va = True
        else:
            ks.append(k)
    return ks, va


def slot(k):
    """the class of a parameter for the position test: f (a float word), w (a double or a 64-bit integer: two words either way, one soft-double libm wrapper takes the bits as a u64), i (any other word)"""
    return "f" if k == "f" else "w" if k in ("d", "q") else "i"


def same_slots(a, b):
    n = min(len(a), len(b))
    return all(x == y or "w" in (x, y) for x, y in zip(a[:n], b[:n]))


# ---------------------------------------------------------------------------------------------------------- the mirror

def read_mirror(mirror):
    """({relative path: comment-stripped text}, {function name: retail address}) of the mirror's units and headers; the names are those the decomp's `// FUN_<addr>` markers
    introduce (`btlBossCameraUpdateStateSkillReciteP` is 0x002E5040), the rest of the symbol lists are added by load_names"""
    sys.path.insert(0, str(ROOT / "tools"))
    import gen_port
    out, marked = {}, {}
    mirror = Path(mirror)
    for sub in ("src", "include"):
        for p in sorted((mirror / sub).rglob("*")):
            if p.suffix in (".c", ".h") and p.is_file():
                raw = p.read_text(encoding="utf-8", errors="replace")
                out[p.relative_to(mirror).as_posix()] = strip_comments(raw)
                if sub == "src" and "FUN_" in raw:
                    for mk in gen_port.MARKER_RE.finditer(raw):
                        if "no prototype:" in raw[mk.end():mk.end() + 120]:
                            continue                  # a marker whose function the unit does not define (`/* no prototype: func_004bad50 */`): the next definition is not its
                        n = gen_port.marker_definition_name(raw, mk.end())
                        if n:
                            marked.setdefault(n, int(mk.group(1), 16))
    return out, marked


def load_names(root, marked=None):
    """name -> address for the functions of the decomp's symbol lists and the port's own lists (abi_lib.load_symbols) and the markers of the mirror, beyond the FUN_/func_ spellings"""
    sys.path.insert(0, str(ROOT / "tools" / "p3"))
    import abi_lib
    syms = abi_lib.load_symbols(Path(root) / "decomp")
    names = {n: a for n, (a, isfn) in syms.items() if isfn}
    for n, a in (marked or {}).items():
        names.setdefault(n, a)
    return names


def load_arity(root):
    out = {}
    p = Path(root) / ARITY
    if p.is_file():
        for line in p.read_text(encoding="utf-8").splitlines():
            if line and not line.startswith("#"):
                f = line.split("\t")
                out[int(f[0], 16)] = f[1]
    return out


def load_ni(root):
    out = {}
    p = Path(root) / SIGS
    if p.is_file():
        for line in p.read_text(encoding="utf-8").splitlines():
            if line and not line.startswith(("#", "addr")):
                f = line.split("\t")
                out[int(f[0], 16)] = int(f[2])
    return out


def address_of(name, names):
    m = ADDR_NAME.match(name)
    if m:
        return int(m.group(1), 16)
    return names.get(name)


DECL_PRE = re.compile(r"(?:^|[;{}\n])[ \t]*(?:extern[ \t]+|static[ \t]+|inline[ \t]+)*(?:(?:const|unsigned|signed|struct|enum|volatile)[ \t]+)*[A-Za-z_]\w*(?:[ \t]*\*+[ \t]*|[ \t]+)(?:const[ \t]+)?\**[ \t]*$")
NOT_DECL = re.compile(r"\b(?:return|else|case|goto|sizeof|do)[ \t]*$")


def scan(texts, names, ft, ptrs):
    """declarations / definitions and calls of every function spelled by a retail address: (decls, calls)
    decl: dict(addr, name, file, line, kinds, va, defn); call: dict(addr, name, file, line, nargs)"""
    decls, calls = [], []
    for rel, text in texts.items():
        if "(" not in text:
            continue
        for m in IDENT_CALL.finditer(text):
            name = m.group(1)
            if name in SKIP_WORDS:
                continue
            a = address_of(name, names)
            if a is None:
                continue
            op = m.end() - 1
            end = match_paren(text, op)
            if end < 0:
                continue
            pre = text[max(0, m.start() - 90):m.start()]
            tail = text[end:end + 60].lstrip()
            line = text.count(chr(10), 0, m.start()) + 1
            if DECL_PRE.search(pre) and not NOT_DECL.search(pre) and tail[:1] in (";", "{", ","):
                if tail.startswith("__asm__") or tail.startswith("__attribute__"):
                    continue
                kinds, va = parse_params(text[op + 1:end - 1], ft, ptrs)
                decls.append(dict(addr=a, name=name, file=rel, line=line, kinds=kinds, va=va, defn=tail[:1] == "{"))
            elif DECL_PRE.search(pre) and tail.startswith(("__asm__", "__attribute__")):
                continue
            else:
                args = split_top(text[op + 1:end - 1])
                calls.append(dict(addr=a, name=name, file=rel, line=line, nargs=len(args)))
    return decls, calls


def override_defs(root, names, ft, ptrs):
    """the definitions of the port's overrides (overrides/*.c: the generated translations and the carried twins, compiled apart from the mirror): decl dicts with defn=True. Their
    calls are not read (they follow the translator's convention, ints first), only what they define: a mirror spelling of the address is called against it."""
    out = []
    d = Path(root) / "overrides"
    if not d.is_dir():
        return out
    texts = {}
    for p in sorted(d.glob("*.c")):
        texts["overrides/" + p.name] = strip_comments(p.read_text(encoding="utf-8", errors="replace"))
    decls, _calls = scan(texts, {}, ft, ptrs)
    return [x for x in decls if x["defn"] and x["kinds"] is not None]


def order_findings(decls, calls, arity, odefs=()):
    found = []
    called = {}
    for c in calls:
        called.setdefault((c["file"], c["name"]), []).append(c)
    by_name, declared = {}, set()
    for c in calls:
        by_name.setdefault(c["name"], []).append(c)
    for d in decls:
        declared.add((d["file"], d["name"]))
    defs = {}
    for d in list(decls) + list(odefs):
        if d["defn"] and d["kinds"] is not None:
            defs.setdefault(d["addr"], []).append(d)
    seen = set()
    for d in decls:
        if d["kinds"] is None or not d["kinds"]:
            continue
        # used: a call in the file of the spelling, or (a header) a call anywhere that no declaration of the calling file overrides
        uses = called.get((d["file"], d["name"]), [])
        if d["file"].startswith("include/"):
            uses = [c for c in by_name.get(d["name"], ()) if (c["file"], d["name"]) not in declared]
        if not uses:
            continue
        refs = []
        cs = arity.get(d["addr"])
        if cs is not None:
            refs.append(("callee_arity.tsv", [("f" if ch == "f" else "i") for ch in cs]))
        for r in defs.get(d["addr"], []):
            if r is not d and not (r["file"] == d["file"] and r["line"] == d["line"]):
                refs.append(("%s:%d" % (r["file"], r["line"]), [slot(k) for k in r["kinds"]]))
        mine = [slot(k) for k in d["kinds"]]
        for src, ref in refs:
            if not same_slots(mine, ref):
                key = "%s:%s" % (d["file"], d["name"])
                if key in seen:
                    break
                seen.add(key)
                found.append(("call-order", key, "declared (%s) at line %d, %d call(s) (e.g. line %d): the float is in another position than in %s (%s)" % (
                    "".join(d["kinds"]), d["line"], len(uses), uses[0]["line"], src, "".join(ref))))
                break
    return found


def count_findings(calls, decls, arity, ni, odefs=()):
    found = {}
    odecl = {}
    for d in odefs:
        odecl.setdefault(d["addr"], d)
    for c in calls:
        cs = arity.get(c["addr"])
        n_def = len(cs) if cs is not None else None
        if n_def is None and c["addr"] in odecl:
            n_def = len(odecl[c["addr"]]["kinds"])          # defined by an override (not in the C table)
        r = ni.get(c["addr"])
        if n_def is None or r is None:
            continue
        need = min(n_def, r, 8)
        if c["nargs"] < need and not (c["nargs"] == 0 and n_def == 0):
            key = "%s:%s" % (c["file"], c["name"])
            e = found.setdefault(key, [need, c["nargs"], c["line"], 0, n_def, r])
            e[3] += 1
    return [("call-count", k, "%d call(s) (first at line %d) pass %d argument(s), the definition declares %d and retail reads %d" % (v[3], v[2], v[1], v[4], v[5])) for k, v in sorted(found.items())]


# ---------------------------------------------------------------------------------------------------------- pointers with no parameter list

def knr_pointer_names(texts):
    """(typedef names, {file: names declared in it}, member names) of function pointers declared with an empty parameter list `()`: `s32 (*cb)();`, `typedef int (*T)();` and
    every `T name` of such a typedef"""
    types = set()
    td = re.compile(r"\btypedef[^;{}()]*\(\s*\*\s*(\w+)\s*\)\s*\(\s*\)\s*;")
    dec = re.compile(r"\(\s*\*\s*(\w+)\s*(?:\[[^\]\n]*\]\s*)?\)\s*\(\s*\)")
    for t in texts.values():
        for m in td.finditer(t):
            types.add(m.group(1))
    per_file = {}
    members, prototyped = set(), set()
    decp = re.compile(r"\(\s*\*\s*(\w+)\s*(?:\[[^\]\n]*\]\s*)?\)\s*\(\s*(?!\))")
    tr = re.compile(r"\b(?:" + "|".join(map(re.escape, sorted(types))) + r")[ \t]+\**[ \t]*(\w+)[ \t]*(?:\[[^\]\n]*\][ \t]*)*[;,=)]") if types else None
    for rel, t in texts.items():
        mine = set()
        for m in dec.finditer(t):
            if not t[max(0, m.start() - 8):m.start()].rstrip().endswith("typedef"):
                mine.add(m.group(1))
        if tr:
            for m in tr.finditer(t):
                mine.add(m.group(1))
        mine -= types
        per_file[rel] = mine
        members |= mine
        for m in decp.finditer(t):                       # `(*name)(void)` / `(*name)(int, void *)`: the same member name declared with a parameter list elsewhere
            prototyped.add(m.group(1))
    # a member name that another struct declares with a parameter list is ambiguous without types (`callback`: ItfMes `(void)`, the shop background layer def's `()` member, `FclShopBgLayerDef::draw` since gate 554): the pointer-variable
    # findings of the file that declares them stay, the member findings of the shared names go
    return types, per_file, members - prototyped


TABLE_CALL_RE = re.compile(r"\b(g[A-Z]\w*)\[[^\]\n]*\]\.(\w+)\(\)")


def callee_start(t, i):
    """where the callee expression that ends at t[i] begins: identifiers, `->`, `.`, and balanced (...) / [...] groups"""
    j = i
    while j > 0:
        c = t[j - 1]
        if c.isalnum() or c == "_" or c == ".":
            j -= 1
        elif c == ">" and j >= 2 and t[j - 2] == "-":
            j -= 2
        elif c in ")]":
            depth, k = 0, j - 1
            while k >= 0:
                if t[k] in ")]":
                    depth += 1
                elif t[k] in "([":
                    depth -= 1
                    if depth == 0:
                        break
                k -= 1
            if k < 0:
                break
            j = k
        elif c in " \t":
            k = j - 1
            while k > 0 and t[k - 1] in " \t":
                k -= 1
            if k > 0 and (t[k - 1] == "." or (t[k - 1] == ">" and k >= 2 and t[k - 2] == "-")):
                j = k
            else:
                break
        else:
            break
    return j


def indirect_findings(texts):
    types, per_file, members = knr_pointer_names(texts)
    found = []
    tail = r"[ \t]*(?P<idx>(?:\[[^\]\n]*\][ \t]*)*)\([ \t]*\)"
    rxm = re.compile(r"(?P<arrow>(?:->|\.)[ \t]*)\b(?P<name>" + "|".join(map(re.escape, sorted(members, key=len, reverse=True))) + r")\b" + tail) if members else None
    for rel, t in texts.items():
        if rel.startswith("include/"):
            continue
        spots = []                                   # (start of the callee expression, end of the callee expression, name)
        if rxm:
            for m in rxm.finditer(t):                # a member: any struct's field of that name
                spots.append((callee_start(t, m.start("arrow")), m.end("idx"), m.group("name")))
            mine = per_file.get(rel, set())
            if mine:                                 # a pointer variable declared in this file
                rxl = re.compile(r"(?<![\w.>])(?P<name>" + "|".join(map(re.escape, sorted(mine, key=len, reverse=True))) + r")\b" + tail)
                for m in rxl.finditer(t):
                    spots.append((m.start("name"), m.end("idx"), m.group("name")))
        for s, e, name in spots:
            before = t[max(0, s - 90):s]
            if DECL_PRE.search(before) and not NOT_DECL.search(before):
                continue                             # a declaration `s32 (*checkFunc)()`: the declarator's own `()`
            if re.search(r"\(\s*\*\s*$", before):
                continue
            callee = re.sub(r"\s+", "", t[s:e])
            if TABLE_CALL_RE.search(callee + "()"):
                continue                             # the table-call rule's
            line = t.count(chr(10), 0, s) + 1
            found.append(("indirect-call", "%s:%s" % (rel, callee), "line %d: `%s()` calls a function pointer declared with no parameter list and passes nothing: retail's jalr keeps the caller's a0..a3" % (line, callee)))
        # `((T)expr)()` through a K&R function-pointer typedef
        for ty in types:
            for m in re.finditer(r"\(\s*\(\s*" + re.escape(ty) + r"\s*\)", t):
                op = m.start()
                end = match_paren(t, op)
                if end > 0 and re.match(r"[ \t]*\([ \t]*\)", t[end:end + 20]):
                    line = t.count(chr(10), 0, op) + 1
                    callee = re.sub(r"\s+", "", t[op:end])
                    found.append(("indirect-call", "%s:%s" % (rel, callee), "line %d: a `%s` cast called with no arguments" % (line, ty)))
    return found


def _stamp(mirror, root):
    """a digest of what findings() reads (names, sizes and modification times of the mirror's sources and headers, the override sources, the two data tables, the symbol lists and this file)"""
    import hashlib
    h = hashlib.sha1()
    mirror, root = Path(mirror), Path(root)
    paths = [p for sub in ("src", "include") for p in (mirror / sub).rglob("*") if p.suffix in (".c", ".h")]
    paths += sorted((root / "overrides").glob("*.c")) + [root / ARITY, root / SIGS, Path(__file__), ROOT / "tools" / "gen_port.py", ROOT / "tools" / "p3" / "abi_lib.py"]
    for sub in ("decomp/config", "config"):
        paths += sorted((root / sub).glob("*symbol*.txt"))
    for p in sorted(paths):
        try:
            st = p.stat()
        except OSError:
            continue
        h.update(("%s %d %d\n" % (p.as_posix(), st.st_size, st.st_mtime_ns)).encode())
    return h.hexdigest()


def findings(mirror, root=ROOT, cache=None):
    """the findings (check, key, why); `cache`: a file that holds the answer for an unchanged mirror (the build runs this on every build, about 10 s cold)"""
    stamp = None
    if cache:
        import json
        stamp = _stamp(mirror, root)
        try:
            c = json.loads(Path(cache).read_text(encoding="utf-8"))
            if c.get("stamp") == stamp:
                return [tuple(x) for x in c["findings"]]
        except (OSError, ValueError, KeyError):
            pass
    out = _findings(mirror, root)
    if cache:
        try:
            Path(cache).write_text(json.dumps({"stamp": stamp, "findings": out}), encoding="utf-8")
        except OSError:
            pass
    return out


def _findings(mirror, root):
    texts, marked = read_mirror(mirror)
    if not texts:
        return []
    root = Path(root)
    names = load_names(root, marked)
    ft = float_types(texts.values())
    ptrs = set()
    for t in texts.values():
        for m in re.finditer(r"\btypedef[^;{}()]*\(\s*\*\s*(\w+)\s*\)\s*\(", t):
            ptrs.add(m.group(1))
    decls, calls = scan(texts, names, ft, ptrs)
    arity, ni = load_arity(root), load_ni(root)
    odefs = override_defs(root, names, ft, ptrs)
    out = order_findings(decls, calls, arity, odefs) + count_findings(calls, decls, arity, ni, odefs) + indirect_findings(texts)
    uniq, seen = [], set()
    for f in out:
        if (f[0], f[1]) not in seen:
            seen.add((f[0], f[1]))
            uniq.append(f)
    return uniq


# ---------------------------------------------------------------------------------------------------------- self test

SELFTEST_FILES = {
    # the fusion's float-first RwMatrixRotate (class 10, 2026-12-08): the angle first in the unit's extern, matrix first in the callee's row
    "src/fusion.c": "extern void FUN_004c31b0(f32, void *, void *, s32);\nvoid fx(void *m, void *t)\n{\n    FUN_004c31b0(180.0f, m, t, 0);\n}\n",
    # the sequence manager's exit hook and the node callbacks: a K&R pointer called with nothing
    "include/nm.h": "typedef int (*NmCallback)();\ntypedef struct NmMgr { NmCallback itemExitCallback; int (*other)(void); } NmMgr;\nNmMgr *nmContextManager(void *ctx);\n",
    "src/nmcmd.c": "#include \"nm.h\"\nvoid hook(void *ctx, void *node)\n{\n    nmContextManager(ctx)->itemExitCallback();\n    nmContextManager(ctx)->other();\n}\n",
    "src/nmseq.c": "#include \"nm.h\"\nint seq(void *ctx, void **params)\n{\n    return ((NmCallback)params[0])();\n}\n",
    # a K&R call with fewer arguments than the definition and the retail registers
    "src/knr.c": "void func_00540ea8();\nvoid vint(void)\n{\n    func_00540ea8();\n}\n",
    # clean spellings
    "src/clean.c": "extern void FUN_004c31b0(void *, void *, f32, s32);\nvoid ok(void *m, void *t)\n{\n    FUN_004c31b0(m, t, 180.0f, 0);\n}\n",
}
SELFTEST_ARITY = "004c31b0\tppfi\n00540ea8\ti\n"
SELFTEST_SIGS = "004c31b0\t240\t3\t1\t2\t0\ti\t0\t0\t11\t126\t0\tv\t0\t1\t0\t-\n00540ea8\t12\t1\t0\t0\t0\tv\t0\t0\t1\t1\t0\tv\t0\t1\t0\t-\n"


def selftest(quiet=False):
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        for rel, body in SELFTEST_FILES.items():
            p = td / "mirror" / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(body, encoding="utf-8")
        (td / "tools" / "p3" / "data").mkdir(parents=True)
        (td / ARITY).write_text(SELFTEST_ARITY, encoding="utf-8")
        (td / SIGS).write_text(SELFTEST_SIGS, encoding="utf-8")
        (td / "decomp" / "config").mkdir(parents=True)
        got = findings(td / "mirror", td)
    keys = {(c, k) for c, k, _ in got}
    want = {("call-order", "src/fusion.c:FUN_004c31b0"), ("indirect-call", "src/nmcmd.c:nmContextManager(ctx)->itemExitCallback"),
            ("indirect-call", "src/nmseq.c:((NmCallback)params[0])"), ("call-count", "src/knr.c:func_00540ea8")}
    bad = keys ^ want
    if bad:
        print("callshape selftest FAILED: unexpected / missing %s" % sorted(bad))
        for f in got:
            print("  ", f)
        return 1
    if quiet:
        return 0
    print("callshape selftest: ok (%d findings, the 4 expected, the clean spelling and the `(void)` pointer are not reported)" % len(got))
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mirror", default="")
    ap.add_argument("--root", default=str(ROOT))
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()
    if a.selftest:
        sys.exit(selftest())
    for c, k, why in findings(a.mirror, a.root):
        print("%s %s: %s" % (c, k, why))


if __name__ == "__main__":
    main()
