#!/usr/bin/env python3
"""bridge.generate: the checked site generator of the Orpheus mod API (docs/p3/MODAPI.md "Sites").

A site is a small, reviewed insertion into the port's mirror of the decomp (never into the decomp): a guarded call from one
statement of one game function into the linked mod host (src/platform/mod/). It is described by one row of
config/modapi/sites.tsv and is placed only when ALL of these still hold on the final mirror text:

    owner      the mirror unit (after the unity parts are pasted in) that holds the function
    marker     its `// FUN_<addr>` line, exactly once in the whole mirror (an override, a strip or a second static copy is a failure)
    signature  the function's name and parameter TYPES (parameter names are not part of it: a rename is not drift)
    anchor     one statement of the body (whitespace-normalised, one line), found exactly `count` times in the body
    context    a hash of each occurrence's anchor plus the two non-blank lines before and after it (whitespace-normalised)
    names      every identifier of the inserted call that is not a p3m_ bridge name exists in the unit

Line numbers and addresses alone are never used. Any mismatch stops the build (also when the mirror contracts are off): the
message says which check failed, the text that is there now, and its new context hash, for a reviewed `rekey`.
The pass runs after the late fixes, the widescreen rows and the zero initialisers, before contracts.finish() and publication.
After the RenderWare clean step, verify_published() checks that every placed site is still in the text that is compiled.

Output: BUILD/modapi_manifest.tsv (`site` rows: where each insertion went and its hashes; `skip` rows: sites the table
disables, with the reason; one `abi` row: the bridge ABI version and the hash of the declarations the units get; one `cap` row
per p3m_on() capability bit of include/p3mod/site_bridge.h with the number of site rows it guards: every row must be guarded by exactly
one defined bit and call only declared bridge functions, so the sites and the host share one capability catalogue).

    python tools/p3/modapi_sites.py check  --decomp DIR      the rows against a decomp's own text (no mirror passes): what drifts
    python tools/p3/modapi_sites.py rekey  --decomp DIR      print each row's anchor/context as found now (for review; nothing is written)
    python tools/p3/modapi_sites.py rekey-apply --decomp DIR rewrite the context hashes of rows whose owner/marker/signature/anchor
                                                             cardinality still match (prints old -> new for the review); other drift refuses
    python tools/p3/modapi_sites.py selftest
"""
import argparse
import hashlib
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
TABLE = ROOT / "config" / "modapi" / "sites.tsv"
RAND_TABLE = ROOT / "config" / "modapi" / "rand_sites.tsv"
RAND_CALLEE = "datCalcRand"          # the battle's random number function (FUN_002ffbc0): every call of it is a draw site
RAND_DEF_MARKER = "002ffbc0"
RAND_CALL = re.compile(r"\b" + RAND_CALLEE + r"\s*\(")
RAND_PURPOSES = {"formula": 1, "ai": 2, "order": 3, "voice": 4, "camera": 5, "setup": 6, "turn": 7, "reward": 8, "anim": 9, "skill": 10,
                 "field": 11}   # include/p3mod/abi0.h P3M_RANDP_*
RAND_SITE = "p3m_on(8u) ? p3m_rand_site(%d, %d, %s) : (%s)"
BRIDGE_H = ROOT / "include" / "p3mod" / "site_bridge.h"
MARK = re.compile(r"^[ \t]*//[ \t]*FUN_([0-9A-Fa-f]{8})\b[^\n]*$", re.M)
WORD = re.compile(r"(?<![\w.])[A-Za-z_]\w*")  # not the suffix of a number (1u, 0x1f)
C_WORDS = {"if", "else", "return", "int", "unsigned", "void", "char", "short", "long", "const", "sizeof", "while", "for",
           "do", "switch", "case", "break", "continue", "struct", "signed", "float", "double"}
SENTINEL = "/* p3mod:site %s#%d */"


class SiteError(Exception):
    pass


def die(msg):
    raise SystemExit("modapi_sites: " + msg)


def norm(s):
    return " ".join(s.split())


def sha(s, n=16):
    return hashlib.sha256(s.encode("utf-8")).hexdigest()[:n]


def read_sites(path=TABLE):
    rows = []
    seen = set()
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        p = line.split("\t")
        if len(p) != 11:
            die(f"{path.name}:{n}: expected 11 tab-separated columns (id status unit marker signature anchor count where context call note), got {len(p)}")
        sid, status, unit, marker, signature, anchor, count, where, context, call, note = p
        if sid in seen:
            die(f"{path.name}:{n}: duplicate site id {sid}")
        seen.add(sid)
        if status != "site" and not status.startswith("skip:"):
            die(f"{path.name}:{n}: status must be `site` or `skip:<reason>`")
        if not re.fullmatch(r"FUN_[0-9a-fA-F]{8}", marker):
            die(f"{path.name}:{n}: marker must be FUN_<8 hex>")
        if not count.isdecimal() or int(count) < 1:
            die(f"{path.name}:{n}: count must be a positive integer")
        if where not in ("before", "after"):
            die(f"{path.name}:{n}: where must be before or after")
        ctx = context.split(",")
        if len(ctx) != int(count) or not all(re.fullmatch(r"[0-9a-f]{16}", c) for c in ctx):
            die(f"{path.name}:{n}: context must be {count} comma-separated 16-hex hashes")
        rows.append(dict(n=n, id=sid, status=status, unit=unit, marker=marker[4:].lower(), signature=norm(signature),
                         anchor=norm(anchor), count=int(count), where=where, context=ctx, call=call, note=note))
    return rows


# ---------------------------------------------------------------- C text helpers

def _skip_literal(text, i):
    if i >= len(text):
        return i
    two = text[i:i + 2]
    if two == "//":
        j = text.find("\n", i)
        return len(text) if j < 0 else j
    if two == "/*":
        j = text.find("*/", i + 2)
        return len(text) if j < 0 else j + 2
    c = text[i]
    if c in "\"'":
        j = i + 1
        while j < len(text) and text[j] != c:
            j += 2 if text[j] == "\\" else 1
        return j + 1
    return i


def _body_end(text, brace):
    depth = 0
    i = brace
    while i < len(text):
        j = _skip_literal(text, i)
        if j != i:
            i = j
            continue
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    raise SiteError("unbalanced braces")


