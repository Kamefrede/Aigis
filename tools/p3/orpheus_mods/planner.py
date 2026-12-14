"""The launch planner of src/platform/mod/modplan.c, in Python, for orpheus-mods (docs/p3/MODAPI-TOOL.md).

This is a line-by-line port, not a second design: the same input format (tools/p3/tests/modplan/README.md), the same resolution
order, the same refusal texts, the same canonical plan bytes, the same hashes and the same `--explain` text. The parity test
(tools/p3/tests/orpheus_mods/parity.py) runs the C planner (modplan_test --explain, MODPLAN_CANONICAL=1) and this one over the whole
corpus, every input the tool lowers and a seeded fuzz set, and requires byte-identical output. A difference is a bug here (fix this
file), never a reason to change modplan.c.

Strings are handled as latin-1 (one char = one byte), so lengths, truncations and hashes are the C ones.
"""
import hashlib
import os

MP_KEY_MAX = 256
MP_ID_MAX = 160
MP_VERSION_MAX = 48
MP_LIST_MAX = 8
MP_SOURCES_MAX = 80
MP_SETTINGS_MAX = 32
MP_CATALOGUE_MAX = 16
MP_HEX = 65
MP_PLAN_FORMAT = 1
MP_DATA_FORMAT = 1
MP_PATCHES_MAX = 4096
MP_CHOICES_MAX = 64
MP_ROWKEY_MAX = 64
MP_FIELD_MAX = 32
MP_AT_MAX = 96
MP_SCALE_MAX = 1000000

KIND_LEGACY, KIND_FILES, KIND_TEXTURES, KIND_RULES, KIND_DATA = 1, 2, 3, 4, 5
OP_SET, OP_ADD, OP_SCALE, OP_ATLEAST, OP_ATMOST = 1, 2, 3, 4, 5
MODE_OFF, MODE_MANAGE, MODE_LEGACY, MODE_CHECKED = 0, 1, 2, 3

CODE_NAMES = ["OK", "INPUT", "DUPLICATE_ID", "ALIAS", "MISSING", "INCOMPATIBLE", "CYCLE", "LEGACY", "TEXTURES", "RULES",
              "PROVIDER", "CONFLICT_DECISION", "CONFLICT_PRODUCT", "LIMIT", "LOCK", "DRIFT", "SOURCE", "BOOT",
              "CONFLICT_FIELD", "DATA_KEY", "DATA_VALUE", "DATA_SEMANTIC", "DATA_STALE", "UNAVAILABLE"]
(OK, ERR_INPUT, ERR_DUPLICATE_ID, ERR_ALIAS, ERR_MISSING, ERR_INCOMPATIBLE, ERR_CYCLE, ERR_LEGACY, ERR_TEXTURES, ERR_RULES,
 ERR_PROVIDER, ERR_DECISION, ERR_PRODUCT, ERR_LIMIT, ERR_LOCK, ERR_DRIFT, ERR_SOURCE, ERR_BOOT,
 ERR_FIELD, ERR_DATA_KEY, ERR_DATA_VALUE, ERR_DATA_SEMANTIC, ERR_DATA_STALE, ERR_UNAVAILABLE) = range(24)
OP_NAMES = ["?", "set", "add", "scale", "atLeast", "atMost"]
I64_MIN, I64_MAX = -(1 << 63), (1 << 63) - 1


def code_name(code):
    return CODE_NAMES[code] if 0 <= code < len(CODE_NAMES) else "?"


def kind_name(kind):
    return {1: "legacy", 2: "files", 3: "textures", 4: "rules", 5: "data"}.get(kind, "?")


def mode_name(mode):
    return {0: "off", 1: "manage", 2: "legacy", 3: "checked"}.get(mode, "?")


def op_name(op):
    return OP_NAMES[op] if OP_SET <= op <= OP_ATMOST else "?"


def op_parse(word):
    for op in range(OP_SET, OP_ATMOST + 1):
        if word == OP_NAMES[op]:
            return op
    return 0


def sha256(text):
    return hashlib.sha256(text.encode("latin-1")).hexdigest()


def cut(s, cap):
    """snprintf(dst, cap, "%s", s)"""
    return s[:cap - 1] if cap > 0 else ""


def c_atoi(s):
    i, n = 0, len(s)
    while i < n and s[i] in " \t\n\v\f\r":
        i += 1
    sign = 1
    if i < n and s[i] in "+-":
        sign = -1 if s[i] == "-" else 1
        i += 1
    v = 0
    while i < n and s[i].isdigit() and s[i] in "0123456789":
        v = v * 10 + ord(s[i]) - 48
        i += 1
    v *= sign
    return ((v + (1 << 31)) % (1 << 32)) - (1 << 31)  # int: wraps like a 32-bit int on every target


def c_strtoull(s):
    i, n = 0, len(s)
    while i < n and s[i] in " \t\n\v\f\r":
        i += 1
    neg = False
    if i < n and s[i] in "+-":
        neg = s[i] == "-"
        i += 1
    v = 0
    j = i
    while j < n and s[j] in "0123456789":
        v = v * 10 + ord(s[j]) - 48
        j += 1
    if v > (1 << 64) - 1:
        return (1 << 64) - 1
    return ((-v) % (1 << 64)) if neg else v


def c_strtoll(s, base=0):
    """strtoll(s, &end, base): (value, end index)"""
    i, n = 0, len(s)
    while i < n and s[i] in " \t\n\v\f\r":
        i += 1
    neg = False
    if i < n and s[i] in "+-":
        neg = s[i] == "-"
        i += 1
    b = base
    if (b in (0, 16)) and i + 1 < n and s[i] == "0" and s[i + 1] in "xX" and i + 2 < n and s[i + 2] in "0123456789abcdefABCDEF":
        i += 2
        b = 16
    elif b == 0:
        b = 8 if i < n and s[i] == "0" else 10
    digits = "0123456789abcdefghijklmnopqrstuvwxyz"[:b]
    start, v = i, 0
    while i < n and s[i].lower() in digits and s[i] != "":
        v = v * b + digits.index(s[i].lower())
        i += 1
    if i == start:
        return 0, 0
    v = -v if neg else v
    v = max(I64_MIN, min(I64_MAX, v))
    return v, i


def c_div(a, b):
    q = abs(a) // abs(b)
    return q if (a >= 0) == (b > 0) else -q


def c_hex_alt(v):
    return "0" if v == 0 else "0x%x" % v


def is_hex64(h):
    return h is not None and len(h) == 64 and all(c in "0123456789abcdef" for c in h)


# ---- the schema (config/modapi/schema/schema.txt: what modschema_gen.py turns into modschema_table.inc) ----

T_U8, T_S8, T_U16, T_S16, T_TEXT = 1, 2, 3, 4, 5
MS_ID, MS_DUP_TEXT, MS_UNNAMED, MS_SENTINEL, MS_ALIAS, MS_COUNT, MS_RANGE_END, MS_RANGE_BOUND, MS_GAP = range(1, 10)
CLASS_OF = {"id": MS_ID, "dup-text": MS_DUP_TEXT, "unnamed": MS_UNNAMED, "sentinel": MS_SENTINEL, "alias": MS_ALIAS, "count": MS_COUNT,
            "range-end": MS_RANGE_END, "range-bound": MS_RANGE_BOUND, "gap": MS_GAP}


class Schema:
    """The planner's built-in schema, read from schema.txt (the same rows modschema_gen.py writes into modschema_table.inc)."""

    def __init__(self, text_bytes):
        self.sha256 = hashlib.sha256(text_bytes).hexdigest()
        text = text_bytes.decode("utf-8")
        self.pin = ""
        self.rev = {}
        self.fields = []        # (field, member, product, type, writable, lo, hi, offset)
        self.constraints = []   # (id, field, when, rule, why)
        self.skill_rows = []    # (key, id, cls, name)
        self.ids = {}           # family -> list of (id, cls, key, name)
        self.products = {}
        self.layout = {}
        self.skill_rows_count = None
        for line in text.split("\n"):
            if not line or line.startswith("#"):
                continue
            t = line.split("\t")
            if t[0] == "pin":
                self.pin = t[2]
            elif t[0] == "revision":
                self.rev[t[1]] = t[2]
            elif t[0] == "layout" and len(t) == 5:
                self.layout.setdefault(t[1], []).append((int(t[2], 16), t[3], t[4]))
            elif t[0] == "product":
                kv = dict(x.split("=", 1) for x in t[3:] if "=" in x)
                self.products[t[1]] = {"file": t[2], **kv}
            elif t[0] == "field":
                ty = {"u8": T_U8, "s8": T_S8, "u16": T_U16, "s16": T_S16}.get(t[5], T_TEXT)
                lo, hi = (0, 0) if t[7] == "-" else (int(t[7].split("..")[0]), int(t[7].split("..")[1]))
                off = int(t[4], 16) if t[4] != "-" else None
                self.fields.append((t[1], t[2], t[3], ty, 1 if t[6] == "write" else 0, lo, hi, off))
            elif t[0] == "constraint":
                self.constraints.append((t[1], t[2], t[3], t[4], ""))
            elif t[0] == "id":
                self.ids.setdefault(t[1], []).append((int(t[2]), t[3], t[4], t[5]))
                if t[1] == "skill":
                    self.skill_rows.append((t[4], int(t[2]), CLASS_OF[t[3]], t[5]))
        for key, i, cls, name in self.skill_rows:
            if name == "SKILL_ACTIVE_COUNT":
                self.skill_rows_count = i
        self.rev_binding = self.rev.get("binding", "")
        self.rev_semantic = self.rev.get("semantic", "")
        self._rows = {}
        for r in self.skill_rows:
            self._rows.setdefault(r[0], r)

    def find_field(self, name):
        for f in self.fields:
            if f[0] == name and f[2] == "skills.journey":
                return f
        return None

    def find_row(self, key):
        return self._rows.get(key)


