"""Persona 3 FES mirror pass and check: narrow integer results that a wider call path reads (class 20 of docs/p3/bug-classes.md).

A MIPS function returns a full register: MWCC zero- or sign-extends a `u8`/`s16`/`bool` result into $v0 before `jr ra` (btlCond_MYMP: `sltu $2,$2,$3; xori $2,$2,1`),
whatever type the caller reads it as. On x86 a function typed `u8` leaves its result in %al and the rest of %eax is whatever the code before left there
(btlCond_MYMP on i386: `imul 0xc(%ebp),%eax; cmp %eax,%ecx; setbe %al; ret`, with 40 * 66 = 0xa50 still above the byte). A caller that reads the result through a pointer
type that returns `s32` (the AI condition table, `gBtlAiConditionTable[kind].test(action, value)`) or through a wider declaration (`extern s32 f();`) then tests the stale
upper bytes: the party's AI took a different branch on the i386 builds than on the x64 build, whose register happened to be clean.

Two ways to read the result are possible: a caller that knows the narrow type extends it itself (gen_port.py `align_narrow_returns` gives the declarations of the direct calls the
definition's type), and a caller that does not (a function pointer, a retail data table patched with host addresses, a declaration in a header) needs the callee to return the
full register. This module does the second: every narrow-result definition whose address escapes (a retail data word holds it: config/retail_fnptr_words.txt; or its name appears
in the C text without a call) returns `int` / `unsigned int` on the host, with its `return expr;` truncated the way the narrow type did it (`return (u8)(expr);`), and every
declaration of the name takes the wider type.

    widen_escaping_narrow_returns(mirror, words_path)   the mirror pass (gen_port.py mirror, before align_narrow_returns)
    findings(mirror, root)                              the check (tools/p3/check_abi.py, `narrow-return`): what is still narrow and reachable wide
"""
import re
from pathlib import Path

# declared type -> the host's full-register type. Always `int`: the value of a u8/u16/bool result is non-negative either way, and an implicit declaration that precedes the
# prototype in a unit (`f(3, "x");` ... `extern int f(int, void *);`) is `int` already, so another spelling would conflict with it
NARROW = {
    "unsigned char": "int", "signed char": "int", "unsigned short": "int",
    "char": "int", "short": "int",
    "u8": "int", "s8": "int", "u16": "int", "s16": "int",
    "bool": "int", "_Bool": "int",
    "Uint8": "int", "Sint8": "int", "Uint16": "int", "Sint16": "int",
    "uint8_t": "int", "int8_t": "int", "uint16_t": "int", "int16_t": "int",
}
_TYPE_ALT = "|".join(sorted((re.escape(t) for t in NARROW), key=len, reverse=True))
DEF_RE = re.compile(r"^(?P<st>static[ \t]+)?(?P<ret>" + _TYPE_ALT + r")(?P<sp>[ \t]+)(?P<name>[A-Za-z_]\w*)(?P<open>[ \t]*\()", re.M)
WIDE_ALT = r"s32|u32|int|unsigned int|unsigned|Sint32|Uint32|s64|u64|long|unsigned long"
WIDE32 = ("unsigned int", "unsigned", "Sint32", "Uint32", "s32", "u32", "int")        # the 32-bit spellings a mirror declaration of a widened function may have
_UNIFY_ALT = "|".join(sorted((re.escape(t) for t in list(NARROW) + list(WIDE32)), key=len, reverse=True))
MARK_RE = re.compile(r"//[ \t]*(?:FUN|func)_([0-9a-fA-F]{8})")
ADDR_NAME_RE = re.compile(r"^(?:FUN|func)_([0-9a-fA-F]{8})$")



def _read(path):
    with open(path, "r", encoding="utf-8", errors="surrogateescape", newline="") as f:
        return f.read()