def _strip_comments(s):
    out, i = [], 0
    while i < len(s):
        j = _skip_literal(s, i)
        if j != i and s[i:i + 2] in ("//", "/*"):
            out.append(" ")
            i = j
            continue
        out.append(s[i])
        i += 1
    return "".join(out)


def param_types(params):
    """'u16 skillId, DatUnit* source' -> 'u16, DatUnit*' (the last identifier of each parameter is its name)."""
    params = norm(params)
    if params in ("", "void"):
        return "void"
    out = []
    depth, cur = 0, ""
    parts = []
    for ch in params:
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        if ch == "," and depth == 0:
            parts.append(cur)
            cur = ""
        else:
            cur += ch
    parts.append(cur)
    for p in parts:
        p = norm(p)
        if p == "...":
            out.append(p)
            continue
        m = re.match(r"^(.*?)([A-Za-z_]\w*)(\s*(?:\[[^\]]*\]\s*)*)$", p)
        typ = p
        if m and m.group(1).strip() and not m.group(1).strip().endswith(("struct", "enum", "union")):
            typ = m.group(1) + m.group(3)
        out.append(norm(typ.replace("*", " * ")).replace(" *", "*").replace("* ", "*"))
    return ", ".join(out)


def find_function(text, addr):
    """(name, normalised signature, body_start, body_end) of the definition after `// FUN_<addr>`; SiteError otherwise."""
    marks = [m for m in MARK.finditer(text) if m.group(1).lower() == addr]
    if len(marks) != 1:
        raise SiteError(f"marker FUN_{addr} occurs {len(marks)} times in the unit (want 1)")
    m = marks[0]
    i = m.end()
    # the definition head: everything up to the first `{` outside comments/literals, skipping #pragma / comment lines
    while True:
        j = _skip_literal(text, i)
        if j != i:
            i = j
            continue
        if i >= len(text):
            raise SiteError(f"FUN_{addr}: no definition after the marker")
        if text[i] == "{":
            break
        if text[i] == ";":
            raise SiteError(f"FUN_{addr}: the marker is followed by a declaration, not a definition")
        i += 1
    head = _strip_comments(text[m.end():i])
    head = "\n".join(l for l in head.splitlines() if not l.strip().startswith("#"))
    hm = re.search(r"([A-Za-z_]\w*)\s*\((.*)\)\s*$", head, re.S)
    if not hm:
        raise SiteError(f"FUN_{addr}: cannot read the definition head {norm(head)[:80]!r}")
    name = hm.group(1)
    ret = norm(head[:hm.start()]).replace(" *", "*").replace("* ", "*")
    sig = f"{ret} {name}({param_types(hm.group(2))})"
    end = _body_end(text, i)
    return name, norm(sig), i, end


def anchors(body_lines, anchor):
    return [k for k, l in enumerate(body_lines) if norm(l) == anchor]


PORT_LINE = re.compile(r"^\{ extern [^{}]*\}$")


def context_line(l):
    """A line that counts as context: not blank, not a site of ours, not a one-line port hook of the mirror fixes
    (`{ extern T f(...); f(...); }`, e.g. the RNG diagnostics of config/mirror_fixes*.txt): the context is the decomp's."""
    s = norm(l)
    return bool(s) and not s.startswith("/* p3mod:site ") and not PORT_LINE.match(s)


def context_hash(body_lines, k):
    before = [norm(l) for l in body_lines[:k] if context_line(l)][-2:]
    after = [norm(l) for l in body_lines[k + 1:] if context_line(l)][:2]
    return sha("\n".join(before + [norm(body_lines[k])] + after)), before, after


def locate(text, row):
    """[(line index in text, indentation, context hash, before, after)] for the row; SiteError when a check fails."""
    name, sig, b0, b1 = find_function(text, row["marker"])
    if sig != row["signature"]:
        raise SiteError(f"signature drift: have {sig!r}, the table says {row['signature']!r}")
    first_line = text.count("\n", 0, b0)
    body_lines = text[b0:b1].split("\n")
    hits = anchors(body_lines, row["anchor"])
    # an anchor under a preprocessor conditional of the body may not be compiled: refuse it (the mirror has resolved the
    # decomp's NON_MATCHING gates already, so a conditional left in a body is the port's own)
    depth, conditional = 0, set()
    for k, l in enumerate(body_lines):
        s = l.strip()
        if re.match(r"#\s*if", s):
            depth += 1
        elif re.match(r"#\s*endif", s):
            depth = max(0, depth - 1)
        elif depth:
            conditional.add(k)
    if any(k in conditional for k in hits):
        raise SiteError(f"the anchor is under a preprocessor conditional in {name}: it may not be compiled")
    if len(hits) != row["count"]:
        raise SiteError(f"anchor occurs {len(hits)} times in {name} (want {row['count']}): {row['anchor'][:90]!r}")
    out = []
    for occ, k in enumerate(hits):
        h, before, after = context_hash(body_lines, k)
        if h != row["context"][occ]:
            raise SiteError(f"context drift at occurrence {occ + 1} of the anchor in {name}: hash {h} (table {row['context'][occ]}); "
                            f"now: {' | '.join(before)} || {row['anchor'][:60]} || {' | '.join(after)}")
        line = body_lines[k]
        out.append((first_line + k, line[:len(line) - len(line.lstrip())], h))
    # member names (after -> or .) are the compiler's to check: the field is in a header, not necessarily in the unit's text
    for w in set(WORD.findall(re.sub(r"(->|\.)\s*[A-Za-z_]\w*", "", re.sub(r'"[^"]*"', "", row["call"])))):
        if w.startswith(("p3m_", "P3M_")) or w in C_WORDS:
            continue
        if not re.search(r"\b" + re.escape(w) + r"\b", text):
            raise SiteError(f"the call names {w!r}, which the unit no longer has")
    return name, out


def bridge_decls():
    """The declarations a unit with sites gets (the extern lines of include/p3mod/site_bridge.h between its BEGIN/END marks)."""
    t = BRIDGE_H.read_text(encoding="utf-8")
    a, b = t.index("/* BEGIN UNIT DECLS */"), t.index("/* END UNIT DECLS */")
    return t[a:b + len("/* END UNIT DECLS */")] + "\n"


ON_DEF = re.compile(r"#define (P3M_ON_\w+) (\d+)u")
BRIDGE_CALL = re.compile(r"\b(p3m_\w+)\s*\(")