_SCHEMA = None


def default_schema():
    global _SCHEMA
    if _SCHEMA is None:
        import datafiles
        _SCHEMA = Schema(datafiles.read("schema.txt"))
    return _SCHEMA


# ---- the input ----

class Patch:
    __slots__ = ("serial", "row", "field", "op", "value", "num", "den", "has_expect", "expect", "exclusive", "at")

    def __init__(self):
        self.serial = 0
        self.row = ""
        self.field = ""
        self.op = 0
        self.value = 0
        self.num = 0
        self.den = 0
        self.has_expect = 0
        self.expect = 0
        self.exclusive = 0
        self.at = ""


class Source:
    def __init__(self, kind, id_, version):
        self.kind = kind
        self.id = cut(id_, MP_ID_MAX)
        self.version = cut(version if version else "-", MP_VERSION_MAX)
        self.label = cut(id_, MP_ID_MAX + 40)
        self.rank = 0
        self.requires, self.incompatible, self.after, self.before = [], [], [], []
        self.provider = ""
        self.owns = ""
        self.observes = ""
        self.package_sha256 = "-"
        self.files = []   # (key, size, sha)
        self.malformed = 0
        self.malformed_key = ""
        self.patches = []


class Input:
    def __init__(self):
        self.disc_id = "SLUS-21621"
        self.disc_sha256 = "-"
        self.sources = []
        self.settings = []  # (key, value, cosmetic)
        self.providers = [
            {"id": "orpheus.noop", "decisions": "damage.before_clamp", "events": "battle.begin,battle.end,trace,rand", "fixture": 0},
            {"id": "orpheus.demo-damage", "decisions": "damage.before_clamp", "events": "trace", "fixture": 0},
            {"id": "orpheus.fixture-stall", "decisions": "fixture.order_hold", "events": "battle.begin,battle.end,trace,rand", "fixture": 1},
        ]
        self.decisions = [{"name": "damage.before_clamp", "products": ""}, {"name": "ai.tables", "products": "battle.ai"},
                          {"name": "fixture.order_hold", "products": ""}]
        self.products = [{"name": "battle.ai", "keys": "BTL/BATTLE/AICALC.TBL,BTL/BATTLE/AICALC_F.TBL"}]
        self.max_legacy = 1
        self.max_textures = 1
        self.max_rules = 1
        self.allow_fixtures = 0
        self.lock = ""
        self.data_planning = 0
        self.scenario = "journey"
        self.data_schema = ""
        self.pristine = []  # [row, field, value]
        self.choices = []   # (row, field, digest, owner)


CONTAINERS = [("BTL.CVM/", "BTL/"), ("DATA.CVM/", "DATA/"), ("BGM.CVM/", "BGM/"), ("BTL:", "BTL/"), ("VOL:", "DATA/"), ("DATA:", "DATA/"),
              ("BGM:", "BGM/"), ("CDV:", ""), ("CDROM0:", ""), ("HOST:", "")]


def canonical_key(s, cap=MP_KEY_MAX):
    if s is None or cap < 2:
        return None
    t = []
    for i, ch in enumerate(s):
        c = ord(ch)
        if len(t) + 1 >= MP_KEY_MAX * 2:
            return None  # the input did not fit (*p != 0)
        if c < 0x20 or c == 0x7f:
            return None
        if ch == "\\":
            ch = "/"
        if "a" <= ch <= "z":
            ch = chr(ord(ch) - 32)
        if ch == "/" and (not t or t[-1] == "/"):
            continue
        t.append(ch)
    t = "".join(t)
    while t.endswith("/"):
        t = t[:-1]
    if len(t) > 2 and t.endswith(";1"):
        t = t[:-2]
    p = t
    while p.startswith("./"):
        p = p[2:]
    for frm, to in CONTAINERS:
        if p.startswith(frm):
            r = p[len(frm):].lstrip("/")
            return canonical_key(cut(to + r, MP_KEY_MAX * 2), cap)
    if p == "" or len(p) >= cap or len(p) >= MP_KEY_MAX:
        return None
    for seg in p.split("/"):
        if seg in (".", "..") or ":" in seg:
            return None
    return p


def check_id(id_):
    n = len(id_) if id_ else 0
    if n == 0 or n >= MP_ID_MAX or ".." in id_:
        return -1
    for c in id_:
        if not (("a" <= c <= "z") or ("A" <= c <= "Z") or ("0" <= c <= "9") or c in ".-_:+"):
            return -1
    return 0


def add_file(s, key, size, sha):
    canon = canonical_key(key)
    if canon is None or not is_hex64(sha):
        if s.malformed == 0:
            s.malformed_key = cut(key, MP_KEY_MAX)
        s.malformed += 1
        return -1
    s.files.append((canon, size, sha))
    return 0


def add_relation(s, field, id_):
    lst = {"requires": s.requires, "incompatible": s.incompatible, "after": s.after, "before": s.before}.get(field)
    if lst is None:
        return -1
    if len(lst) >= MP_LIST_MAX or check_id(id_) != 0:
        return -1
    lst.append(cut(id_, MP_ID_MAX))
    return 0


def check_token(s, cap, field):
    n = len(s) if s else 0
    if n == 0 or n >= cap:
        return -1
    for ch in s:
        ok = ("a" <= ch <= "z" or "A" <= ch <= "Z") if field else ("a" <= ch <= "z" or "0" <= ch <= "9" or ch in "_/.:-")
        if not ok:
            return -1
    return 0


def add_patch(s, p):
    if (check_token(p.row, MP_ROWKEY_MAX, 0) or check_token(p.field, MP_FIELD_MAX, 1) or p.op < OP_SET or p.op > OP_ATMOST or
            len(p.at) >= MP_AT_MAX or " " in p.at or "\n" in p.at or p.at[:1] in ("/", "\\") or ":/" in p.at or ":\\" in p.at or ".." in p.at):
        if s.malformed == 0:
            s.malformed_key = cut(p.row, MP_KEY_MAX)
        s.malformed += 1
        return -1
    s.patches.append(p)
    return 0


def add_pristine(inp, row, field, value):
    if check_token(row, MP_ROWKEY_MAX, 0) or check_token(field, MP_FIELD_MAX, 1):
        return -1
    inp.pristine.append([row, field, value])
    return 0


def add_choice(inp, row, field, digest, owner):
    if (len(inp.choices) >= MP_CHOICES_MAX or check_token(row, MP_ROWKEY_MAX, 0) or check_token(field, MP_FIELD_MAX, 1) or
            not is_hex64(digest) or check_id(owner) != 0):
        return -1
    inp.choices.append((row, field, digest, cut(owner, MP_ID_MAX)))
    return 0


# ---- comma lists ----

def list_items(lst):
    out = []
    if not lst:
        return out
    for item in lst.split(","):
        out.append(item)
    return out


def list_has(lst, item):
    return item in list_items(lst)


def first_missing(lst, allowed, cap):
    for item in list_items(lst):
        if item:
            item = item[:MP_KEY_MAX - 1]
            if not list_has(allowed, item):
                return cut(item, cap)
    return None


def list_each_items(lst):
    return [it for it in list_items(lst) if 0 < len(it) < MP_KEY_MAX]


def list_sorted(lst, cap=512):
    buf = cut(lst, 512)
    items = []
    p = buf
    while p and len(items) < 64:
        e = p.find(",")
        part = p if e < 0 else p[:e]
        if part:
            items.append(part)
        if e < 0:
            break
        p = p[e + 1:]
    items.sort(key=lambda x: x.encode("latin-1"))
    out = ""
    prev = None
    for it in items:
        if prev is not None and it == prev:
            continue
        prev = it
        add = ("," if out else "") + it
        if len(out) + len(add) >= cap:
            break
        out += add
    return out