def _write(path, text):
    with open(path, "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
        f.write(text)


_BLANK_RE = re.compile(r"/\*.*?\*/|//[^\n]*|\"(?:\\.|[^\"\\\n])*\"|'(?:\\.|[^'\\\n])*'", re.S)
_WS_RE = re.compile(r"[^\n]")
_BLANK_CACHE = {}


def blank(text):
    """text with comments and string/char literals replaced by spaces (offsets and newlines kept)"""
    key = (len(text), hash(text))
    hit = _BLANK_CACHE.get(key)
    if hit is None:
        if len(_BLANK_CACHE) > 4096:
            _BLANK_CACHE.clear()
        hit = _BLANK_CACHE[key] = _BLANK_RE.sub(lambda m: _WS_RE.sub(" ", m.group(0)), text)
    return hit


def match_paren(text, open_idx):
    depth, i = 0, open_idx
    while i < len(text):
        c = text[i]
        if c in "([":
            depth += 1
        elif c in ")]":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def match_brace(text, open_idx):
    depth, i = 0, open_idx
    while i < len(text):
        c = text[i]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def read_words(path):
    """the set of retail code addresses that a retail data word holds, and word address -> code address"""
    targets, words = set(), {}
    for line in Path(path).read_text().splitlines():
        f = line.split()
        if len(f) == 2 and re.fullmatch(r"[0-9a-f]{8}", f[0]) and re.fullmatch(r"[0-9a-f]{8}", f[1]):
            words[int(f[0], 16)] = int(f[1], 16)
            targets.add(int(f[1], 16))
    return targets, words


def read_data_symbols(decomp):
    """(address, size, name) of the decomp's data symbols that carry a size, sorted: the tables that a word belongs to"""
    rows = []
    for fname in ("symbols_recovered.txt", "symbol_addrs.txt"):
        p = Path(decomp) / "config" / fname
        if not p.is_file():
            continue
        for line in p.read_text(errors="replace").splitlines():
            m = re.match(r"\s*(\w+)\s*=\s*0x([0-9a-fA-F]+);\s*//\s*type:data(?:\s+size:(0x[0-9a-fA-F]+|\d+))?", line)
            if m:
                rows.append((int(m[2], 16), int(m[3], 0) if m[3] else 0, m[1]))
    return sorted(rows)


def narrow_definitions(path_texts):
    """name -> list of {file, type, static, address (from the `// FUN_xxxxxxxx` marker or the name)} of every narrow-result definition"""
    defs = {}
    for path, text in path_texts.items():
        if path.suffix != ".c":
            continue
        plain = blank(text)
        for m in DEF_RE.finditer(plain):
            close = match_paren(plain, m.end() - 1)
            if close < 0 or not re.match(r"\s*\{", plain[close + 1:close + 40]):
                continue
            name = m["name"]
            addr = None
            nm = ADDR_NAME_RE.match(name)
            if nm:
                addr = int(nm[1], 16)
            else:
                marks = MARK_RE.findall(text[max(0, m.start() - 240):m.start()])
                if marks:
                    addr = int(marks[-1], 16)
            defs.setdefault(name, []).append({"file": path, "type": m["ret"], "static": bool(m["st"]), "address": addr, "start": m.start()})
    return defs


def other_definitions(path_texts, names):
    """names that some unit also defines with a type that is NOT narrow (a different function of the same file-local name): not safe to rewrite by name"""
    rx = re.compile(r"^(?:static[ \t]+)?(?:(?:const|unsigned|signed|struct)[ \t]+)?(?!" + _TYPE_ALT + r"\b)[A-Za-z_][\w \t\*]*?[ \t\*](" + "|".join(map(re.escape, sorted(names))) + r")[ \t]*\(", re.M)
    out = set()
    for path, text in path_texts.items():
        if path.suffix != ".c":
            continue
        plain = blank(text)
        for m in rx.finditer(plain):
            close = match_paren(plain, m.end() - 1)
            if close >= 0 and re.match(r"\s*\{", plain[close + 1:close + 40]):
                out.add(m[1])
    return out


def escaping(path_texts, defs, targets):
    """name -> why: 'table' (a retail data word holds the address) / 'c' (the name appears in the C text without a call)"""
    why = {}
    for name, ds in defs.items():
        for d in ds:
            if d["address"] is not None and d["address"] in targets:
                why[name] = "table"
    names = sorted(defs)
    if names:
        rx = re.compile(r"(?<![\w.>])(" + "|".join(map(re.escape, names)) + r")\b(?![ \t\r\n]*\()")
        for path, text in path_texts.items():
            plain = blank(text)
            for m in rx.finditer(plain):
                line_start = plain.rfind("\n", 0, m.start()) + 1
                if plain[line_start:m.start()].strip().startswith("#") and re.match(r"#[ \t]*(?:include|pragma|if|ifdef|ifndef|undef)\b", plain[line_start:m.start()].strip()):
                    continue
                why.setdefault(m[1], "c")
    return why


def load(mirror):
    mirror = Path(mirror)
    texts = {}
    for tree in ("src", "include"):
        if (mirror / tree).is_dir():
            for p in sorted((mirror / tree).rglob("*")):
                if p.is_file() and p.suffix in (".c", ".h"):
                    texts[p] = _read(p)
    return texts


def load_port(root):
    """the port's own C that is not rewritten (overrides/, src/): read for declarations and definitions only"""
    texts = {}
    for tree in ("overrides", "src"):
        if (Path(root) / tree).is_dir():
            for p in sorted((Path(root) / tree).rglob("*.c")):
                texts[p] = _read(p)
    return texts


def wide_declarations(texts, defs, by_addr):
    """name -> [(file, declared type)]: declarations of a narrow-result function (by name, or by its retail address spelling) with a wider integer or a pointer result"""
    out = {}
    names = sorted(defs)
    alt = "|".join(map(re.escape, names)) + (r"|(?:FUN|func)_[0-9a-fA-F]{8}" if by_addr else "")
    # a pointer declaration starts its line: `a * f(b)` inside an expression is a product
    pointer = re.compile(r"^(?:extern[ \t]+)?(?P<ret>(?:(?:const|struct)[ \t]+)*[A-Za-z_]\w*[ \t]*\*+)[ \t]*(?P<name>" + alt + r")[ \t]*\(", re.M)
    rx = re.compile(r"(?<![\w*])(?:extern[ \t]+)*(?P<ret>" + WIDE_ALT + r"|uint32_t|int32_t)[ \t]+(?P<name>" + alt + r")[ \t]*\(")
    for path, text in texts.items():
        plain = blank(text)
        for m in [*rx.finditer(plain), *pointer.finditer(plain)]:
            name = m["name"]
            if name not in defs:
                a = ADDR_NAME_RE.match(name)
                name = by_addr.get(int(a[1], 16)) if a else None
            if name:
                out.setdefault(name, []).append((path, m["ret"]))
    return out


def reasons(texts, port_texts, defs, targets):
    """name -> (why, detail): 'table' a retail data word holds the address, 'c' the C text takes the address, 'decl' a declaration with a wider result"""
    why = {n: (w, "") for n, w in escaping(texts, defs, targets).items()}
    by_addr = {}
    for n, ds in defs.items():
        for d in ds:
            if d["address"] is not None:
                by_addr[d["address"]] = n
    allt = dict(texts)
    allt.update(port_texts)
    for n, rows in wide_declarations(allt, defs, by_addr).items():
        why.setdefault(n, ("decl", "declared %s in %s" % (rows[0][1], rows[0][0].name)))
    return why


def widen_escaping_narrow_returns(mirror, words_path, root=None):
    """The mirror pass. Returns (functions widened, files changed, summary dict)."""
    texts = load(mirror)
    targets, words = read_words(words_path)
    defs = narrow_definitions(texts)
    why = reasons(texts, load_port(root) if root else {}, defs, targets)
    clash = other_definitions(texts, set(why))
    skipped = sorted(n for n in why if n in clash)
    names = {n for n in why if n not in clash}
    if not names:
        return 0, 0, {"names": {}, "skipped": skipped}
    kinds = {n: {d["type"] for d in defs[n]} for n in names}
    name_re = "|".join(sorted(map(re.escape, names)))
    # every declaration and the definition of a widened name get ONE type (the definition's, widened): a header that says `s32` next to a definition that says
    # `unsigned int` would conflict, and the value of a u8/s8 result is the same whichever 32-bit spelling reads it
    wide_of = {n: NARROW[sorted(kinds[n])[0]] for n in names}
    pat = re.compile(r"(?<![\w*])(?P<pre>(?:extern[ \t]+|static[ \t]+)*)(?P<ret>" + _UNIFY_ALT + r")(?P<sp>[ \t]+)(?P<name>" + name_re + r")(?P<open>[ \t]*\()")
    files = 0
    for path, text in texts.items():
        if not any(n in text for n in names):
            continue
        plain = blank(text)
        out, pos = [], 0
        for m in pat.finditer(plain):
            if m.start() < pos:
                continue
            out.append(text[pos:m.start()])
            out.append(m["pre"] + wide_of[m["name"]] + m["sp"] + m["name"] + m["open"])
            pos = m.end()
            close = match_paren(plain, m.end() - 1)
            brace = re.match(r"\s*\{", plain[close + 1:close + 40]) if close >= 0 else None
            if brace and path.suffix == ".c" and m["ret"] in NARROW:   # a definition: keep the truncation the narrow type did
                b0 = close + 1 + brace.end() - 1
                b1 = match_brace(plain, b0)
                body = text[m.end():b1 + 1]
                pbody = plain[m.end():b1 + 1]
                parts, p2 = [], 0
                for r in re.finditer(r"\breturn(?=[ \t(])[ \t]*([^;]+);", pbody):
                    parts.append(body[p2:r.start()])
                    expr = body[r.start(1):r.end(1)]
                    parts.append("return (" + m["ret"] + ")(" + expr + ");")
                    p2 = r.end()
                parts.append(body[p2:])
                out.append("".join(parts))
                pos = b1 + 1
        out.append(text[pos:])
        new = "".join(out)
        if new != text:
            _write(path, new)
            files += 1
    by = {}
    for n in names:
        by.setdefault(why[n][0], []).append(n)
    tables = table_names(words, [defs[n][0]["address"] for n in names], read_data_symbols(Path(root) / "decomp") if root else [])
    summary = {"names": {n: (why[n], sorted(kinds[n])) for n in sorted(names)}, "skipped": skipped, "words": words, "targets": targets,
               "addresses": {n: defs[n][0]["address"] for n in names}, "tables": tables,
               "text": "%d held by retail data words (%d words in %d tables: %s), %d whose address the C takes, %d declared wider elsewhere" % (
                   len(by.get("table", [])), sum(len(w) for w in tables.values()), len(tables), ", ".join(sorted(tables)),
                   len(by.get("c", [])), len(by.get("decl", [])))}
    return len(names), files, summary


def table_names(words, addresses, symbols):
    """the retail tables that hold the given code addresses: table symbol (a data symbol with a size, else the page) -> [word addresses]"""
    out = {}
    wanted = set(a for a in addresses if a is not None)
    for w, a in sorted(words.items()):
        if a not in wanted:
            continue
        name = None
        for addr, size, nm in symbols:                      # a sized data symbol that covers the word, else the last unsized one below it
            if addr <= w < addr + size:
                name = nm
        if name is None:
            for addr, size, nm in symbols:
                if size == 0 and addr <= w and w - addr < 0x400:
                    name = nm
        out.setdefault(name or "%08x" % (w & ~0xfff), []).append(w)
    return out


def findings(mirror, root):
    """(check, key, reason) rows: narrow-result definitions left in the mirror that a wider reader can reach (a pass that ran leaves none)"""
    root = Path(root)
    texts = load(mirror)
    words_path = root / "config" / "retail_fnptr_words.txt"
    targets = read_words(words_path)[0] if words_path.is_file() else set()
    defs = narrow_definitions(texts)
    found = []
    for name, (why, detail) in sorted(reasons(texts, load_port(root), defs, targets).items()):
        d = defs[name][0]
        text = {"table": "a retail data table holds its address (config/retail_fnptr_words.txt)", "c": "the C text takes its address",
                "decl": "is " + detail}[why]
        found.append(("narrow-return", "%s:%s" % (d["file"].relative_to(Path(mirror)).as_posix(), name),
                      "a %s result that %s: the host leaves the upper bits of eax undefined" % (d["type"], text)))
    # port natives and overrides defined at a retail table address with a narrow result
    for path, text in load_port(root).items():
        plain = blank(text)
        for m in DEF_RE.finditer(plain):
            a = ADDR_NAME_RE.match(m["name"])
            close = match_paren(plain, m.end() - 1)
            if a and int(a[1], 16) in targets and close >= 0 and re.match(r"\s*\{", plain[close + 1:close + 40]):
                found.append(("narrow-return", "%s:%s" % (path.relative_to(root).as_posix(), m["name"]),
                              "a %s result of a port function that a retail data table holds" % m["ret"]))
    return found


def selftest():
    """a synthetic mirror: a table-held u8 test, an address-taken s16, a u16 declared u32 in another unit, a bool declared s32 in a header, a u8 declared a pointer, a narrow function nobody reads wide"""
    import tempfile
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)
        (d / "mirror" / "src").mkdir(parents=True)
        (d / "mirror" / "include").mkdir()
        (d / "words.txt").write_text("00697000 002c13d0\n")
        (d / "mirror" / "include" / "h.h").write_text("s32 flag_fn(void);\nu8 plain(void);\nu8 scaled(void);\n")
        (d / "mirror" / "src" / "a.c").write_text(
            "#include \"h.h\"\n// FUN_002C13D0\nu8 test_mp(int *a, s32 percent)\n{\n    if (percent < 0)\n        return 300;\n    return *a <= percent;\n}\n"
            "// FUN_002C1400\ns16 by_address(void) { return -1; }\nu16 getter(int x)\n{\n    return x;\n}\nbool flag_fn(void)\n{\n    return 1;\n}\nu8 plain(void)\n{\n    return 1;\n}\n"
            "u8 has_item(int x)\n{\n    return x != 0;\n}\nu8 scaled(void)\n{\n    return 2;\n}\nvoid *tbl[] = { (void *)by_address };\n")
        (d / "mirror" / "src" / "b.c").write_text("extern u32 getter(int x);\nextern void* has_item(int x);\n"
                                                 "int use(void) { return getter(1) + plain() + (has_item(0) != 0) +\n    plain() * scaled(); }\n")
        n, files, info = widen_escaping_narrow_returns(d / "mirror", d / "words.txt")
        a = (d / "mirror" / "src" / "a.c").read_text()
        assert n == 5, (n, info["names"])
        assert "int test_mp(int *a, s32 percent)" in a and "return (u8)(300);" in a and "return (u8)(*a <= percent);" in a
        assert "int by_address(void) { return (s16)(-1); }" in a and "int getter(int x)" in a and "return (u16)(x);" in a
        assert "int flag_fn(void)" in a and "int flag_fn(void);" in (d / "mirror" / "include" / "h.h").read_text()
        assert "u8 plain(void)" in a and "u8 plain(void);" in (d / "mirror" / "include" / "h.h").read_text()      # nobody reads it wide: untouched
        assert "extern int getter(int x);" in (d / "mirror" / "src" / "b.c").read_text()
        assert "int has_item(int x)" in a and "return (u8)(x != 0);" in a          # a unit reads it as a pointer
        assert "extern void* has_item(int x);" in (d / "mirror" / "src" / "b.c").read_text()
        assert "u8 scaled(void)" in a                                               # a product is no declaration
        (d / "config").mkdir()
        (d / "config" / "retail_fnptr_words.txt").write_text("00697000 002c13d0\n")
        assert findings(d / "mirror", d) == [], findings(d / "mirror", d)         # nothing left that a wider reader reaches
    print("p3_narrow selftest ok")


if __name__ == "__main__":
    import sys
    if "--selftest" in sys.argv:
        selftest()