def on_bits():
    """the p3m_on() capability bits of include/p3mod/site_bridge.h: {value: name}"""
    return {int(v): n for n, v in ON_DEF.findall(BRIDGE_H.read_text(encoding="utf-8"))}


def call_capability(call, bits, decls):
    """A site's call is guarded first by p3m_on(<one P3M_ON_* bit of the bridge>u) and calls only functions the bridge declares.
    Returns (bit name, None) or (None, reason). Keeps the generated sites and the host's capability bits one catalogue."""
    m = re.match(r"if \(p3m_on\((\d+)u\)", call)
    if not m:
        return None, "the call must start with `if (p3m_on(<bit>u)` (a site is always guarded by one capability bit)"
    v = int(m.group(1))
    if v not in bits:
        return None, (f"p3m_on({v}u) is not one capability bit of include/p3mod/site_bridge.h (" +
                      ", ".join(f"{n}={b}" for b, n in sorted(bits.items())) + ")")
    declared = set(BRIDGE_CALL.findall(decls))
    for f in BRIDGE_CALL.findall(call):
        if f not in declared:
            return None, f"{f} is not declared between BEGIN/END UNIT DECLS of include/p3mod/site_bridge.h"
    return bits[v], None


def abi_version():
    t = BRIDGE_H.read_text(encoding="utf-8")
    m = re.search(r"#define P3M_SITE_ABI (\d+)", t)
    return int(m.group(1)) if m else -1


# ---------------------------------------------------------------- the draw sites (RNG consumer identity, X25)