def join_capped(items, cap=512):
    out = ""
    for it in items:
        add = ("," if out else "") + it
        if len(out) + len(add) < cap:
            out += add
    return out


def record(buf, tag, *fields):
    parts = [tag]
    for f in fields:
        parts.append(" %d:%s" % (len(f), f))
    buf.append("".join(parts) + "\n")


# ---- resolving ----

class DVal:
    __slots__ = ("first", "last", "f", "pristine", "final", "choice", "done")

    def __init__(self, first, last, f):
        self.first, self.last, self.f = first, last, f
        self.pristine = 0
        self.final = 0
        self.choice = -1
        self.done = 0


class Plan:
    def __init__(self):
        self.code = OK
        self.refusal = ""
        self.mode = MODE_OFF
        self.order = []
        self.canonical = ""
        self.closure = ""
        self.plan_sha256 = ""
        self.content_sha256 = ""
        self.shared_keys = 0
        self.identical_keys = 0
        self.data_values = 0
        self.data_changed = 0
        self.conflict_row = ""
        self.conflict_field = ""
        self.conflict_digest = ""

    @property
    def n(self):
        return len(self.order)


class Ctx:
    def __init__(self, inp, plan, schema):
        self.inp = inp
        self.plan = plan
        self.schema = schema
        self.sorted_files = {}
        self.pos = [0] * len(inp.sources)
        self.digest = [""] * len(inp.sources)
        self.data = 0
        self.computed = 0
        self.dref = []  # (source index, patch index)
        self.dvals = []
        self.pristine_used = None
        self.choice_used = [0] * MP_CHOICES_MAX

    def src(self, i):
        return self.inp.sources[i]

    def refuse(self, code, text):
        if self.plan.code != OK:
            return
        self.plan.code = code
        self.plan.refusal = text[:1023]

    def dpatch(self, k):
        s, p = self.dref[k]
        return self.inp.sources[s].patches[p]


def file_sort_key(f):
    return (f[0].encode("latin-1"), f[2].encode("latin-1"), f[1])


def source_digest(c, i):
    buf = []
    s = c.src(i)
    for k in c.sorted_files[i]:
        f = s.files[k]
        record(buf, "file", f[0], "%d" % f[1], f[2])
    return sha256("".join(buf))


def before_in_tie(c, a, b):
    x, y = c.src(a), c.src(b)
    if x.rank != y.rank:
        return x.rank < y.rank
    if x.kind != y.kind:
        return x.kind < y.kind
    if x.id != y.id:
        return x.id.encode("latin-1") < y.id.encode("latin-1")
    if x.version != y.version:
        return x.version.encode("latin-1") < y.version.encode("latin-1")
    return c.digest[a] < c.digest[b]


def edge(c, a, b):
    x, y = c.src(a), c.src(b)
    if x.id in y.requires or x.id in y.after or y.id in x.before:
        return True
    return False


def topo_sort(c):
    n = len(c.inp.sources)
    placed = 0
    indeg = [0] * n
    for b in range(n):
        for a in range(n):
            if a != b and edge(c, a, b):
                indeg[b] += 1
    while placed < n:
        pick = -1
        for i in range(n):
            if not c.pos[i] and indeg[i] == 0 and (pick < 0 or before_in_tie(c, i, pick)):
                pick = i
        if pick < 0:
            break
        placed += 1
        c.pos[pick] = placed
        c.plan.order.append(pick)
        for b in range(n):
            if not c.pos[b] and b != pick and edge(c, pick, b):
                indeg[b] -= 1
    if placed < n:
        a = b = -1
        for i in range(n):
            if c.pos[i]:
                continue
            if a < 0 or c.src(i).id.encode("latin-1") < c.src(a).id.encode("latin-1"):
                b = a
                a = i
            elif b < 0 or c.src(i).id.encode("latin-1") < c.src(b).id.encode("latin-1"):
                b = i
        c.refuse(ERR_CYCLE, "%s and %s cannot be ordered: their requires / after / before declarations form a cycle" %
                 (c.src(a).id, c.src(b).id if b >= 0 else c.src(a).id))
        while placed < n:
            pick = -1
            for i in range(n):
                if not c.pos[i] and (pick < 0 or before_in_tie(c, i, pick)):
                    pick = i
            placed += 1
            c.pos[pick] = placed
            c.plan.order.append(pick)


def is_layer(kind):
    return kind in (KIND_LEGACY, KIND_FILES)


def find_provider(inp, id_):
    for p in inp.providers:
        if p["id"] == id_:
            return p
    return None


def find_decision(inp, name):
    for d in inp.decisions:
        if d["name"] == name:
            return d
    return None


def find_product(inp, name):
    for p in inp.products:
        if p["name"] == name:
            return p
    return None


def has_key(c, s, key):
    return any(f[0] == key for f in c.src(s).files)


def check_decision(c, si, decision):
    s = c.src(si)
    p = find_provider(c.inp, s.provider)
    d = find_decision(c.inp, decision)
    if p is None or d is None or not list_has(p["decisions"], decision):
        c.refuse(ERR_PROVIDER, "rules package %s claims decision %s, which provider %s %s" %
                 (s.id, decision, s.provider, "is not linked into this build" if p is None else "cannot own"))
        return 1
    for o in c.plan.order:
        if o == si:
            break
        if c.src(o).kind == KIND_RULES and list_has(c.src(o).owns, decision):
            c.refuse(ERR_DECISION, "rules packages %s and %s both own decision %s: one owner per decision (turn one off)" % (c.src(o).id, s.id, decision))
            return 1
    for product in list_each_items(d["products"]):
        pd = find_product(c.inp, product)
        if pd is None:
            continue
        for key in list_each_items(pd["keys"]):
            canon = canonical_key(key)
            if canon is None:
                continue
            for f in c.plan.order:
                if not is_layer(c.src(f).kind) or not has_key(c, f, canon):
                    continue
                c.refuse(ERR_PRODUCT,
                         "%s (%s) replaces %s as a whole file, but rules package %s owns that product (%s, decision %s of provider %s): an opaque "
                         "replacement would bypass it. Remove the file from %s or turn off one of the two" %
                         (c.src(f).id, kind_name(c.src(f).kind), canon, s.id, product, decision, s.provider, c.src(f).id))
                return 1
    return 0


def build_refs(c):
    refs = []
    for i, s in enumerate(c.inp.sources):
        if is_layer(s.kind):
            for k in range(len(s.files)):
                refs.append((i, k))
    refs.sort(key=lambda r: (c.src(r[0]).files[r[1]][0].encode("latin-1"), c.pos[r[0]]))
    return refs


def sha_equal_everywhere(c, refs, first, last):
    s0 = c.src(refs[first][0]).files[refs[first][1]][2]
    return all(c.src(refs[k][0]).files[refs[k][1]][2] == s0 for k in range(first + 1, last + 1))


# ---- data patches ----

def describe(c, k):
    p = c.dpatch(k)
    val = "%d/%d" % (p.num, p.den) if p.op == OP_SCALE else "%d" % p.value
    return ("%s (%s %s%s%s)" % (c.src(c.dref[k][0]).id, op_name(p.op), val, " at " if p.at else "", p.at))[:255]


def describe_all(c, first, last):
    return "; ".join(describe(c, k) for k in range(first, last + 1))[:1023]


def gcd64(a, b):
    a, b = abs(a), abs(b)
    while b:
        a, b = b, a % b
    return a if a else 1


def conflict_digest(c, d):
    buf = []
    sch = c.schema
    record(buf, "orpheus-conflict", "1", sch.rev_binding, sch.rev_semantic, c.inp.scenario, c.dpatch(d.first).row, d.f[0])
    record(buf, "pristine", "%d" % d.pristine)
    idx = [k for k in range(d.first, d.last + 1) if c.dpatch(k).op == OP_SET]
    idx.sort(key=lambda k: (c.src(c.dref[k][0]).id.encode("latin-1"), c.dpatch(k).value))
    for k in idx:
        s = c.src(c.dref[k][0])
        record(buf, "set", s.id, s.version, "%d" % c.dpatch(k).value)
    return sha256("".join(buf))


def suggested_setter(c, d):
    best = -1
    for k in range(d.first, d.last + 1):
        s = c.src(c.dref[k][0])
        allv = c.dpatch(k).op == OP_SET
        o = d.first
        while o <= d.last and allv:
            t = c.src(c.dref[o][0])
            if c.dpatch(o).op != OP_SET or t is s:
                o += 1
                continue
            declared = t.id in s.after or t.id in s.requires or s.id in t.before
            allv = declared
            o += 1
        if allv:
            best = k
    return best


