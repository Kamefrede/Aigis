#!/usr/bin/env python3
"""The 16:9 layout of the game, as source-level changes to the decomp mirror (docs/p3/WIDESCREEN.md).

The community PCSX2 widescreen patch for SLUS-21621 (pcsx2_patches, `[Widescreen 16:9]`; authors nemesis2000, devina, CeruleansBlue, Arapapa, The Calculator,
Alexankitty) is the SPECIFICATION: it names the values and behaviours of the retail game that change at 16:9 and by how much. Nothing of its MIPS code is used;
every row below is an ordinary C edit of the decomp's own source, guarded by `p3ws_active()` (src/platform/config/p3_widescreen.c: video.aspect is 16:9, or
auto on a 16:9 window), so the 4:3 build behaves exactly as without the rows.

config/widescreen_sites.tsv, one change per line (`#` starts a comment), tab separated:

    kind    patch rows (hex, comma list)    scope    nth    old    new    note

    kind   `lit`   old is a float/int literal; new is its 16:9 value: the text becomes `(p3ws_active() ? NEW : OLD)`
           `tlit`  the same for a title screen value: `(p3ws_title_active() ? NEW : OLD)`
           `stmt`  old is a C text of the function and new replaces it (`\\n` = newline; it must test p3ws_active() itself)
           `add`   new is appended to the end of the unit that holds the scope (an accessor of a unit's own variable)
    Rows apply in file order, each to the current text: the n-th occurrence of old then counts the replaced ones that no longer contain it.
    scope  `FUN_<ADDR>`  the function between the `// FUN_<ADDR>` marker and the next marker (the retail address names it)
           `name:<id>`   the definition of a function by name (a `static inline` helper that has no marker of its own)
    nth    which occurrence of `old` in the scope (1-based): the n-th literal in source order of the n-th retail instruction the patch changed

    python tools/p3/p3_widescreen.py --selftest
    python tools/p3/p3_widescreen.py --check [--decomp DIR] [--elf SLUS_216.21]
        applies every row to the decomp's own text in memory (nothing is written), and with --elf also checks each literal row's OLD value against the
        retail word the patch row replaces (the patch row's original `lui` immediate)
"""
import argparse
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
TABLE = ROOT / "config" / "widescreen_sites.tsv"
DECL = ("extern int p3ws_active(void);\nextern int p3ws_menu_open(void);\nextern int p3ws_fade_active(void);\n"
        "extern float p3ws_scene_fov(float);\nextern int p3ws_title_active(void);\n")
MARK = re.compile(r"^[ \t]*//[ \t]*FUN_([0-9A-Fa-f]{8})\b[^\n]*", re.M)


def read_rows(path=TABLE):
    rows = []
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        p = line.split("\t")
        if len(p) < 6 or p[0] not in ("lit", "tlit", "stmt", "add"):
            raise SystemExit(f"{path}:{n}: expected kind TAB rows TAB scope TAB nth TAB old TAB new [TAB note]")
        kind, addrs, scope, nth, old, new = p[:6]
        note = p[6] if len(p) > 6 else ""
        if not nth.isdecimal() or int(nth) < 1:
            raise SystemExit(f"{path}:{n}: nth must be a positive integer")
        rows.append(dict(n=n, kind=kind, addrs=[int(a, 16) for a in addrs.split(",") if a.strip()], scope=scope, nth=int(nth),
                         old=old.replace("\\n", "\n"), new=new.replace("\\n", "\n"), note=note))
    return rows


def _skip_literal(text, i):
    """Index after the string/char literal or comment that starts at i, or i unchanged."""
    c = text[i]
    two = text[i:i + 2]
    if two == "//":
        j = text.find("\n", i)
        return len(text) if j < 0 else j
    if two == "/*":
        j = text.find("*/", i + 2)
        return len(text) if j < 0 else j + 2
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
    raise SystemExit("unbalanced braces")


def extent(text, scope):
    """(start, end) of the scope inside text, or None."""
    if scope.startswith("FUN_"):
        want = scope[4:].lower()
        marks = list(MARK.finditer(text))
        for k, m in enumerate(marks):
            if m.group(1).lower() == want:
                return m.start(), marks[k + 1].start() if k + 1 < len(marks) else len(text)
        return None
    if scope.startswith("name:"):
        name = scope[5:]
        pat = re.compile(r"^[^\n;{}#]*\b" + re.escape(name) + r"\s*\([^;{}]*\)\s*\{", re.M)
        m = pat.search(text)
        if not m:
            return None
        brace = text.index("{", m.end() - 1)
        return m.start(), _body_end(text, brace)
    raise SystemExit(f"unknown scope {scope!r}")