def read_rand_sites(path=RAND_TABLE):
    """config/modapi/rand_sites.tsv: one row per game function that calls datCalcRand (every call of it is a draw site).
    Columns: cid status unit marker signature count context purpose note."""
    rows, seen, fns = [], set(), set()
    if not Path(path).exists():
        return rows
    for n, line in enumerate(Path(path).read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        p = line.split("\t")
        if len(p) != 9:
            die(f"{Path(path).name}:{n}: expected 9 tab-separated columns (cid status unit marker signature count context purpose note), got {len(p)}")
        cid, status, unit, marker, signature, count, context, purpose, note = p
        if not cid.isdecimal() or not 1 <= int(cid) <= 8000 or cid in seen:
            die(f"{Path(path).name}:{n}: cid must be a unique integer 1..8000")
        seen.add(cid)
        if status != "site" and not status.startswith("skip:"):
            die(f"{Path(path).name}:{n}: status must be `site` or `skip:<reason>`")
        if not re.fullmatch(r"FUN_[0-9a-fA-F]{8}", marker) or marker[4:].lower() in fns:
            die(f"{Path(path).name}:{n}: marker must be FUN_<8 hex>, once in the table")
        fns.add(marker[4:].lower())
        if not count.isdecimal() or not 1 <= int(count) <= 255:
            die(f"{Path(path).name}:{n}: count must be 1..255 (the ordinal is the low byte of the site id)")
        if not re.fullmatch(r"[0-9a-f]{16}", context):
            die(f"{Path(path).name}:{n}: context must be a 16-hex hash")
        if purpose not in RAND_PURPOSES:
            die(f"{Path(path).name}:{n}: purpose must be one of {', '.join(RAND_PURPOSES)}")
        rows.append(dict(n=n, cid=int(cid), status=status, unit=unit, marker=marker[4:].lower(), signature=norm(signature),
                         count=int(count), context=context, purpose=purpose, note=note))
    return rows


def _code_positions(text, lo, hi, pattern):
    """match starts of `pattern` in text[lo:hi] that are code (not in a comment or a literal)"""
    out, i = [], lo
    while i < hi:
        j = _skip_literal(text, i)
        if j != i:
            i = j
            continue
        m = pattern.match(text, i)
        if m and m.end() <= hi:
            out.append((m.start(), m.end()))
            i = m.end()
            continue
        i += 1
    return out


def _close_paren(text, open_end):
    """index of the `)` that closes the `(` ending at open_end"""
    depth, i = 1, open_end
    while i < len(text):
        j = _skip_literal(text, i)
        if j != i:
            i = j
            continue
        if text[i] == "(":
            depth += 1
        elif text[i] == ")":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    raise SiteError("unbalanced parentheses in a draw call")


def rand_calls(text, b0, b1):
    """[(start, argument start, argument end)] of every datCalcRand call of a body, in text order"""
    return [(s, e, _close_paren(text, e)) for s, e in _code_positions(text, b0, b1, RAND_CALL)]


def rand_context(text, b0, b1, calls):
    """the hash of the whitespace-normalised lines that hold the calls (a changed bound or a moved call is drift)"""
    seen, lines = set(), []
    for s, _, _ in calls:
        ls = text.rfind("\n", 0, s) + 1
        le = text.find("\n", s)
        le = len(text) if le < 0 else le
        if ls not in seen:
            seen.add(ls)
            lines.append(norm(text[ls:le]))
    return sha("\n".join(lines))


def rand_locate(text, row):
    """(function name, calls) of a rand row on this text; SiteError when owner/marker/signature/count/context drift"""
    name, sig, b0, b1 = find_function(text, row["marker"])
    if sig != row["signature"]:
        raise SiteError(f"signature drift: have {sig!r}, the table says {row['signature']!r}")
    calls = rand_calls(text, b0, b1)
    if len(calls) != row["count"]:
        raise SiteError(f"{name} has {len(calls)} {RAND_CALLEE} calls (the table says {row['count']})")
    h = rand_context(text, b0, b1, calls)
    if h != row["context"]:
        raise SiteError(f"context drift of the draw lines of {name}: hash {h} (table {row['context']})")
    return name, calls


def rand_rewrite(text, row, calls):
    """every call datCalcRand(X) -> datCalcRand(p3m_on(8u) ? p3m_rand_site(SITE, PURPOSE, X) : (X)). X is evaluated exactly once on
    either branch and before the mark is set, so a draw inside X (none today) is marked and consumed first. Innermost last-first."""
    for k in range(len(calls) - 1, -1, -1):
        s, a0, _ = calls[k]
        a1 = _close_paren(text, a0)    # (a later, inner call may have been rewritten already: its start is after a0)
        arg = text[a0:a1]
        new = RAND_SITE % (row["cid"] * 256 + k + 1, RAND_PURPOSES[row["purpose"]], arg, arg)
        text = text[:a0] + new + text[a1:]
    return text


def rand_scan(text):
    """every draw call of a unit: [(marker or None, line)] (the definition of datCalcRand has none)"""
    bodies = []
    for m in MARK.finditer(text):
        try:
            _, _, b0, b1 = find_function(text, m.group(1).lower())
        except SiteError:
            continue
        bodies.append((m.group(1).lower(), b0, b1))
    out = []
    for s, _ in _code_positions(text, 0, len(text), RAND_CALL):
        owner = next((mk for mk, b0, b1 in bodies if b0 < s < b1), None)
        if owner is None:
            # a prototype or the definition's own head is not a call
            ls = text.rfind("\n", 0, s) + 1
            le = text.find("\n", s)
            ln = text[ls:le if le >= 0 else len(text)]
            if re.match(r"^\s*(extern\s+)?u32\s+" + RAND_CALLEE + r"\s*\(\s*u32(\s+\w+)?\s*\)\s*[;{]?\s*$", ln):
                continue
        out.append((owner, text.count("\n", 0, s) + 1))
    return out


def generate_rand(texts, read, rows, units, errors, manifest, compiled=None):
    """place the draw sites of config/modapi/rand_sites.tsv; refuse a draw call in a function the table does not list.
    The owner is the row's unit, or, when that file is a unity part pasted into another compiled unit (the mirror's owner),
    the one compiled unit whose text has the row's marker."""
    placed = 0
    for row in rows:
        if row["status"] != "site":
            manifest.append(["rskip", str(row["cid"]), row["unit"], "FUN_" + row["marker"], row["status"][5:]])
            continue
        unit = row["unit"]
        if units is not None and unit not in units:
            hosts = [u for u, txt in (compiled or []) if any(m.group(1).lower() == row["marker"] for m in MARK.finditer(texts.get(u, txt)))]
            if len(hosts) != 1:
                errors.append(f"rand {row['cid']}: owner {unit} is not a compiled unit, and FUN_{row['marker']} is in {len(hosts)} compiled units {hosts[:3]}")
                continue
            unit = hosts[0]
        row = dict(row, unit=unit)
        text = read(row["unit"])
        if text is None:
            errors.append(f"rand {row['cid']}: owner {row['unit']} is not in the mirror")
            continue
        try:
            name, calls = rand_locate(text, row)
        except SiteError as e:
            errors.append(f"rand {row['cid']} ({row['unit']} FUN_{row['marker']}, rand_sites.tsv line {row['n']}): {e}")
            continue
        texts[row["unit"]] = rand_rewrite(text, row, calls)
        placed += len(calls)
        manifest.append(["rand", str(row["cid"]), row["unit"], "FUN_" + row["marker"], name, str(row["count"]), row["purpose"],
                         str(row["cid"] * 256 + 1), str(row["cid"] * 256 + row["count"]), row["context"]])
    return placed


def rand_completeness(all_texts, rows):
    """every draw call of every compiled unit is in a listed function (static half of 'every draw attributed')"""
    listed = {r["marker"] for r in rows}
    bad = []
    for unit, text in all_texts:
        for owner, ln in rand_scan(text):
            if owner is None:
                bad.append(f"{unit}:{ln}: a {RAND_CALLEE} call outside a function with a FUN_ marker")
            elif owner != RAND_DEF_MARKER and owner not in listed:
                bad.append(f"{unit}:{ln}: FUN_{owner} calls {RAND_CALLEE} but has no row in config/modapi/rand_sites.tsv (an unknown draw site)")
    return bad


# ---------------------------------------------------------------- the mirror pass

def generate(stage, manifest_path, table=TABLE, units=None, rand_table=RAND_TABLE, strict_calls=True):
    """Place every `site` row into the staged mirror, then rewrite every draw call of config/modapi/rand_sites.tsv; write the
    manifest. Dies on any drift, and on a draw call in a function the rand table does not list. `units`: the compiled units
    (gen_port.py read_units); a site's owner must be one of them."""
    stage = Path(stage)
    rows = read_sites(table)
    rand_rows = read_rand_sites(rand_table) if rand_table else []
    errors, manifest = [], []
    decls = bridge_decls()
    bits = on_bits()
    caps = {}
    texts = {}
    inserts = {}
    if rand_table and bits.get(8) != "P3M_ON_RAND":
        errors.append("the draw sites are guarded by p3m_on(8u), but bit 8 of include/p3mod/site_bridge.h is " + str(bits.get(8)))
    # a marker must be in exactly one compiled unit: a second static copy or an override elsewhere would split the entry paths
    all_units = sorted(p for p in (stage / "src").rglob("*.c"))
    for row in rows:
        if row["status"] != "site":
            manifest.append(["skip", row["id"], row["unit"], "FUN_" + row["marker"], row["status"][5:]])
            continue
        if (ROOT / "overrides" / f"{row['marker']}.c").exists() or (ROOT / "overrides" / f"{row['marker'].upper()}.c").exists():
            errors.append(f"{row['id']}: FUN_{row['marker']} is replaced by overrides/{row['marker']}.c (a site must be in the compiled owner)")
            continue
        if strict_calls:
            cap, why = call_capability(row["call"], bits, decls)
            if why:
                errors.append(f"{row['id']} (table line {row['n']}): {why}")
                continue
            caps[cap] = caps.get(cap, 0) + 1
        path = stage / row["unit"]
        if not path.is_file():
            errors.append(f"{row['id']}: owner {row['unit']} is not in the mirror")
            continue
        if units is not None and row["unit"] not in units:
            errors.append(f"{row['id']}: owner {row['unit']} is in the mirror but not a compiled unit (config/units.txt, excluded_units.txt)")
            continue
        text = texts.get(row["unit"])
        if text is None:
            text = texts[row["unit"]] = path.read_text(encoding="utf-8", errors="surrogateescape")
        try:
            name, places = locate(text, row)   # always against the unit as it was before any site went in
        except SiteError as e:
            errors.append(f"{row['id']} ({row['unit']} FUN_{row['marker']}, table line {row['n']}): {e}")
            continue
        for occ, (li, indent, h) in enumerate(places):
            # (line, before 0 / after 1, table order): insertions into one line keep the table's order
            inserts.setdefault(row["unit"], []).append(((li, 1 if row["where"] == "after" else 0, row["n"], occ),
                                                       indent + (SENTINEL % (row["id"], occ + 1)) + " " + row["call"]))
            manifest.append(["site", row["id"], row["unit"], "FUN_" + row["marker"], name, str(occ + 1), str(li + 1),
                             row["where"], sha(row["anchor"]), h, sha(row["call"])])
    for unit, items in inserts.items():
        lines = texts[unit].split("\n")
        for (li, after, _, _), ins in sorted(items, key=lambda x: x[0], reverse=True):
            lines.insert(li + 1 if after else li, ins)
        texts[unit] = "\n".join(lines)

    def read(unit):
        if unit not in texts:
            path = stage / unit
            if not path.is_file():
                return None
            texts[unit] = path.read_text(encoding="utf-8", errors="surrogateescape")
        return texts[unit]
    rand_placed = 0
    if rand_table:
        # the static half of "every draw has a consumer id": no draw call outside the table (checked on the pristine units)
        compiled = [str(p.relative_to(stage)).replace("\\", "/") for p in all_units]
        if units is not None:
            compiled = [u for u in compiled if u in units]
        compiled = [(u, texts[u] if u in texts else (stage / u).read_text(encoding="utf-8", errors="surrogateescape")) for u in compiled]
        errors += rand_completeness(compiled, rand_rows)
        rand_placed = generate_rand(texts, read, rand_rows, units, errors, manifest, compiled)
    if errors:
        die("site drift (the mirror no longer matches config/modapi/sites.tsv; review, then `tools/p3/modapi_sites.py rekey`):\n  " +
            "\n  ".join(errors))
    for unit, text in texts.items():
        if decls not in text:
            text = decls + text
        (stage / unit).write_text(text, encoding="utf-8", errors="surrogateescape")
    # uniqueness of each instrumented marker across the whole mirror
    wanted = {r["marker"] for r in rows if r["status"] == "site"}
    seen = {}
    for p in all_units:
        for m in MARK.finditer(p.read_text(encoding="utf-8", errors="surrogateescape")):
            a = m.group(1).lower()
            if a in wanted:
                seen.setdefault(a, []).append(str(p.relative_to(stage)).replace("\\", "/"))
    for a in sorted(wanted):
        if len(seen.get(a, [])) != 1:
            die(f"FUN_{a}: marker in {len(seen.get(a, []))} mirror units {seen.get(a)} (want exactly its owner)")
    manifest.sort(key=lambda r: (r[0], r[1], r[5] if r[0] == "site" else ""))
    manifest.append(["abi", "P3M_SITE_ABI", str(abi_version()), sha(decls), str(sum(1 for r in manifest if r[0] == "site"))])
    manifest.append(["rabi", RAND_CALLEE, str(rand_placed), sha(RAND_SITE), str(sum(1 for r in manifest if r[0] == "rand"))])
    # the capability bits this mirror uses: one row per P3M_ON_* bit of the bridge, with the number of site rows it guards
    for v, name in sorted(bits.items()):
        manifest.append(["cap", name, str(v), str(caps.get(name, 0)), "site rows"])
    hdr = "# kind\tid\tunit\tmarker\tfunction|reason\toccurrence\tline\twhere\tanchor_sha\tcontext_sha\tcall_sha (tools/p3/modapi_sites.py)\n"
    Path(manifest_path).write_text(hdr + "".join("\t".join(r) + "\n" for r in manifest), encoding="utf-8")
    return sum(1 for r in manifest if r[0] == "site"), sum(1 for r in manifest if r[0] == "skip")


def verify_published(stage, manifest_path):
    """After every later step (RenderWare clean strips): each placed site is still in its unit exactly once."""
    stage = Path(stage)
    missing = []
    want = {}
    for line in Path(manifest_path).read_text(encoding="utf-8").splitlines():
        p = line.split("\t")
        if p[0] == "rand":
            want.setdefault(p[2], []).extend(range(int(p[7]), int(p[8]) + 1))
        if p[0] != "site":
            continue
        text = (stage / p[2]).read_text(encoding="utf-8", errors="surrogateescape") if (stage / p[2]).is_file() else ""
        s = SENTINEL % (p[1], int(p[5]))
        if text.count(s) != 1:
            missing.append(f"{p[1]}#{p[5]} in {p[2]} ({text.count(s)} copies)")
    for unit, ids in sorted(want.items()):
        text = (stage / unit).read_text(encoding="utf-8", errors="surrogateescape") if (stage / unit).is_file() else ""
        lost = [i for i in ids if f"p3m_rand_site({i}, " not in text]
        if lost:
            missing.append(f"{len(lost)} of {len(ids)} draw sites in {unit} (site ids {lost[:5]}...)")
    if missing:
        die("sites lost after placement (a later mirror step stripped or duplicated them): " + ", ".join(missing))


# ---------------------------------------------------------------- tools

def cmd_apply_rekey(decomp, table=TABLE):
    """Rewrite ONLY the context column of rows whose owner, marker, signature and anchor cardinality still match `decomp`
    (the reviewed rebase step); every other drift stays a failure. Prints each changed row with its old and new context."""
    rows = {r["n"]: r for r in read_sites(table)}
    lines = table.read_text(encoding="utf-8").split("\n")
    changed = refused = 0
    for n, row in rows.items():
        path = Path(decomp) / row["unit"]
        try:
            text = path.read_text(encoding="utf-8", errors="replace")
            name, sig, b0, b1 = find_function(text, row["marker"])
            if sig != row["signature"]:
                raise SiteError(f"signature drift: {sig!r}")
            body_lines = text[b0:b1].split("\n")
            hits = anchors(body_lines, row["anchor"])
            if len(hits) != row["count"]:
                raise SiteError(f"anchor occurs {len(hits)} times (want {row['count']})")
        except (SiteError, OSError) as e:
            print(f"REFUSED {row['id']}: {e}")
            refused += 1
            continue
        new = [context_hash(body_lines, k) for k in hits]
        ctx = ",".join(h for h, _, _ in new)
        if ctx != ",".join(row["context"]):
            p = lines[n - 1].split("\t")
            p[8] = ctx
            lines[n - 1] = "\t".join(p)
            changed += 1
            for h, before, after in new:
                print(f"REKEY {row['id']}: {h}  {' | '.join(before)} || {row['anchor'][:60]} || {' | '.join(after)}")
    if refused:
        print(f"modapi_sites: {refused} rows refused: NOTHING written (rekey-apply is all or nothing; fix those rows by hand, then run it again)")
        return 1
    table.write_text("\n".join(lines), encoding="utf-8")
    print(f"modapi_sites: rekeyed {changed} rows, refused 0")
    return 0


RAND_PURPOSE_RULES = [   # (function name regex, purpose) for rand-init; the first match wins; reviewed in the table afterwards
    (r"^datCalcRollEnemySpoils$|^btlTargetAddEnemyRewards$|^btlTargetRollShuffleTime$|^datPersonaRollLevelUps$", "reward"),
    (r"^datCalcPickRandom|^btlAI|^btlScrCmd_AI|^btlTargetPickBadStatusCommand$|^btlBoss1B0Pick", "ai"),
    (r"^datCalc", "formula"),
    (r"^btlOrder|^btlTargetGetOpeningSide$", "order"),
    (r"^btlVoice|^btlBossVoice|^btlSoundUpdateRecordRequest$", "voice"),
    (r"^btlCamera|^btlBossCamera", "camera"),
    (r"^btlMainInit|^btlFormationCreateWork$|^btlActionCreate$|^btlRollPartyFatigue$", "setup"),
    (r"TurnTimer|BadStatus|^btlActionUpdateStateBad$|^btlActionRollEntersBadState$", "turn"),
    (r"Anim|IdlePartyMovement|ModelPacket|^mdl", "anim"),
    (r"^btlSkill|^btlActionUpdateState|^btlActionInitState|^btlEfficacy", "skill"),
]


def rand_rows_of(decomp):
    """every function of the decomp that calls datCalcRand: (unit, marker, name, signature, count, context)"""
    out = []
    for path in sorted(Path(decomp, "src").rglob("*.c")):
        text = path.read_text(encoding="utf-8", errors="replace")
        if RAND_CALLEE not in text:
            continue
        unit = "src/" + str(path.relative_to(Path(decomp, "src"))).replace("\\", "/")
        seen = []
        for owner, ln in rand_scan(text):
            if owner and owner != RAND_DEF_MARKER and owner not in seen:
                seen.append(owner)
        for mk in seen:
            name, sig, b0, b1 = find_function(text, mk)
            calls = rand_calls(text, b0, b1)
            out.append((unit, mk, name, sig, len(calls), rand_context(text, b0, b1, calls)))
    return out


def cmd_rand_init(decomp, table=RAND_TABLE):
    """(re)write the rand table from a decomp: keep the cid, purpose and status of functions already listed, add the new ones;
    print every change. Signature/count/context changes of listed rows are printed as DRIFT for review and written."""
    old = {r["marker"]: r for r in read_rand_sites(table)} if Path(table).exists() else {}
    nxt = max([r["cid"] for r in old.values()] + [0]) + 1
    lines = ["# The draw sites of the Orpheus mod API (docs/p3/MODAPI.md \"RNG consumer identity\"): every game function that calls datCalcRand.",
             "# tools/p3/modapi_sites.py rewrites each call datCalcRand(X) of a `site` row in the MIRROR to",
             "#   datCalcRand(p3m_on(8u) ? p3m_rand_site(SITE, PURPOSE, X) : (X))     SITE = cid * 256 + the call's ordinal in the function (1..count)",
             "# and refuses a datCalcRand call in a compiled function with no row (the static half of 'every draw has a consumer id').",
             "#   cid       stable numeric id of the function (never reused; new functions get new ids)",
             "#   status    `site`, or `skip:<reason>` (the calls stay unmarked: their draws have site 0, which the E0a checker refuses)",
             "#   unit marker signature   the owner, as in sites.tsv",
             "#   count     the number of datCalcRand calls in the body (in text order: the ordinals)",
             "#   context   16-hex sha256 of the whitespace-normalised lines that hold the calls",
             "#   purpose   the class a provider sees (include/p3mod/abi0.h P3M_RANDP_*): " + ", ".join(RAND_PURPOSES),
             "#   note      the function",
             "# `python tools/p3/modapi_sites.py rand-init --decomp DIR` rewrites it from a decomp (keeping ids, purposes and status)."]
    rows = []
    for unit, mk, name, sig, count, ctx in rand_rows_of(decomp):
        r = old.get(mk)
        if r:
            cid, status, purpose = r["cid"], r["status"], r["purpose"]
            for what, a, b in (("unit", r["unit"], unit), ("signature", r["signature"], sig), ("count", r["count"], count), ("context", r["context"], ctx)):
                if a != b:
                    print(f"DRIFT {cid} {name}: {what} {a} -> {b}")
        else:
            cid, status = nxt, "site"
            nxt += 1
            purpose = next((p for rx, p in RAND_PURPOSE_RULES if re.search(rx, name)), "skill")
            print(f"NEW   {cid} {name}: {count} calls, purpose {purpose}")
        rows.append((cid, "\t".join([str(cid), status, unit, "FUN_" + mk, sig, str(count), ctx, purpose, name])))
    gone = set(old) - {mk for _, mk, *_ in rand_rows_of(decomp)}
    for mk in sorted(gone):
        print(f"GONE  {old[mk]['cid']} FUN_{mk}: no draw call any more (row dropped; its cid is not reused)")
    Path(table).write_text("\n".join(lines + [r for _, r in sorted(rows)]) + "\n", encoding="utf-8")
    print(f"modapi_sites: rand table: {len(rows)} functions, {sum(int(r.split(chr(9))[5]) for _, r in rows)} draw sites")
    return 0


def cmd_rand_check(decomp, table=RAND_TABLE):
    bad = 0
    texts = {}
    for row in read_rand_sites(table):
        path = Path(decomp) / row["unit"]
        try:
            text = texts.setdefault(row["unit"], path.read_text(encoding="utf-8", errors="replace"))
            rand_locate(text, row)
        except (SiteError, OSError) as e:
            print(f"DRIFT rand {row['cid']}: {e}")
            bad += 1
    rows = read_rand_sites(table)
    for msg in rand_completeness([(str(p.relative_to(decomp)).replace("\\", "/"), p.read_text(encoding="utf-8", errors="replace"))
                                  for p in sorted(Path(decomp, "src").rglob("*.c"))], rows):
        print("UNLISTED " + msg)
        bad += 1
    print(f"modapi_sites: rand table: {len(rows) - bad if bad < len(rows) else 0} rows match, {bad} problems")
    return 1 if bad else 0


def cmd_check(decomp, rekey=False, table=TABLE):
    rows = read_sites(table)
    bad = 0
    for row in rows:
        path = Path(decomp) / row["unit"]
        if not path.is_file():
            # a unity part: try the parts list (the raw decomp keeps them separate)
            print(f"DRIFT {row['id']}: {row['unit']} not in {decomp}")
            bad += 1
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        try:
            name, sig, b0, b1 = find_function(text, row["marker"])
            body_lines = text[b0:b1].split("\n")
            hits = anchors(body_lines, row["anchor"])
            if rekey:
                print(f"{row['id']}\tsignature\t{sig}")
                for occ, k in enumerate(hits):
                    h, before, after = context_hash(body_lines, k)
                    print(f"{row['id']}\tcontext#{occ + 1}\t{h}\t{' | '.join(before)} || {row['anchor'][:60]} || {' | '.join(after)}")
                if len(hits) != row["count"]:
                    print(f"{row['id']}\tanchor\tfound {len(hits)} (table {row['count']})")
            locate(text, row)
            print(f"OK    {row['id']}: {name} ({row['count']} x {row['where']})")
        except SiteError as e:
            print(f"DRIFT {row['id']}: {e}")
            bad += 1
    print(f"modapi_sites: {len(rows) - bad} rows match, {bad} drift")
    return 1 if bad else 0


def selftest():
    unit = ("int x;\n// FUN_00100000\nstatic s32 f(u16 a, DatUnit* b)\n{\n    s32 w;\n    w = a + 1;\n    w = w * 2;\n"
            "    return w;\n}\n// FUN_00100100\nvoid g(void)\n{\n    w = w * 2;\n}\n")
    name, sig, b0, b1 = find_function(unit, "00100000")
    assert name == "f" and sig == "static s32 f(u16, DatUnit*)", sig
    lines = unit[b0:b1].split("\n")
    k = anchors(lines, "w = w * 2;")
    assert len(k) == 1
    h, _, _ = context_hash(lines, k[0])
    row = dict(marker="00100000", signature=sig, anchor="w = w * 2;", count=1, context=[h], call="p3m_x(w, a);")
    _, places = locate(unit, row)
    assert places[0][1] == "    "
    # a renamed parameter is not drift; a retyped one is
    assert find_function(unit.replace("u16 a", "u16 count").replace("a + 1", "count + 1"), "00100000")[1] == sig
    try:
        locate(unit.replace("u16 a", "u32 a"), row)
        raise AssertionError("retype not detected")
    except SiteError as e:
        assert "signature drift" in str(e)
    try:
        locate(unit.replace("    w = a + 1;", "    w = a + 2;"), row)
        raise AssertionError("context change not detected")
    except SiteError as e:
        assert "context drift" in str(e)
    try:
        locate(unit.replace("// FUN_00100100", "// FUN_00100000"), row)
        raise AssertionError("duplicate marker not detected")
    except SiteError as e:
        assert "occurs 2 times" in str(e)
    try:
        locate(unit, dict(row, call="p3m_x(w, missing_name);"))
        raise AssertionError("unknown name not detected")
    except SiteError as e:
        assert "missing_name" in str(e)
    locate(unit, dict(row, call="if (p3m_on(1u)) p3m_x(w, 0x1fu, b->member, b.field);"))
    # our own sites and the mirror fixes' one-line port hooks are not context
    hooked = unit.replace("    w = a + 1;\n", "    w = a + 1;\n    /* p3mod:site x#1 */ if (p3m_on(1u)) p3m_y();\n    { extern void p4pc_h(u32 v); p4pc_h(w); }\n")
    assert locate(hooked, row)[1][0][2] == h
    # generate(): two rows on neighbouring lines of one unit, both placed against the pristine text, in table order
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        stage = Path(tmp)
        (stage / "src").mkdir()
        (stage / "src" / "u.c").write_text(unit, encoding="utf-8")
        lines = unit[b0:b1].split("\n")
        h1 = context_hash(lines, anchors(lines, "w = a + 1;")[0])[0]
        h2 = context_hash(lines, anchors(lines, "w = w * 2;")[0])[0]
        tbl = stage / "sites.tsv"
        tbl.write_text("\t".join(["s1", "site", "src/u.c", "FUN_00100000", sig, "w = a + 1;", "1", "after", h1, "p3m_a(w);", "n"]) + "\n" +
                       "\t".join(["s2", "site", "src/u.c", "FUN_00100000", sig, "w = w * 2;", "1", "before", h2, "p3m_b(w);", "n"]) + "\n",
                       encoding="utf-8")
        placed, _ = generate(stage, stage / "m.tsv", tbl, rand_table=None, strict_calls=False)
        out = (stage / "src" / "u.c").read_text(encoding="utf-8")
        assert placed == 2 and out.index("p3m_a(w)") < out.index("p3m_b(w)") < out.index("w = w * 2;"), out
        verify_published(stage, stage / "m.tsv")
    # an anchor under a preprocessor conditional is refused; an owner that is not compiled is refused
    try:
        locate(unit.replace("    w = w * 2;\n", "#if P3_SOMETHING\n    w = w * 2;\n#endif\n"), row)
        raise AssertionError("conditional anchor not refused")
    except SiteError as e:
        assert "preprocessor" in str(e)
    with tempfile.TemporaryDirectory() as tmp:
        stage = Path(tmp)
        (stage / "src").mkdir()
        (stage / "src" / "u.c").write_text(unit, encoding="utf-8")
        tbl = stage / "sites.tsv"
        tbl.write_text("\t".join(["s2", "site", "src/u.c", "FUN_00100000", sig, "w = w * 2;", "1", "before", h2, "p3m_b(w);", "n"]) + "\n", encoding="utf-8")
        try:
            generate(stage, stage / "m.tsv", tbl, units=["src/other.c"], rand_table=None, strict_calls=False)
            raise AssertionError("an uncompiled owner was accepted")
        except SystemExit as e:
            assert "not a compiled unit" in str(e)
        # rekey-apply writes nothing when one row refuses
        tbl.write_text("\t".join(["s2", "site", "src/u.c", "FUN_00100000", sig, "w = w * 2;", "1", "before", "0" * 16, "p3m_b(w);", "n"]) + "\n" +
                       "\t".join(["s3", "site", "src/u.c", "FUN_00100000", "void f(void)", "w = w * 2;", "1", "before", "0" * 16, "p3m_b(w);", "n"]) + "\n",
                       encoding="utf-8")
        before = tbl.read_text(encoding="utf-8")
        assert cmd_apply_rekey(stage, tbl) == 1 and tbl.read_text(encoding="utf-8") == before
    # the draw sites: every datCalcRand call of a listed function is rewritten in place (innermost first); an unlisted one refuses
    runit = ("u32 datCalcRand(u32 max);\n// FUN_00200000\nstatic s32 h(u16 a)\n{\n    if (datCalcRand(100) < a) /* datCalcRand(9) */\n"
             "        return datCalcRand(datCalcRand(3) + (a ? 1 : 2));\n    return 0;\n}\n// FUN_00200100\nvoid z(void)\n{\n}\n")
    name, sig2, c0, c1 = find_function(runit, "00200000")
    calls = rand_calls(runit, c0, c1)
    assert len(calls) == 3 and [runit[s:s + 11] for s, _, _ in calls] == ["datCalcRand"] * 3, calls
    assert rand_scan(runit) == [("00200000", 5), ("00200000", 6), ("00200000", 6)], rand_scan(runit)
    rrow = dict(n=1, cid=7, status="site", unit="src/r.c", marker="00200000", signature=sig2, count=3,
                context=rand_context(runit, c0, c1, calls), purpose="ai", note="h")
    out = rand_rewrite(runit, rrow, rand_locate(runit, rrow)[1])
    assert "datCalcRand(p3m_on(8u) ? p3m_rand_site(1793, 2, 100) : (100))" in out, out
    assert ("datCalcRand(p3m_on(8u) ? p3m_rand_site(1794, 2, datCalcRand(p3m_on(8u) ? p3m_rand_site(1795, 2, 3) : (3)) + (a ? 1 : 2)) : "
            "(datCalcRand(p3m_on(8u) ? p3m_rand_site(1795, 2, 3) : (3)) + (a ? 1 : 2)))") in out, out
    assert "/* datCalcRand(9) */" in out and out.count("\n") == runit.count("\n")
    try:
        rand_locate(runit.replace("datCalcRand(100)", "datCalcRand(50)"), rrow)
        raise AssertionError("draw context drift not detected")
    except SiteError as e:
        assert "context drift" in str(e)
    try:
        rand_locate(runit.replace("    return 0;", "    return datCalcRand(2);"), rrow)
        raise AssertionError("a new draw call in a listed function not detected")
    except SiteError as e:
        assert "calls" in str(e)
    assert rand_completeness([("src/r.c", runit)], [rrow]) == []
    unl = rand_completeness([("src/r.c", runit.replace("void z(void)\n{\n}", "void z(void)\n{\n    datCalcRand(4);\n}"))], [rrow])
    assert len(unl) == 1 and "unknown draw site" in unl[0], unl
    with tempfile.TemporaryDirectory() as tmp:
        stage = Path(tmp)
        (stage / "src").mkdir()
        (stage / "src" / "r.c").write_text(runit, encoding="utf-8")
        (stage / "sites.tsv").write_text("", encoding="utf-8")
        rt = stage / "rand.tsv"
        rt.write_text("\t".join(["7", "site", "src/r.c", "FUN_00200000", sig2, "3", rrow["context"], "ai", "h"]) + "\n", encoding="utf-8")
        generate(stage, stage / "m.tsv", stage / "sites.tsv", rand_table=rt)
        assert (stage / "src" / "r.c").read_text(encoding="utf-8").count("? p3m_rand_site(") == 4   # the inner call is in both branches of the outer
        verify_published(stage, stage / "m.tsv")
        (stage / "src" / "r.c").write_text(runit.replace("void z(void)\n{\n}", "void z(void)\n{\n    datCalcRand(4);\n}"), encoding="utf-8")
        try:
            generate(stage, stage / "m.tsv", stage / "sites.tsv", rand_table=rt)
            raise AssertionError("an unlisted draw call was accepted")
        except SystemExit as e:
            assert "unknown draw site" in str(e), e
    # the capability bits: a site call is guarded by exactly one bridge bit and calls only declared bridge functions
    bits, decls = on_bits(), bridge_decls()
    assert bits.get(1) == "P3M_ON_ANY" and bits.get(8) == "P3M_ON_RAND", bits
    assert call_capability("if (p3m_on(4u)) p3m_trace(1, 0, 0, 0, 0);", bits, decls) == ("P3M_ON_TRACE", None)
    assert call_capability("if (p3m_on(32u)) p3m_barrier(1);", bits, decls) == ("P3M_ON_FACTS", None)
    assert "not one capability bit" in call_capability("if (p3m_on(64u)) p3m_trace(1, 0, 0, 0, 0);", bits, decls)[1]
    assert "not one capability bit" in call_capability("if (p3m_on(3u)) p3m_trace(1, 0, 0, 0, 0);", bits, decls)[1]
    assert "not declared" in call_capability("if (p3m_on(1u)) p3m_undeclared(1);", bits, decls)[1]
    assert "must start" in call_capability("p3m_trace(1, 0, 0, 0, 0);", bits, decls)[1]
    for r in read_sites():
        if r["status"] == "site":
            assert call_capability(r["call"], bits, decls)[1] is None, (r["id"], call_capability(r["call"], bits, decls))
    assert param_types("const char* fmt, ...") == "const char*, ..."
    assert param_types("void") == "void" and param_types("u8 buf[4]") == "u8 [4]"
    print("modapi_sites: selftest ok")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=("check", "rekey", "rekey-apply", "rand-init", "rand-check", "selftest"))
    ap.add_argument("--decomp", default=str(ROOT / "decomp"))
    ap.add_argument("--table", default=str(TABLE), help="the site table (default config/modapi/sites.tsv)")
    ap.add_argument("--rand-table", default=str(RAND_TABLE), help="the draw site table (default config/modapi/rand_sites.tsv)")
    a = ap.parse_args()
    table = Path(a.table)
    if a.cmd == "selftest":
        selftest()
        return 0
    if a.cmd == "rekey-apply":
        return cmd_apply_rekey(a.decomp, table)
    if a.cmd == "rand-init":
        return cmd_rand_init(a.decomp, Path(a.rand_table))
    if a.cmd == "rand-check":
        return cmd_rand_check(a.decomp, Path(a.rand_table))
    return cmd_check(a.decomp, rekey=a.cmd == "rekey", table=table)


if __name__ == "__main__":
    sys.exit(main())