def pristine_of(c, row, field):
    for i, pr in enumerate(c.inp.pristine):
        if pr[0] == row and pr[1] == field:
            if c.pristine_used is not None:
                c.pristine_used[i] = 1
            return pr[2]
    return None


def merged_of(c, row, field):
    for d in c.dvals:
        if c.dpatch(d.first).row == row and d.f[0] == field:
            return d.final
    return pristine_of(c, row, field)


def c_sscanf_words(s, widths):
    """sscanf(s, "%Ns %Ns %Ns"): the words cut to their widths, or None when fewer words"""
    words = s.split()
    if len(words) < len(widths):
        return None
    return [w[:n] for w, n in zip(words, widths)]


def when_holds(c, row, when):
    buf = cut(when, 256)
    for cond in buf.split(";"):
        w = c_sscanf_words(cond, (31, 7, 159))
        if w is None:
            return 0, ""
        field, verb, lst = w
        v = merged_of(c, row, field)
        if v is None:
            return -1, field
        hit = 0
        if verb == "has":
            hit = 1 if (v & c_strtoll(lst, 0)[0]) != 0 else 0
        else:
            p = 0
            while p < len(lst):
                x, e = c_strtoll(lst[p:], 0)
                if e == 0:
                    break
                if x == v:
                    hit = 1
                p += e
                if p < len(lst) and lst[p] == ",":
                    p += 1
        if not hit:
            return 0, ""
    return 1, ""


def row_class_words(cls):
    return {MS_UNNAMED: "an unnamed row (no text of its own in the retail data: no permanent key yet)",
            MS_SENTINEL: "a placeholder or debug row (a sentinel, not a skill)",
            MS_ALIAS: "a second name of another id (an alias)",
            MS_COUNT: "a count, not an id",
            MS_RANGE_END: "a range end (one past the last id), not an id",
            MS_RANGE_BOUND: "a range bound of the id enum, not a row key"}.get(cls, "not an id")


def resolve_data(c):
    inp = c.inp
    sch = c.schema
    first_data = -1
    total = 0
    for o in c.plan.order:
        s = c.src(o)
        if s.kind != KIND_DATA:
            continue
        if first_data < 0:
            first_data = o
        total += len(s.patches)
    if first_data < 0:
        return
    c.data = 1
    if not inp.data_planning:
        c.refuse(ERR_UNAVAILABLE, "data package %s: data patches are not available in this build (planning only: the publisher that arms them is "
                 "lane A3). Plan it with `limit data=1` (orpheus-mods plan --input) to see the result; nothing is armed" % c.src(first_data).id)
        return
    if inp.scenario != "journey":
        c.refuse(ERR_UNAVAILABLE, "data package %s: scenario %s has no data schema in this build (Journey only: Journey and The Answer are "
                 "not substitutes, Agreement B v1 item 4)" % (c.src(first_data).id, inp.scenario))
        return
    if inp.data_schema and inp.data_schema != sch.sha256:
        c.refuse(ERR_DATA_STALE, "data package %s was checked against data schema %s..., this build has %s... (decomp pin %s): check it "
                 "again" % (c.src(first_data).id, inp.data_schema[:16], sch.sha256[:16], sch.pin[:12]))
        return
    if total > MP_PATCHES_MAX:
        c.refuse(ERR_LIMIT, "%d data patches selected; at most %d per plan" % (total, MP_PATCHES_MAX))
        return
    pr = inp.pristine
    for i in range(len(pr)):
        for j in range(i + 1, len(pr)):
            if pr[i][0] == pr[j][0] and pr[i][1] == pr[j][1] and pr[i][2] != pr[j][2]:
                c.refuse(ERR_INPUT, "two pristine values of %s %s (%d and %d)" % (pr[i][0], pr[i][1], pr[i][2], pr[j][2]))
                return
    c.pristine_used = [0] * len(pr)
    for si in c.plan.order:
        s = c.src(si)
        if s.kind != KIND_DATA:
            continue
        for a in range(len(s.patches)):
            for b2 in range(a + 1, len(s.patches)):
                if s.patches[a].serial == s.patches[b2].serial:
                    c.refuse(ERR_INPUT, "data package %s has two operations with serial %d (%s %s and %s %s): every operation needs its own" %
                             (s.id, s.patches[a].serial, s.patches[a].row, s.patches[a].field, s.patches[b2].row, s.patches[b2].field))
        for a in range(len(s.patches)):
            c.dref.append((si, a))

    def key(r):
        p = c.inp.sources[r[0]].patches[r[1]]
        return (p.row.encode("latin-1"), p.field.encode("latin-1"), c.pos[r[0]], p.serial, p.op, p.value, p.num, p.den,
                (p.has_expect, p.expect), p.exclusive, p.at.encode("latin-1"))
    c.dref.sort(key=key)
    for k in range(len(c.dref)):
        p = c.dpatch(k)
        who = describe(c, k)
        if p.row.startswith("new:") or p.row.startswith("new/"):
            c.refuse(ERR_UNAVAILABLE, "%s adds a new row %s: new rows aren't available in this Orpheus (zero allocatable until lane F8 attests a "
                     "compatible set of free ids)" % (who, p.row))
            continue
        if not p.row.startswith("skill/"):
            c.refuse(ERR_DATA_KEY, "%s: %s is not a row of a writable table in this schema (Data.Skills only: skill/<key>)" % (who, p.row))
            continue
        row = sch.find_row(p.row)
        if row is None:
            c.refuse(ERR_DATA_KEY, "%s: there is no skill %s in this schema (keys are the permanent skill keys, e.g. skill/agi)" % (who, p.row))
            continue
        if row[2] != MS_ID and row[2] != MS_DUP_TEXT:
            c.refuse(ERR_DATA_KEY, "%s: %s (%s) is %s" % (who, p.row, row[3], row_class_words(row[2])))
            continue
        f = sch.find_field(p.field)
        if f is None:
            c.refuse(ERR_DATA_KEY, "%s: skills have no field %s in this schema" % (who, p.field))
            continue
        if not f[4]:
            c.refuse(ERR_DATA_KEY, "%s: %s %s is read-only in this build (%s has no exposure row yet)" % (who, p.row, f[0], f[1]))
            continue
        if row[1] >= sch.skill_rows_count:
            c.refuse(ERR_DATA_KEY, "%s: %s (id %s) has no SKILL #1 row (ids from %s are passives: attributes and a name only), so no %s" %
                     (who, p.row, c_hex_alt(row[1]), c_hex_alt(sch.skill_rows_count), f[0]))
            continue
        if p.op == OP_SCALE and p.den == 0:
            c.refuse(ERR_DATA_VALUE, "%s: a scale with a zero denominator" % who)
            continue
        if p.op in (OP_SET, OP_ATLEAST, OP_ATMOST) and (p.value < f[5] or p.value > f[6]):
            c.refuse(ERR_DATA_VALUE, "%s: %s %s must be between %d and %d" % (who, p.row, f[0], f[5], f[6]))
            continue
        if p.op == OP_ADD and (p.value < f[5] - f[6] or p.value > f[6] - f[5]):
            c.refuse(ERR_DATA_VALUE, "%s: an add of %d is wider than the field's whole range %d..%d" % (who, p.value, f[5], f[6]))
            continue
    if c.plan.code != OK:
        return
    a = 0
    n_dref = len(c.dref)
    while a < n_dref:
        e = a
        p0 = c.dpatch(a)
        while e + 1 < n_dref and c.dpatch(e + 1).row == p0.row and c.dpatch(e + 1).field == p0.field:
            e += 1
        d = DVal(a, e, sch.find_field(p0.field))
        allc = describe_all(c, a, e)
        pv = pristine_of(c, p0.row, p0.field)
        if pv is None:
            c.refuse(ERR_INPUT, "no pristine value of %s %s: the planner computes only from the pristine data (the gate reads it at prepare)" %
                     (p0.row, p0.field))
            return
        d.pristine = pv
        c.dvals.append(d)
        n_sets = 0
        set_k = -1
        owners = 0
        exclusive = -1
        for k in range(a, e + 1):
            p = c.dpatch(k)
            if k == a or c.dref[k][0] != c.dref[k - 1][0]:
                owners += 1
            if p.exclusive and exclusive < 0:
                exclusive = k
            if p.has_expect and p.expect != d.pristine:
                c.refuse(ERR_DATA_STALE, "%s expects %s %s to be %d in the pristine data, but it is %d: the package was made for other data" %
                         (describe(c, k), p.row, p.field, p.expect, d.pristine))
                return
            if p.op != OP_SET:
                continue
            for o in range(a, k):
                if c.dref[o][0] == c.dref[k][0] and c.dpatch(o).op == OP_SET and c.dpatch(o).value != p.value:
                    c.refuse(ERR_INPUT, "%s and %s: one package sets %s %s to two values" % (describe(c, o), describe(c, k), p.row, p.field))
                    return
            if set_k < 0 or c.dpatch(set_k).value != p.value:
                seen = any(c.dpatch(o).op == OP_SET and c.dpatch(o).value == p.value for o in range(a, k))
                if not seen:
                    n_sets += 1
            if set_k < 0:
                set_k = k
        if exclusive >= 0 and owners > 1:
            c.plan.conflict_row = p0.row
            c.plan.conflict_field = p0.field
            c.refuse(ERR_FIELD, "%s %s: %s is an inseparable (exclusive) change, and other packages change the same field: %s. Turn one off "
                     "(an exclusive change has one owner; no pick splits it)" % (p0.row, p0.field, describe(c, exclusive), allc))
            return
        if n_sets > 1:
            digest = conflict_digest(c, d)
            pick = -1
            stale = -1
            for i, ch in enumerate(inp.choices):
                if ch[0] != p0.row or ch[1] != p0.field:
                    continue
                if ch[2] != digest:
                    stale = i
                    continue
                for k in range(a, e + 1):
                    if c.dpatch(k).op == OP_SET and c.src(c.dref[k][0]).id == ch[3]:
                        pick = k
                        break
                if pick < 0:
                    c.refuse(ERR_INPUT, "the recorded pick for %s %s names %s, which sets no value there" % (p0.row, p0.field, ch[3]))
                    return
                d.choice = i
                c.choice_used[i] = 1
                break
            if pick < 0:
                sug = suggested_setter(c, d)
                hint = ""
                if sug >= 0:
                    hint = ("; %s loads after the others by its own declaration: that orders them, it does not choose; the "
                            "launcher suggests its value" % c.src(c.dref[sug][0]).id)[:319]
                c.plan.conflict_row = p0.row
                c.plan.conflict_field = p0.field
                c.plan.conflict_digest = digest
                c.refuse(ERR_FIELD, "%s %s (pristine %d): %d packages set different values: %s. Pick one value (the pick is recorded for exactly "
                         "this set, conflict %s)%s%s" % (p0.row, p0.field, d.pristine, n_sets, allc, digest[:16],
                                                         "; the recorded pick was for another set of contributions (a package, a version or a value "
                                                         "changed): pick again" if stale >= 0 else "", hint))
                return
            set_k = pick
        base = c.dpatch(set_k).value if set_k >= 0 else d.pristine
        num, den, sm = 1, 1, 0
        lo, hi = I64_MIN, I64_MAX
        lo_k = hi_k = -1
        for k in range(a, e + 1):
            p = c.dpatch(k)
            if p.op == OP_SCALE:
                n2, d2 = p.num, p.den
                if d2 < 0:
                    n2, d2 = -n2, -d2
                g = gcd64(num, d2)
                num = c_div(num, g)
                d2 = c_div(d2, g)
                g = gcd64(n2, den)
                n2 = c_div(n2, g)
                den = c_div(den, g)
                num = num * n2
                den = den * d2
                if not (I64_MIN <= num <= I64_MAX) or not (I64_MIN <= den <= I64_MAX):
                    c.refuse(ERR_DATA_VALUE, "%s %s: the scales multiply beyond the exact range: %s" % (p0.row, p0.field, allc))
                    return
            elif p.op == OP_ADD:
                sm = sm + p.value
                if not (I64_MIN <= sm <= I64_MAX):
                    c.refuse(ERR_DATA_VALUE, "%s %s: the adds overflow: %s" % (p0.row, p0.field, allc))
                    return
            elif p.op == OP_ATLEAST and (lo_k < 0 or p.value > lo):
                lo = p.value
                lo_k = k
            elif p.op == OP_ATMOST and (hi_k < 0 or p.value < hi):
                hi = p.value
                hi_k = k
        if lo_k >= 0 and hi_k >= 0 and lo > hi:
            c.refuse(ERR_DATA_VALUE, "%s %s: the bounds cross: %s asks at least %d, %s at most %d" %
                     (p0.row, p0.field, describe(c, lo_k), lo, describe(c, hi_k), hi))
            return
        v = base * num
        if not (I64_MIN <= v <= I64_MAX):
            c.refuse(ERR_DATA_VALUE, "%s %s: %d x %d/%d overflows: %s" % (p0.row, p0.field, base, num, den, allc))
            return
        v = c_div(v, den)
        v = v + sm
        if not (I64_MIN <= v <= I64_MAX):
            c.refuse(ERR_DATA_VALUE, "%s %s: the adds overflow: %s" % (p0.row, p0.field, allc))
            return
        if lo_k >= 0 and v < lo:
            v = lo
        if hi_k >= 0 and v > hi:
            v = hi
        if v < d.f[5] or v > d.f[6]:
            c.refuse(ERR_DATA_VALUE, "%s %s would be %d, outside %d..%d (the field's range): %s" % (p0.row, p0.field, v, d.f[5], d.f[6], allc))
            return
        d.final = v
        d.done = 1
        c.plan.data_values += 1
        if v != d.pristine:
            c.plan.data_changed += 1
        a = e + 1
    for d in c.dvals:
        row = c.dpatch(d.first).row
        for m in sch.constraints:
            if m[1] != d.f[0]:
                continue
            holds, missing = when_holds(c, row, m[2])
            if holds < 0:
                c.refuse(ERR_INPUT, "constraint %s of %s %s needs the pristine %s of %s: the planner never guesses a row" % (m[0], row, d.f[0], missing, row))
                return
            if not holds:
                continue
            bad = False
            rule = m[3]
            if rule.startswith("range ") and ".." in rule:
                rlo, rhi = rule[6:].split("..", 1)
                bad = d.final < int(rlo) or d.final > int(rhi)
            elif rule == "unchanged":
                bad = d.final != d.pristine
            elif rule.startswith("sameclass "):
                cls = int(rule[10:])
                bad = (d.final == cls) != (d.pristine == cls)
            if not bad:
                continue
            c.refuse(ERR_DATA_SEMANTIC, "%s %s would be %d (pristine %d), which breaks constraint %s (when %s: %s): %s" %
                     (row, d.f[0], d.final, d.pristine, m[0], m[2], m[3], describe_all(c, d.first, d.last)))
            return
    c.computed = 1