def literal_re(old):
    return re.compile(r"(?<![\w.])" + re.escape(old) + r"(?![\w])")


def apply_row(text, row):
    """text with the row applied; None when the scope or the old text is not there."""
    ext = extent(text, row["scope"])
    if ext is None:
        return None, f"scope {row['scope']} not found"
    if row["kind"] == "add":
        return text.rstrip("\n") + "\n\n" + row["new"], None
    start, end = ext
    body = text[start:end]
    if row["kind"] in ("lit", "tlit"):
        hits = list(literal_re(row["old"]).finditer(body))
        if len(hits) < row["nth"]:
            return None, f"{row['scope']}: literal {row['old']} occurs {len(hits)} times, need #{row['nth']}"
        m = hits[row["nth"] - 1]
        test = "p3ws_title_active" if row["kind"] == "tlit" else "p3ws_active"
        new = f"({test}() ? {row['new']} : {row['old']})"
        body2 = body[:m.start()] + new + body[m.end():]
    else:
        idx = -1
        for _ in range(row["nth"]):
            idx = body.find(row["old"], idx + 1)
            if idx < 0:
                return None, f"{row['scope']}: text #{row['nth']} not found: {row['old'][:60]!r}"
        body2 = body[:idx] + row["new"] + body[idx + len(row["old"]):]
    return text[:start] + body2 + text[end:], None


def apply_rows(rows, read, write, files):
    """Apply every row; read(path)->text, write(path,text); files: relative .c paths. Returns (applied, errors)."""
    owner = {}
    names = {}
    texts = {}
    for f in files:
        t = read(f)
        texts[f] = t
        for m in MARK.finditer(t):
            owner.setdefault("FUN_" + m.group(1).upper(), f)
    errors = []
    touched = set()
    applied = 0
    for row in rows:
        scope = row["scope"]
        key = scope if not scope.startswith("FUN_") else "FUN_" + scope[4:].upper()
        f = owner.get(key)
        if f is None and scope.startswith("name:"):
            for g in files:
                if extent(texts[g], scope) is not None:
                    f = g
                    break
        if f is None:
            errors.append(f"config/widescreen_sites.tsv:{row['n']}: {scope} is in no unit")
            continue
        new, err = apply_row(texts[f], row)
        if err:
            errors.append(f"config/widescreen_sites.tsv:{row['n']}: {f}: {err}")
            continue
        texts[f] = new
        touched.add(f)
        applied += 1
    for f in sorted(touched):
        if DECL not in texts[f]:
            texts[f] = DECL + texts[f]
        write(f, texts[f])
    return applied, errors


def apply(stage, table=TABLE):
    """The mirror pass (tools/gen_port.py): the rows applied to the staged decomp text. Dies when a row does not match."""
    stage = Path(stage)
    rows = read_rows(table)
    files = sorted(str(p.relative_to(stage)).replace("\\", "/") for p in (stage / "src").rglob("*.c"))
    applied, errors = apply_rows(rows, lambda f: (stage / f).read_text(encoding="utf-8", errors="surrogateescape"),
                                 lambda f, t: (stage / f).write_text(t, encoding="utf-8", errors="surrogateescape"), files)
    if errors:
        raise SystemExit("widescreen rows that do not match the mirror:\n  " + "\n  ".join(errors))
    return applied


# ---------------------------------------------------------------- the check

def _elf_word(elf, addr):
    e_phoff = struct.unpack_from("<I", elf, 0x1c)[0]
    e_phentsize, e_phnum = struct.unpack_from("<HH", elf, 0x2a)
    for i in range(e_phnum):
        t, off, va, _, fsz, msz, _, _ = struct.unpack_from("<8I", elf, e_phoff + i * e_phentsize)
        if t == 1 and va <= addr < va + msz:
            return struct.unpack_from("<I", elf, off + addr - va)[0] if addr - va + 4 <= fsz else 0
    return None