def serialize_data(c, ordinals, closure, buf):
    if not c.data:
        return
    sch = c.schema
    record(buf, "data", "%d" % MP_DATA_FORMAT, sch.sha256, c.inp.scenario)
    for k in range(len(c.dref)):
        p = c.dpatch(k)
        ordn = "%d" % ordinals[c.dref[k][0]]
        ser = "%d" % p.serial
        val = "%d/%d" % (p.num, p.den) if p.op == OP_SCALE else "%d" % p.value
        num2 = "%d" % p.expect if p.has_expect else "-"
        record(buf, "patch", ordn, ser, p.row, p.field, op_name(p.op), val, num2, "exclusive" if p.exclusive else "-")
        if not closure and p.at:
            record(buf, "at", ordn, ser, p.at)
    if not c.computed:
        return
    used = [i for i in range(len(c.inp.pristine)) if c.pristine_used[i]]
    used.sort(key=lambda i: (c.inp.pristine[i][0].encode("latin-1"), c.inp.pristine[i][1].encode("latin-1"), i))
    for i in used:
        pr = c.inp.pristine[i]
        record(buf, "pristine", pr[0], pr[1], "%d" % pr[2])
    for d in c.dvals:
        lst = []
        for k in range(d.first, d.last + 1):
            if k > d.first and c.dref[k][0] == c.dref[k - 1][0]:
                continue
            lst.append("%d" % ordinals[c.dref[k][0]])
        record(buf, "value", c.dpatch(d.first).row, d.f[0], "%d" % d.pristine, "%d" % d.final, join_capped(lst))
        if d.choice >= 0:
            ch = c.inp.choices[d.choice]
            record(buf, "choice", ch[0], ch[1], ch[2], ch[3])


def serialize(c, refs, closure):
    inp = c.inp
    buf = []
    record(buf, "orpheus-content-closure" if closure else "orpheus-launch-plan", "1")
    if not closure:
        record(buf, "mode", mode_name(c.plan.mode))
    record(buf, "disc", inp.disc_id, inp.disc_sha256)
    for key, value, cosmetic in sorted(inp.settings, key=lambda s: (s[0].encode("latin-1"), s[1].encode("latin-1"), s[2])):   # a total order (C cmp_setting)
        if not closure or not cosmetic:
            record(buf, "setting", key, value, "cosmetic" if cosmetic else "gameplay")
    ordinals = [0] * len(inp.sources)
    ordinal = 0
    for i in c.plan.order:
        s = c.src(i)
        if closure and s.kind == KIND_TEXTURES:
            continue
        ordinal += 1
        ordinals[i] = ordinal
        o = "%d" % ordinal
        record(buf, "source", o, kind_name(s.kind), s.id, s.version, "%d" % len(s.files))
        record(buf, "digest", o, source_digest(c, i))
        if s.kind == KIND_RULES:
            record(buf, "rules", o, s.provider, list_sorted(s.owns, 256), list_sorted(s.observes, 256), s.package_sha256)
        for name, lst in (("requires", s.requires), ("incompatible", s.incompatible), ("after", s.after), ("before", s.before)):
            if lst:
                record(buf, name, o, list_sorted(join_capped(lst)))
    for i in c.plan.order:
        s = c.src(i)
        if not ordinals[i] or not s.files:
            continue
        for k in c.sorted_files[i]:
            f = s.files[k]
            record(buf, "file", "%d" % ordinals[i], f[0], "%d" % f[1], f[2])
    a = 0
    while a < len(refs):
        e = a
        key = c.src(refs[a][0]).files[refs[a][1]][0]
        while e + 1 < len(refs) and c.src(refs[e + 1][0]).files[refs[e + 1][1]][0] == key:
            e += 1
        if e > a:
            record(buf, "winner", key, "%d" % ordinals[refs[e][0]], "%d" % (e - a + 1))
        a = e + 1
    serialize_data(c, ordinals, closure, buf)
    record(buf, "end")
    return "".join(buf)


def check_catalogue(c):
    """modplan.c check_catalogue (o1-data 6e8c2c4b8, ported by mods3-join2): an unresolvable catalogue row, a duplicate row or setting and
    a self edge are refused, never skipped"""
    inp = c.inp
    pv, dv, pd = inp.providers, inp.decisions, inp.products
    for i in range(len(pv)):
        for j in range(i + 1, len(pv)):
            if pv[i]["id"] == pv[j]["id"]:
                c.refuse(ERR_INPUT, "catalogue: provider %s is listed twice" % pv[i]["id"])
    for i in range(len(dv)):
        for j in range(i + 1, len(dv)):
            if dv[i]["name"] == dv[j]["name"]:
                c.refuse(ERR_INPUT, "catalogue: decision %s is listed twice" % dv[i]["name"])
        for product in list_each_items(dv[i]["products"]):
            if find_product(inp, product) is None:
                c.refuse(ERR_INPUT, "catalogue: decision %s names product %s, which the catalogue does not define" % (dv[i]["name"], product))
                break
    for i in range(len(pd)):
        for j in range(i + 1, len(pd)):
            if pd[i]["name"] == pd[j]["name"]:
                c.refuse(ERR_INPUT, "catalogue: product %s is listed twice" % pd[i]["name"])
        if not pd[i]["keys"]:
            c.refuse(ERR_INPUT, "catalogue: product %s has no key" % pd[i]["name"])
        for key in list_each_items(pd[i]["keys"]):
            canon = canonical_key(key)
            if canon is None or canon != key:
                c.refuse(ERR_INPUT, "catalogue: product %s has the key '%s', which is not a canonical product key" % (pd[i]["name"], key))
                break
    st = inp.settings
    for i in range(len(st)):
        for j in range(i + 1, len(st)):
            if st[i][0] == st[j][0]:
                lo, hi = (st[i][1], st[j][1]) if st[i][1].encode("latin-1") < st[j][1].encode("latin-1") else (st[j][1], st[i][1])
                c.refuse(ERR_INPUT, "setting %s is given twice (%s and %s): one value per setting" % (st[i][0], lo, hi))
    for s in inp.sources:
        for r in s.requires:
            if r == s.id:
                c.refuse(ERR_CYCLE, "%s requires itself" % s.id)
        for r in s.after:
            if r == s.id:
                c.refuse(ERR_CYCLE, "%s declares itself after itself" % s.id)
        for r in s.before:
            if r == s.id:
                c.refuse(ERR_CYCLE, "%s declares itself before itself" % s.id)


def resolve(inp, schema=None):
    schema = schema or default_schema()
    plan = Plan()
    c = Ctx(inp, plan, schema)
    n = len(inp.sources)
    if n > MP_SOURCES_MAX:
        plan.code = ERR_LIMIT
        plan.refusal = "%d sources selected; at most %d" % (n, MP_SOURCES_MAX)
        return plan
    for i, s in enumerate(inp.sources):
        c.sorted_files[i] = sorted(range(len(s.files)), key=lambda k: file_sort_key(s.files[k]))
    for i in range(n):
        c.digest[i] = source_digest(c, i)
    byid = sorted(range(n), key=lambda i: (inp.sources[i].id.encode("latin-1"), inp.sources[i].kind, inp.sources[i].version.encode("latin-1")))
    # 0. the catalogue and the settings (modplan.c check_catalogue): refused, never skipped
    check_catalogue(c)
    for k in range(n):
        s = c.src(byid[k])
        if s.kind < KIND_LEGACY or s.kind > KIND_DATA or check_id(s.id) != 0:
            c.refuse(ERR_INPUT, "source '%s': not a valid id or kind" % s.id)
        elif s.malformed:
            c.refuse(ERR_INPUT, "%s: %d file names are not game paths (the first: '%s')" % (s.id, s.malformed, s.malformed_key))
        if k > 0 and s.id == c.src(byid[k - 1]).id:
            p = c.src(byid[k - 1])
            c.refuse(ERR_DUPLICATE_ID, "two selected sources are both %s (%s %s and %s %s): one version per id" %
                     (s.id, kind_name(p.kind), p.version, kind_name(s.kind), s.version))
        sf = c.sorted_files[byid[k]]
        for f in range(1, len(s.files)):
            ka, kb = s.files[sf[f - 1]][0], s.files[sf[f]][0]
            if ka == kb:
                c.refuse(ERR_ALIAS, "%s has two files that are one product %s (names that differ only in case, separators or container spelling)" % (s.id, ka))
                break
    counts = [0] * 5
    first = [-1] * 5
    second = [-1] * 5
    for k in range(n):
        kind = c.src(byid[k]).kind
        if kind < 1 or kind > 4:
            continue
        if counts[kind] == 0:
            first[kind] = byid[k]
        elif counts[kind] == 1:
            second[kind] = byid[k]
        counts[kind] += 1
    if inp.max_legacy and counts[KIND_LEGACY] > inp.max_legacy:
        c.refuse(ERR_LEGACY, "%s and %s are both trusted external builds (legacy); one at a time" % (c.src(first[1]).id, c.src(second[1]).id))
    if inp.max_textures and counts[KIND_TEXTURES] > inp.max_textures:
        c.refuse(ERR_TEXTURES, "%s and %s are both texture packs; this build plays one pack folder" % (c.src(first[3]).id, c.src(second[3]).id))
    if inp.max_rules and counts[KIND_RULES] > inp.max_rules:
        c.refuse(ERR_RULES, "%s and %s are both rules packages; this build (mod ABI 0) arms one at a time" % (c.src(first[4]).id, c.src(second[4]).id))
    ids = set(s.id for s in inp.sources)
    for k in range(n):
        s = c.src(byid[k])
        for r in s.requires:
            if r not in ids:
                c.refuse(ERR_MISSING, "%s requires %s, which is not selected" % (s.id, r))
        for r in s.incompatible:
            if r in ids:
                c.refuse(ERR_INCOMPATIBLE, "%s declares itself incompatible with %s, and both are selected" % (s.id, r))
    topo_sort(c)
    plan.mode = MODE_OFF
    for s in inp.sources:
        if s.kind == KIND_LEGACY:
            plan.mode = MODE_LEGACY
        elif plan.mode == MODE_OFF:
            plan.mode = MODE_CHECKED
    for i in plan.order:
        s = c.src(i)
        if s.kind != KIND_RULES:
            continue
        p = find_provider(inp, s.provider)
        if p is None:
            c.refuse(ERR_PROVIDER, "rules package %s names provider %s, which is not linked into this build" % (s.id, s.provider))
            continue
        if p["fixture"] and not inp.allow_fixtures:
            c.refuse(ERR_PROVIDER, "rules package %s names provider %s, a test fixture, not a mod: a player run never admits it" % (s.id, s.provider))
            continue
        bad = first_missing(s.observes, p["events"], 64)
        if bad is not None:
            c.refuse(ERR_PROVIDER, "rules package %s observes %s, which provider %s does not take" % (s.id, bad, s.provider))
            continue
        for decision in list_each_items(s.owns):
            if check_decision(c, i, decision):
                break
    resolve_data(c)
    refs = build_refs(c)
    a = 0
    while a < len(refs):
        e = a
        key = c.src(refs[a][0]).files[refs[a][1]][0]
        while e + 1 < len(refs) and c.src(refs[e + 1][0]).files[refs[e + 1][1]][0] == key:
            e += 1
        if e > a:
            plan.shared_keys += 1
            if sha_equal_everywhere(c, refs, a, e):
                plan.identical_keys += 1
        a = e + 1
    plan.canonical = serialize(c, refs, 0)
    plan.closure = serialize(c, refs, 1)
    plan.plan_sha256 = sha256(plan.canonical)
    plan.content_sha256 = sha256(plan.closure)
    if inp.lock and inp.lock != plan.plan_sha256:
        c.refuse(ERR_LOCK, "the selection was locked to plan %s..., but it resolves to %s... now (a package or file changed): review "
                 "`plan --explain` and lock again" % (inp.lock[:16], plan.plan_sha256[:16]))
    plan._ctx = c
    plan._resolved_dvals = c.dvals
    return plan