def check(decomp, elf_path):
    rows = read_rows()
    files = sorted(str(p.relative_to(decomp)).replace("\\", "/") for p in (decomp / "src").rglob("*.c"))
    # the build splices overrides/<addr>.c over the decomp's function: a row on such a function is checked against the override's text
    over = {}
    for p in sorted((ROOT / "overrides").glob("*.c")):
        over["overrides/" + p.name] = "// FUN_%s\n" % p.stem.upper() + p.read_text(encoding="utf-8", errors="replace")
    files = list(over) + files
    applied, errors = apply_rows(rows, lambda f: over[f] if f in over else (decomp / f).read_text(encoding="utf-8", errors="replace"), lambda f, t: None, files)
    for e in errors:
        print("FAIL", e)
    if elf_path:
        elf = Path(elf_path).read_bytes()
        for row in rows:
            if row["kind"] not in ("lit", "tlit") or not row["addrs"]:
                continue
            try:
                want = float(row["old"].rstrip("f"))
            except ValueError:
                continue
            seen = []
            for a in row["addrs"]:
                w = _elf_word(elf, a)
                if w is not None and (w >> 26) == 0x0f and a < 0x5a2000:  # a lui of a float's high half
                    seen.append(struct.unpack("<f", struct.pack("<I", (w & 0xffff) << 16))[0])
            if seen and want not in seen:
                print(f"FAIL config/widescreen_sites.tsv:{row['n']}: retail loads {seen}, the row replaces {row['old']}")
                errors.append("x")
    print(f"p3_widescreen: {len(rows)} rows, {applied} apply to the decomp text, {len(errors)} problems")
    return 1 if errors else 0


def selftest():
    """The row kinds on a synthetic unit: in-order application, the n-th literal after earlier rows, `name:` scopes, `add`, and a row that no longer matches."""
    unit = ("// FUN_00100000\nvoid a(void)\n{\n    x = 428.0f;\n    y = 428.0f + w;\n    layout[2] = 1.0f;\n    layout[2] = 1.0f;\n}\n"
            "static inline void helper(int q)\n{\n    z = 100.0f - q;\n    w = 7.0f;\n}\n"
            "// FUN_00100100\nvoid b(void)\n{\n    helper(1);\n    x = 428.0f;\n}\n")
    rows = [
        dict(n=1, kind="lit", addrs=[], scope="FUN_00100000", nth=2, old="428.0f", new="480.0f", note=""),
        dict(n=2, kind="stmt", addrs=[], scope="FUN_00100000", nth=1, old="layout[2] = 1.0f;", new="layout[2] = (p3ws_active() ? 1.5f : 1.0f);", note=""),
        dict(n=3, kind="stmt", addrs=[], scope="FUN_00100000", nth=1, old="layout[2] = 1.0f;", new="layout[2] = (p3ws_active() ? 2.5f : 1.0f);", note=""),
        dict(n=4, kind="lit", addrs=[], scope="name:helper", nth=1, old="100.0f", new="22.0f", note=""),
        dict(n=6, kind="tlit", addrs=[], scope="name:helper", nth=1, old="7.0f", new="9.0f", note=""),
        dict(n=5, kind="add", addrs=[], scope="FUN_00100100", nth=1, old="", new="int p3ws_menu_open(void)\n{\n    return 1;\n}\n", note=""),
    ]
    out = {}
    applied, errors = apply_rows(rows, lambda f: out.get(f, unit), lambda f, t: out.__setitem__(f, t), ["u.c"])
    t = out["u.c"]
    assert not errors and applied == 6, (applied, errors)
    assert "x = 428.0f;" in t and "y = (p3ws_active() ? 480.0f : 428.0f) + w;" in t, "the 2nd literal of a, not the 1st, not b's"
    assert t.count("x = 428.0f;") == 2 and "FUN_00100100" in t
    assert "layout[2] = (p3ws_active() ? 1.5f : 1.0f);\n    layout[2] = (p3ws_active() ? 2.5f : 1.0f);" in t, "rows replace the first one left, in order"
    assert "z = (p3ws_active() ? 22.0f : 100.0f) - q;" in t
    assert "w = (p3ws_title_active() ? 9.0f : 7.0f);" in t, "a title value asks the title test"
    assert t.endswith("int p3ws_menu_open(void)\n{\n    return 1;\n}\n") and t.startswith(DECL)
    bad = [dict(n=9, kind="lit", addrs=[], scope="FUN_00100100", nth=2, old="428.0f", new="1.0f", note="")]
    _, errors = apply_rows(bad, lambda f: unit, lambda f, t: None, ["u.c"])
    assert errors and "occurs 1 times" in errors[0], errors
    print("p3_widescreen: selftest ok")
    return 0


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--decomp", default=str(ROOT / "decomp"))
    ap.add_argument("--elf", default="")
    a = ap.parse_args()
    sys.exit(selftest() if a.selftest else check(Path(a.decomp), a.elf) if a.check else 0)