# ---- explain ----

def kind_words(kind):
    return {KIND_LEGACY: "trusted external build (legacy: its own sources and their conflicts are not visible)",
            KIND_FILES: "whole-file package",
            KIND_TEXTURES: "texture pack (presentation only: not in the content hash)",
            KIND_RULES: "rules package",
            KIND_DATA: "data package (typed patches, merged per field from the pristine data)"}.get(kind, "?")


def explain_data(inp, plan, schema):
    """resolve_data again on a scratch plan, as mp_explain does: (ctx, dvals) for the tool's own views"""
    pos = [0] * len(inp.sources)
    for k, i in enumerate(plan.order):
        pos[i] = k + 1
    scratch = Plan()
    scratch.order = list(plan.order)
    d = Ctx(inp, scratch, schema)
    d.pos = pos
    resolve_data(d)
    return d


def explain(inp, plan, schema=None):
    schema = schema or default_schema()
    out = []
    w = out.append
    pos = [0] * len(inp.sources)
    w("Launch plan (format %d): mode %s\n" % (MP_PLAN_FORMAT, mode_name(plan.mode)))
    w("  disc %s, executable sha256 %s\n" % (inp.disc_id, inp.disc_sha256))
    w("  plan sha256    %s  (support: everything below)\n" % plan.plan_sha256)
    w("  content sha256 %s  (save compatibility: file layers, rules, data, gameplay settings)\n" % plan.content_sha256)
    if plan.n == 0:
        w("Nothing is selected: the game runs as without mods.\n")
    else:
        w("Load order (a later file layer wins a file both have):\n")
    ids = set(s.id for s in inp.sources)
    for k, i in enumerate(plan.order):
        s = inp.sources[i]
        pos[i] = k + 1
        w("  %d. %-8s %s %s  [%s]%s%s\n" % (k + 1, kind_name(s.kind), s.id, s.version, kind_words(s.kind),
                                          " - " if s.label != s.id else "", s.label if s.label != s.id else ""))
        if s.kind == KIND_RULES:
            w("       provider %s, owns %s, observes %s, package sha256 %s...\n" % (s.provider, s.owns or "(nothing)", s.observes or "(nothing)",
                                                                                 s.package_sha256[:16]))
        elif s.kind == KIND_DATA:
            w("       %d patches\n" % len(s.patches))
        else:
            w("       %d files\n" % len(s.files))
        for r in s.requires:
            w("       requires %s\n" % r)
        for r in s.after:
            w("       after %s%s\n" % (r, "" if r in ids else " (not selected: no effect)"))
        for r in s.before:
            w("       before %s%s\n" % (r, "" if r in ids else " (not selected: no effect)"))
        for r in s.incompatible:
            w("       incompatible with %s\n" % r)
    c = Ctx(inp, plan, schema)
    c.pos = pos
    for i, s in enumerate(inp.sources):
        c.sorted_files[i] = sorted(range(len(s.files)), key=lambda k: file_sort_key(s.files[k]))
    refs = build_refs(c)
    if plan.shared_keys:
        w("Files in more than one layer: %d (%d with the same bytes in each):\n" % (plan.shared_keys, plan.identical_keys))
    a = 0
    while a < len(refs):
        e = a
        key = inp.sources[refs[a][0]].files[refs[a][1]][0]
        while e + 1 < len(refs) and inp.sources[refs[e + 1][0]].files[refs[e + 1][1]][0] == key:
            e += 1
        if e > a:
            win = inp.sources[refs[e][0]]
            same = sha_equal_everywhere(c, refs, a, e)
            line = "  %s: %s wins over " % (key, win.id) + ", ".join(inp.sources[refs[k][0]].id for k in range(a, e))
            if same:
                line += " (identical bytes: all of them are credited)\n"
            else:
                line += " (later in the load order: %d > %d)\n" % (pos[refs[e][0]], pos[refs[e - 1][0]])
            w(line)
        a = e + 1
    for i in plan.order:
        s = inp.sources[i]
        if s.kind != KIND_RULES:
            continue
        w("Rules package %s owns: %s\n" % (s.id, s.owns or "(no decision)"))
        p = s.owns
        while p:
            e = p.find(",")
            dname = p if e < 0 else p[:e]
            dname = dname[:63]
            dd = find_decision(inp, dname)
            w("  %s: %s\n" % (dname, "unknown decision" if dd is None else dd["products"] if dd["products"] else
                              "owns no file (a value the code computes)"))
            p = "" if e < 0 else p[e + 1:]
    for s in inp.sources:
        if s.kind != KIND_DATA:
            continue
        d = explain_data(inp, plan, schema)
        w("Data patches (schema %s..., decomp pin %s, scenario %s), each value computed from the pristine data:\n" %
          (schema.sha256[:16], schema.pin[:12], inp.scenario))
        for dv in d.dvals:
            if not dv.done:
                break
            w("  %s %s: %d -> %d%s\n" % (d.dpatch(dv.first).row, dv.f[0], dv.pristine, dv.final, " (unchanged)" if dv.final == dv.pristine else ""))
            for k in range(dv.first, dv.last + 1):
                p = d.dpatch(k)
                notpicked = (dv.choice >= 0 and p.op == OP_SET and d.src(d.dref[k][0]).id != inp.choices[dv.choice][3])
                w("       %s%s\n" % (describe(d, k), "  (not picked)" if notpicked else ""))
            if dv.choice >= 0:
                w("       the player's recorded pick: %s (conflict %s)\n" % (inp.choices[dv.choice][3], inp.choices[dv.choice][2][:16]))
        if plan.code == ERR_FIELD and plan.conflict_digest:
            w("  Conflict on %s %s: the launcher asks the player to pick one value and records it in the lock as\n"
              "    choice %s %s %s <package id>\n  (`after` orders packages, it never chooses: D4)\n" %
              (plan.conflict_row, plan.conflict_field, plan.conflict_row, plan.conflict_field, plan.conflict_digest))
        break
    layers = sum(1 for s in inp.sources if is_layer(s.kind))
    textures = sum(1 for s in inp.sources if s.kind == KIND_TEXTURES)
    if layers and textures:
        w("Note: a texture pack names textures by their pixels; a file layer that replaces a model or image file can change those, and the "
          "pack's image for it is then not used.\n")
    for s in inp.sources:
        if s.kind == KIND_LEGACY:
            w("Note: %s is a trusted external build: Orpheus sees its result, not the packages it was built from; a run with it is not a "
              "reference fixture.\n" % s.id)
    data = any(s.kind == KIND_DATA for s in inp.sources)
    if plan.code == OK:
        w("Result: OK (%s)\n" % ("nothing armed" if not plan.n else
                                 "planned; data patches are planning only in this build: the publisher that arms them is lane A3" if data else
                                 "the plan is armed as listed"))
    else:
        w("Result: REFUSED %s: %s\n  Nothing is armed: the game starts with every mod off.\n" % (code_name(plan.code), plan.refusal))
    return "".join(out)


# ---- the text input ----

KINDS = {"legacy": KIND_LEGACY, "files": KIND_FILES, "textures": KIND_TEXTURES, "rules": KIND_RULES, "data": KIND_DATA}


class ParseError(Exception):
    pass


def parse_i64(s):
    neg = s.startswith("-")
    p = s[1:] if neg else s
    if p == "":
        return None
    lim = (1 << 63) if neg else (1 << 63) - 1
    v = 0
    for ch in p:
        if ch < "0" or ch > "9":
            return None
        dgt = ord(ch) - 48
        if v > (lim - dgt) // 10:
            return None
        v = v * 10 + dgt
    return -v if neg else v


def parse_count(s):
    """modplan.c parse_count: a limit 0..1000, nothing else (a negative or garbage limit is a parse error)"""
    v = parse_i64(s)
    return v if v is not None and 0 <= v <= 1000 else None


def parse_scale(s):
    slash = s.find("/")
    if slash < 0 or slash >= 32:
        return None
    num, den = parse_i64(s[:slash]), parse_i64(s[slash + 1:])
    if num is None or den is None:
        return None
    if num < -MP_SCALE_MAX or num > MP_SCALE_MAX or den < -MP_SCALE_MAX or den > MP_SCALE_MAX:
        return None
    return num, den


def split_tokens(line, maxn=24):
    toks = []
    p, n = 0, len(line)
    while p < n and len(toks) < maxn:
        while p < n and line[p] in " \t":
            p += 1
        if p >= n:
            break
        q = p
        while q < n and line[q] not in " \t":
            q += 1
        toks.append(line[p:q])
        p = q
    return toks


def parse_input(text):
    """mp_parse_input: (Input, expect) or ParseError('line N: ...')"""
    inp = Input()
    cur = None
    expect = ""
    header = False
    lines = text.split("\n")
    for line_no, line in enumerate(lines, 1):
        line = line.rstrip("\r ")
        if line.startswith("#") or line == "":
            continue
        tok = split_tokens(line)
        n = len(tok)
        if n == 0:
            continue

        def fail(msg):
            raise ParseError(("line %d: " % line_no + msg)[:255])
        if not header:
            if n != 2 or tok[0] != "orpheus-plan-input" or tok[1] != "1":
                fail("the first line must be 'orpheus-plan-input 1'")
            header = True
        elif tok[0] == "disc" and n == 3:
            inp.disc_id = cut(tok[1], 32)
            inp.disc_sha256 = cut(tok[2], MP_HEX)
        elif tok[0] == "setting" and (n == 3 or (n == 4 and tok[3] == "cosmetic")):
            if len(inp.settings) >= MP_SETTINGS_MAX or not tok[1] or len(tok[1]) >= 64 or len(tok[2]) >= 128:
                fail("bad setting")
            inp.settings.append((tok[1], tok[2], 1 if n == 4 else 0))
        elif tok[0] == "limit":
            bad = None  # C: every bad or unknown limit is reported in turn, the last message stays
            for t in tok[1:]:
                field = next((f for pre, f in (("legacy=", "max_legacy"), ("textures=", "max_textures"), ("rules=", "max_rules"),
                                               ("fixtures=", "allow_fixtures"), ("data=", "data_planning")) if t.startswith(pre)), None)
                if field is None:
                    bad = "unknown limit %s" % t
                    continue
                v = parse_count(t[t.index("=") + 1:])     # a count 0..1000, nothing else (C parse_count)
                if v is None:
                    bad = "bad limit %s (a count 0..1000)" % t
                else:
                    setattr(inp, field, v)
            if bad is not None:
                fail(bad)
        elif tok[0] == "lock" and n == 2:
            inp.lock = cut(tok[1], MP_HEX)
        elif tok[0] == "provider" and 3 <= n <= 5:
            if len(inp.providers) >= MP_CATALOGUE_MAX:
                fail("too many providers")
            elif n == 5 and tok[4] != "fixture":
                fail("provider ID DECISIONS [EVENTS [fixture]]")
            inp.providers.append({"id": cut(tok[1], 64), "decisions": cut(tok[2], 256) if tok[2] != "-" else "",
                                  "events": cut(tok[3], 256) if n >= 4 and tok[3] != "-" else "", "fixture": 1 if n == 5 else 0})
        elif tok[0] == "decision" and n == 3:
            if len(inp.decisions) >= MP_CATALOGUE_MAX:
                fail("too many decisions")
            inp.decisions.append({"name": cut(tok[1], 64), "products": cut(tok[2], 256) if tok[2] != "-" else ""})
        elif tok[0] == "product" and n == 3:
            if len(inp.products) >= MP_CATALOGUE_MAX:
                fail("too many products")
            inp.products.append({"name": cut(tok[1], 64), "keys": cut(tok[2], 512)})
        elif tok[0] == "source" and n >= 4:
            kind = KINDS.get(tok[1], 0)
            if not kind:
                fail("unknown kind %s" % tok[1])
            cur = Source(kind, tok[2], tok[3])
            inp.sources.append(cur)
            for t in tok[4:]:
                eq = t.find("=")
                if eq < 0:
                    fail("expected key=value, got %s" % t)
                k, v = t[:eq], t[eq + 1:]
                if k == "rank":
                    r = parse_i64(v)
                    if r is None or r < -1000000 or r > 1000000:
                        fail("bad rank %s" % v)      # C: the token loop stops at the first FAIL (rc != 0)
                    else:
                        cur.rank = r
                elif k == "label":
                    cur.label = cut(v, MP_ID_MAX + 40)
                elif k == "provider":
                    cur.provider = cut(v, 64)
                elif k == "owns":
                    cur.owns = cut(v, 256)
                elif k == "observes":
                    cur.observes = cut(v, 256)
                elif k == "package":
                    cur.package_sha256 = cut(v, MP_HEX)
                elif k in ("requires", "incompatible", "after", "before"):
                    for item in list_each_items(v):
                        if add_relation(cur, k, item) != 0:
                            fail("bad %s list" % k)
                else:
                    fail("unknown source field %s" % k)
        elif tok[0] == "file" and n in (3, 4):
            if cur is None:
                fail("file before any source")
            if n == 3 and tok[2].startswith("@"):
                add_file(cur, tok[1], len(tok[2]) - 1, sha256(tok[2][1:]))
            elif n == 4:
                add_file(cur, tok[1], c_strtoull(tok[2]), tok[3])
            else:
                fail("file KEY SIZE SHA256 or file KEY @TEXT")
        elif tok[0] == "scenario" and n == 2:
            inp.scenario = cut(tok[1], 16)
        elif tok[0] == "schema" and n == 2:
            if not is_hex64(tok[1]):
                fail("schema SHA256")
            inp.data_schema = tok[1]
        elif tok[0] == "pristine" and n >= 3:
            for t in tok[2:]:
                eq = t.find("=")
                if eq < 0:
                    fail("pristine ROW FIELD=VALUE...")
                f, v = t[:eq], t[eq + 1:]
                iv = parse_i64(v)
                if iv is None or add_pristine(inp, tok[1], f, iv) != 0:
                    fail("bad pristine %s %s" % (tok[1], f))
        elif tok[0] == "patch" and n >= 6:
            p = Patch()
            if cur is None or cur.kind != KIND_DATA:
                fail("patch outside a data source")
            serial = parse_i64(tok[1])
            if serial is None or serial < 0 or serial > 0xffffffff:
                fail("bad serial %s" % tok[1])
            p.serial = serial
            p.row = cut(tok[2], MP_ROWKEY_MAX)
            p.field = cut(tok[3], MP_FIELD_MAX)
            p.op = op_parse(tok[4])
            if p.op == OP_SCALE:
                sc = parse_scale(tok[5])
                if sc is None:
                    fail("bad scale %s (N/D, |N| and |D| at most %d)" % (tok[5], MP_SCALE_MAX))
                p.num, p.den = sc
            elif p.op == 0:
                fail("unknown operation %s (set add scale atLeast atMost)" % tok[4])
            else:
                v = parse_i64(tok[5])
                if v is None:
                    fail("bad value %s (an exact integer)" % tok[5])
                p.value = v
            for t in tok[6:]:
                if t.startswith("at="):
                    if len(t) - 3 >= MP_AT_MAX:
                        fail("at= too long")
                    p.at = t[3:]
                elif t.startswith("expect="):
                    p.has_expect = 1
                    v = parse_i64(t[7:])
                    if v is None:
                        fail("bad expect=")
                    p.expect = v
                elif t == "exclusive":
                    p.exclusive = 1
                else:
                    fail("unknown patch field %s" % t)
            add_patch(cur, p)
        elif tok[0] == "choice" and n == 5:
            if add_choice(inp, tok[1], tok[2], tok[3], tok[4]) != 0:
                fail("choice ROW FIELD DIGEST OWNER")
        elif tok[0] == "expect" and n >= 2:
            expect = " ".join(tok[1:])
        else:
            fail("unknown line '%s'" % tok[0])
    if not header:
        raise ParseError("empty input")
    return inp, expect


def plan_text(text, schema=None):
    """(exit code, stdout, stderr) exactly as `modplan_test --explain FILE` with MODPLAN_CANONICAL=1"""
    try:
        inp, _ = parse_input(text)
    except ParseError as e:
        return 2, "", str(e) + "\n"
    plan = resolve(inp, schema)
    return (0 if plan.code == OK else 1), explain(inp, plan, schema) + plan.canonical, ""


if __name__ == "__main__":
    import sys
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    if len(sys.argv) == 3 and sys.argv[1] == "--explain":
        with open(sys.argv[2], "rb") as fh:
            rc, out, err = plan_text(fh.read().decode("latin-1"))
        sys.stdout.buffer.write(out.encode("latin-1"))
        sys.stderr.buffer.write(err.encode("latin-1"))
        sys.exit(rc)
    print("usage: planner.py --explain FILE")
    sys.exit(2)
