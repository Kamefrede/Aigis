#!/usr/bin/env python3
"""modwire.py: the canonical wire of the mod API contracts in Python (the same bytes AND the same refusals as
src/platform/mod/modwire.c; docs/p3/MODPROOF.md "Codecs", docs/p3/MODAPI-CONTRACTS.md "P3MW 1 limits").

    python tools/p3/modwire.py --check-vectors FILE     decode every vector written by `modstub_client vectors`, re-encode: same bytes
                                                        and the same canonical text as C
    python tools/p3/modwire.py --write-fixtures DIR     ok-*.p3mw (must validate in C) and bad-*.p3mw + .want (must be refused with that code)
    python tools/p3/modwire.py --write-corpus FILE      the strictness corpus: one line per document, `name<TAB>hex<TAB>CODE@offset`
                                                        (OK@0 = accepted); C (`modstub_client corpus FILE`) must give the same code AND offset
    python tools/p3/modwire.py --check-corpus FILE      this decoder against the same corpus
    python tools/p3/modwire.py --dump FILE              the canonical text of a document

Values: dict = REC (keys sorted bytewise on encode; the decoder refuses unsorted), list = SEQ, bool = BOOL, int >= 0 = U64, I64(n) = I64,
str = KEY (a canonical key), H(32 bytes) = HASH, bytes = BYTES. An absent value is an absent key.

Strictness (P3MW 1, identical in C): a key is 1..63 bytes of [a-z0-9._:-/@+], checked byte by byte with an explicit length (no regular
expression: `re.match(...$)` accepted a trailing LF); a document is at most DOC_MAX bytes and NODES_MAX values, checked BEFORE it is
scanned; every refusal is a typed WireError(code, offset) with the C code name and the same offset."""
import hashlib
import struct
import sys
from pathlib import Path

MAGIC = b"P3MW"
FORMAT, FORMAT_MIN = 1, 1
KEY_MAX, DEPTH_MAX, COUNT_MAX, BYTES_MAX = 63, 8, 4096, 65536
DOC_MAX = 1 << 20          # bytes of one document, header included (MW_DOC_MAX)
NODES_MAX = 1 << 16        # values of one document, the root record included (MW_NODES_MAX): the aggregate work budget
U64, I64T, BOOL, KEY, HASH, BYTES, REC, SEQ = range(1, 9)
KEY_BYTES = frozenset(b"abcdefghijklmnopqrstuvwxyz0123456789._:-/@+")


class WireError(Exception):
    def __init__(self, code, at=0):
        super().__init__("%s@%d" % (code, at))
        self.code, self.at = code, at


class I64(int):
    """a signed 64-bit value (plain ints are U64)"""


class H(bytes):
    """a 32-byte SHA-256"""

    def __new__(cls, b):
        if len(b) != 32:
            raise ValueError("H wants 32 bytes")
        return bytes.__new__(cls, b)


def key_ok(k):
    """the canonical key test of C's mw_key_ok: bytes, explicit length 1..63, every byte in the closed set"""
    if not isinstance(k, (bytes, bytearray)):
        return False
    return 1 <= len(k) <= KEY_MAX and all(c in KEY_BYTES for c in k)


def _keybytes(k):
    if isinstance(k, str):
        try:
            k = k.encode("ascii")
        except UnicodeEncodeError:
            raise WireError("KEY")
    if not isinstance(k, (bytes, bytearray)) or not key_ok(k):
        raise WireError("KEY")
    return bytes(k)


def _key(k):
    b = _keybytes(k)
    return bytes([len(b)]) + b


class _Enc:
    def __init__(self):
        self.nodes = 0

    def node(self):
        self.nodes += 1
        if self.nodes > NODES_MAX:
            raise WireError("NODES")

    def value(self, v, depth):
        self.node()
        if isinstance(v, bool):
            return bytes([BOOL, 1 if v else 0])
        if isinstance(v, I64):
            if not -(1 << 63) <= v < (1 << 63):
                raise WireError("LEN")
            return bytes([I64T]) + struct.pack("<q", v)
        if isinstance(v, int):
            if not 0 <= v < (1 << 64):
                raise WireError("LEN")
            return bytes([U64]) + struct.pack("<Q", v)
        if isinstance(v, str):
            return bytes([KEY]) + _key(v)
        if isinstance(v, H):
            return bytes([HASH]) + bytes(v)
        if isinstance(v, (bytes, bytearray)):
            if len(v) > BYTES_MAX:
                raise WireError("LEN")
            return bytes([BYTES]) + struct.pack("<I", len(v)) + bytes(v)
        if isinstance(v, (dict, list)):
            if depth + 1 >= DEPTH_MAX:
                raise WireError("DEPTH")
            if len(v) > COUNT_MAX:
                raise WireError("COUNT")
            out = bytearray([REC if isinstance(v, dict) else SEQ]) + struct.pack("<I", len(v))
            if isinstance(v, dict):
                for k in sorted(v, key=_keybytes):
                    out += _key(k) + self.value(v[k], depth + 1)
            else:
                for e in v:
                    out += self.value(e, depth + 1)
            return bytes(out)
        raise WireError("TAG")


def encode(domain, version, root, fmt=FORMAT):
    """the document bytes of ROOT (a dict); a typed WireError for anything the format cannot carry"""
    if not isinstance(root, dict):
        raise WireError("SHAPE")
    if not isinstance(version, int) or isinstance(version, bool) or not 0 <= version <= 0xFFFF:
        raise WireError("LEN")
    enc = _Enc()
    enc.node()
    out = bytearray(MAGIC) + bytes([fmt]) + _key(domain) + struct.pack("<H", version)
    if len(root) > COUNT_MAX:
        raise WireError("COUNT")
    out += bytes([REC]) + struct.pack("<I", len(root))
    for k in sorted(root, key=_keybytes):
        out += _key(k) + enc.value(root[k], 1)
    if len(out) > DOC_MAX:
        raise WireError("SIZE")
    return bytes(out)


class _Dec:
    """the walk of C's mw_parse, offset for offset: `need(k)` at cursor `off` of a value starting at `start` refuses TRUNC at start+off"""

    def __init__(self, b):
        self.b = b
        self.nodes = 0

    def walk(self, start, depth):
        b, n = self.b, len(self.b) - start
        off = 1

        def need(k):
            if k > n - off:
                raise WireError("TRUNC", start + off)

        if n < 1:
            raise WireError("TRUNC", start)
        self.nodes += 1
        if self.nodes > NODES_MAX:
            raise WireError("NODES", start)
        t = b[start]
        if t in (U64, I64T):
            need(8)
            raw = b[start + 1:start + 9]
            return (I64(struct.unpack("<q", raw)[0]) if t == I64T else struct.unpack("<Q", raw)[0]), start + 9
        if t == BOOL:
            need(1)
            if b[start + 1] > 1:
                raise WireError("BOOL", start + 1)
            return b[start + 1] == 1, start + 2
        if t == KEY:
            need(1)
            need(1 + b[start + 1])
            k = b[start + 2:start + 2 + b[start + 1]]
            if not key_ok(k):
                raise WireError("KEY", start + 1)
            return k.decode("ascii"), start + 2 + len(k)
        if t == HASH:
            need(32)
            return H(bytes(b[start + 1:start + 33])), start + 33
        if t == BYTES:
            need(4)
            cnt = struct.unpack("<I", b[start + 1:start + 5])[0]
            if cnt > BYTES_MAX:
                raise WireError("LEN", start + 1)
            off += 4
            need(cnt)
            return bytes(b[start + 5:start + 5 + cnt]), start + 5 + cnt
        if t in (REC, SEQ):
            if depth >= DEPTH_MAX:
                raise WireError("DEPTH", start)
            need(4)
            cnt = struct.unpack("<I", b[start + 1:start + 5])[0]
            if cnt > COUNT_MAX:
                raise WireError("COUNT", start + 1)
            off += 4
            if t == SEQ:
                out = []
                for _ in range(cnt):
                    v, end = self.walk(start + off, depth + 1)
                    out.append(v)
                    off = end - start
                return out, start + off
            out, last = {}, None
            for _ in range(cnt):
                need(1)
                kn = b[start + off]
                need(1 + kn)
                k = bytes(b[start + off + 1:start + off + 1 + kn])
                if not key_ok(k):
                    raise WireError("KEY", start + off)
                if last is not None and not last < k:
                    raise WireError("ORDER", start + off)
                last = k
                off += 1 + kn
                v, end = self.walk(start + off, depth + 1)
                off = end - start
                out[k.decode("ascii")] = v
            return out, start + off
        raise WireError("TAG", start)


def decode(b):
    """-> (domain, version, format, root dict); raises WireError with the C codec's code and offset"""
    if not isinstance(b, (bytes, bytearray)):
        raise WireError("SHAPE")
    b = bytes(b)
    n = len(b)
    if n > DOC_MAX:
        raise WireError("SIZE", 0)
    if n < 5 or b[:4] != MAGIC:
        raise WireError("MAGIC")
    if not FORMAT_MIN <= b[4] <= FORMAT:
        raise WireError("FORMAT", 4)
    off = 5
    if n - off < 1 or n - off - 1 < b[off] or not key_ok(b[off + 1:off + 1 + b[off]]):
        raise WireError("DOMAIN", off)
    domain = b[off + 1:off + 1 + b[off]].decode("ascii")
    off += 1 + b[off]
    if n - off < 2:
        raise WireError("TRUNC", off)
    version = struct.unpack("<H", b[off:off + 2])[0]
    off += 2
    if n - off < 1 or b[off] != REC:
        raise WireError("SHAPE", off)
    root, end = _Dec(b).walk(off, 1)
    if end != n:
        raise WireError("TRAIL", end)
    return domain, version, b[4], root


def text(v):
    """the canonical text (C's mw_dump): an I64 always carries its sign (+5, -5, +0), a U64 never does, so the text of two different
    values is never the same; identity is still the BYTES (digest), never this text"""
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, I64):
        return "%+d" % int(v)
    if isinstance(v, int):
        return str(int(v))
    if isinstance(v, str):
        return "'%s'" % v
    if isinstance(v, H):
        return "#" + bytes(v).hex()
    if isinstance(v, bytes):
        return 'x"%s"' % v.hex()
    if isinstance(v, list):
        return "[" + ",".join(text(e) for e in v) + "]"
    if isinstance(v, dict):
        return "{" + ",".join("%s=%s" % (k, text(v[k])) for k in sorted(v, key=lambda s: s.encode("ascii"))) + "}"
    raise TypeError(v)


def dump(b):
    try:
        d, ver, _, root = decode(b)
    except WireError as e:
        return "!%s@%d" % (e.code, e.at)
    return "%s@%d%s" % (d, ver, text(root))


def digest(b):
    return hashlib.sha256(bytes(b)).hexdigest()


# ------------------------------------------------------------------------------------------------ the proof receipt (src/platform/mod/modcodec.c)
RECEIPT_STATUS = ("active", "compiled-out", "off", "refused", "safe")
RECEIPT_ROLES = ("ctl", "new")


def receipt(case, mode, target, route, end, flips, traps, state_sha, status, fixture_sha, witnesses, exit_code=None, audio_sha=None,
            shots_sha=None, plan_sha=None, draws=None):
    """p3.receipt v1 (stage 0b; kept so the archived 0b receipts still decode: tools/p3/tests/modproof/receipts/). New runs write v2."""
    if status not in RECEIPT_STATUS:
        raise ValueError("receipt status %r" % status)
    root = dict(case=case, mode=mode, target=target, route=route, end=end, flips=int(flips), traps=int(traps), state=H(bytes.fromhex(state_sha)),
                status=status, fixture=H(bytes.fromhex(fixture_sha)),
                witnesses=[dict(site=s, count=int(c)) for s, c in sorted(witnesses.items(), key=lambda kv: kv[0].encode()) if c > 0])
    if exit_code is not None:
        root["exit"] = I64(exit_code)
    for k, v in (("audio", audio_sha), ("shots", shots_sha), ("plan", plan_sha)):
        if v:
            root[k] = H(bytes.fromhex(v))
    if draws is not None:
        root["draws"] = int(draws)
    return encode("p3.receipt", 1, root)


def receipt2(r):
    """p3.receipt v2: one run of one role (new = the commit under test, ctl = its clean control), everything the judge needs, nothing
    the judge must re-read from a mutable place. R is a dict:
      case mode role target route end(key) ends(bool) rc(int|None: the PROCESS exit of the game, not the script text) flips traps steps_n
      steps(hex: sha256 of the step ledger) states_n state(hex) audio?(hex) shots?(hex) plan?(hex) out(hex: sha256 of the run's own output)
      binary(hex: sha256 of the executable) flat(hex40: sha1 of the flattened route) status refusal?(key) source(key: fresh|cache|reuse)
      fixture(hex: sha256 of inputs.json) deliveries{site: n} diagnostics{site: n} draws?
    Absent measurements are absent keys, never zero. A zero count is not written. A run that did not end as its route says carries no
    deliveries (C refuses DELIVERY_UNENDED)."""
    if r["status"] not in RECEIPT_STATUS:
        raise ValueError("receipt status %r" % r["status"])
    if r["role"] not in RECEIPT_ROLES:
        raise ValueError("receipt role %r" % r["role"])
    hx = lambda v: H(bytes.fromhex(v))
    rows = lambda d: [dict(site=s, count=int(c)) for s, c in sorted(d.items(), key=lambda kv: kv[0].encode()) if c > 0]
    root = dict(case=r["case"], mode=r["mode"], role=r["role"], target=r["target"], route=r["route"], end=r["end"], ends=bool(r["ends"]),
                flips=int(r["flips"]), traps=int(r["traps"]), steps_n=int(r["steps_n"]), steps=hx(r["steps"]), states_n=int(r["states_n"]),
                state=hx(r["state"]), out=hx(r["out"]), binary=hx(r["binary"]), flat=bytes.fromhex(r["flat"]), status=r["status"],
                source=r["source"], fixture=hx(r["fixture"]), deliveries=rows(r.get("deliveries") or {}),
                diagnostics=rows(r.get("diagnostics") or {}))
    if r.get("rc") is not None:
        root["rc"] = I64(int(r["rc"]))
    for k in ("audio", "shots", "plan"):
        if r.get(k):
            root[k] = hx(r[k])
    if r.get("refusal"):
        root["refusal"] = r["refusal"]
    if r.get("draws") is not None:
        root["draws"] = int(r["draws"])
    if not r["ends"] and root["deliveries"]:
        raise ValueError("a run that did not end as its route says delivers nothing")
    return encode("p3.receipt", 2, root)


def write_fixtures(d):
    d = Path(d)
    d.mkdir(parents=True, exist_ok=True)
    z = "00" * 32
    a = "ab" * 32
    good = receipt("armed", "identity", "lx", "visit", "exit-0", 5410, 0, a, "active", z, {"battle.begin": 2, "damage.before_clamp": 40},
                   exit_code=0, audio_sha=a, plan_sha=a, draws=413)
    (d / "ok-receipt.p3mw").write_bytes(good)
    (d / "ok-receipt-minimal.p3mw").write_bytes(receipt("off", "hard-off", "w64", "ng", "exit-0", 53529, 0, a, "off", z, {}))
    g2 = dict(case="armed", mode="armed", role="new", target="w32", route="ng", end="exit-0", ends=True, rc=0, flips=53529, traps=0, steps_n=74,
              steps=a, states_n=300, state=a, audio=a, out=a, binary=a, flat="cd" * 20, status="active", source="fresh", fixture=z,
              deliveries={"battle.begin": 1, "damage.before_clamp.defer": 3}, diagnostics={"ev.battle.begin": 1, "trace.rand": 132}, draws=132)
    good2 = receipt2(g2)
    (d / "ok-receipt2.p3mw").write_bytes(good2)
    (d / "ok-receipt2-refused.p3mw").write_bytes(receipt2(dict(g2, status="refused", refusal="unavailable", deliveries={}, diagnostics={}, role="new")))
    bad = []
    root = decode(good)[3]
    r = dict(root); r["witnesses"] = [dict(site="battle.begin", count=0)]
    bad.append(("witness-zero", encode("p3.receipt", 1, r), "WITNESS_ZERO"))
    r = dict(root); r["enabled"] = True
    bad.append(("unknown-key", encode("p3.receipt", 1, r), "SCHEMA_UNKNOWN_KEY"))
    r = dict(root); del r["state"]
    bad.append(("missing-state", encode("p3.receipt", 1, r), "SCHEMA_MISSING"))
    r = dict(root); r["status"] = "enabled"
    bad.append(("status", encode("p3.receipt", 1, r), "STATUS"))
    r = dict(root); r["flips"] = I64(5410)
    bad.append(("type", encode("p3.receipt", 1, r), "SCHEMA_TYPE"))
    bad.append(("domain", encode("p3.receipt", 9, root), "UNKNOWN_DOMAIN"))
    raw = bytearray(good)
    raw[4] = 0
    bad.append(("old-wire", bytes(raw), "WIRE"))
    bad.append(("trailing", good + b"\0", "WIRE"))
    r2 = decode(good2)[3]
    x = dict(r2); x["ends"] = False
    bad.append(("v2-unended-delivery", encode("p3.receipt", 2, x), "DELIVERY_UNENDED"))
    x = dict(r2); x["role"] = "both"
    bad.append(("v2-role", encode("p3.receipt", 2, x), "ROLE"))
    x = dict(r2); x["source"] = "guess"
    bad.append(("v2-source", encode("p3.receipt", 2, x), "SOURCE"))
    x = dict(r2); x["flat"] = b"\1" * 19
    bad.append(("v2-flat", encode("p3.receipt", 2, x), "FLAT"))
    x = dict(r2); x["deliveries"] = [dict(count=1, site="b"), dict(count=1, site="a")]
    bad.append(("v2-delivery-order", encode("p3.receipt", 2, x), "WITNESS_ORDER"))
    x = dict(r2); x["status"] = "active"; x["refusal"] = "unavailable"
    bad.append(("v2-refusal-active", encode("p3.receipt", 2, x), "REFUSAL"))
    x = dict(r2); x["witnesses"] = []
    bad.append(("v2-v1-field", encode("p3.receipt", 2, x), "SCHEMA_UNKNOWN_KEY"))
    for name, b, want in bad:
        (d / ("bad-%s.p3mw" % name)).write_bytes(b)
        (d / ("bad-%s.want" % name)).write_text(want)
    return len(bad)


# ------------------------------------------------------------------------------------------------ the strictness corpus (C and Python, code AND offset)
def _hdr(domain=b"t.x", version=1, fmt=FORMAT):
    return MAGIC + bytes([fmt, len(domain)]) + domain + struct.pack("<H", version)


def _rec(items):
    """raw REC bytes from [(key bytes, value bytes)] in the given order (the corpus builds non-canonical documents too)"""
    out = bytearray([REC]) + struct.pack("<I", len(items))
    for k, v in items:
        out += bytes([len(k)]) + k + v
    return bytes(out)


def _seq(vals):
    return bytes([SEQ]) + struct.pack("<I", len(vals)) + b"".join(vals)


def _u(v):
    return bytes([U64]) + struct.pack("<Q", v)


def corpus():
    """-> [(name, bytes)]: every key byte, prefix ordering, NUL, LF, 63/64, signed bounds, mixed bad fields, every truncation, the depth,
    count, length, size and node boundaries"""
    out = []
    for c in range(256):                                   # every key byte as the whole key of a field
        out.append(("keybyte-%02x" % c, _hdr() + _rec([(bytes([c]), _u(1))])))
    for c in (0x0a, 0x00, 0x41, 0x20, 0xff):                # a legal key + one bad byte at the end (the regex `$` accepted LF)
        out.append(("key63-%02x" % c, _hdr() + _rec([(b"a" * 62 + bytes([c]), _u(1))])))
        out.append(("keyval-%02x" % c, _hdr() + _rec([(b"k", bytes([KEY, 2]) + b"a" + bytes([c]))])))
    out.append(("key63", _hdr() + _rec([(b"a" * 63, _u(1))])))
    out.append(("key64", _hdr() + _rec([(b"a" * 64, _u(1))])))
    out.append(("key0", _hdr() + _rec([(b"", _u(1))])))
    out.append(("domain64", _hdr(domain=b"d" * 64) + _rec([])))
    out.append(("domain-lf", _hdr(domain=b"t.x\n") + _rec([])))
    out.append(("order-prefix", _hdr() + _rec([(b"a", _u(1)), (b"aa", _u(2))])))
    out.append(("order-prefix-rev", _hdr() + _rec([(b"aa", _u(1)), (b"a", _u(2))])))
    out.append(("order-dup", _hdr() + _rec([(b"a", _u(1)), (b"a", _u(2))])))
    out.append(("order-bytes", _hdr() + _rec([(b"ab", _u(1)), (b"aa", _u(2))])))
    for name, v in (("i64-min", -(1 << 63)), ("i64-max", (1 << 63) - 1), ("i64-zero", 0), ("i64-m1", -1)):
        out.append((name, _hdr() + _rec([(b"v", bytes([I64T]) + struct.pack("<q", v))])))
    out.append(("u64-max", _hdr() + _rec([(b"v", _u((1 << 64) - 1))])))
    for bv in (0, 1, 2, 255):
        out.append(("bool-%d" % bv, _hdr() + _rec([(b"v", bytes([BOOL, bv]))])))
    for tg in (0, 9, 255):
        out.append(("tag-%d" % tg, _hdr() + _rec([(b"v", bytes([tg]) + b"\0" * 8)])))
    # mixed bad fields: the FIRST problem in byte order wins, in both languages
    out.append(("mixed-key-then-bool", _hdr() + _rec([(b"A", _u(1)), (b"b", bytes([BOOL, 7]))])))
    out.append(("mixed-bool-then-key", _hdr() + _rec([(b"a", bytes([BOOL, 7])), (b"B", _u(1))])))
    out.append(("mixed-order-then-tag", _hdr() + _rec([(b"b", _u(1)), (b"a", bytes([99]))])))
    # depth: the root is depth 1; a container at depth 7 holds values, depth 8 is refused
    nest = _u(1)
    for depth in range(7, 1, -1):
        nest = _seq([nest])
    out.append(("depth-7", _hdr() + _rec([(b"v", nest)])))
    out.append(("depth-8", _hdr() + _rec([(b"v", _seq([nest]))])))
    out.append(("count-4096", _hdr() + _rec([(b"v", _seq([bytes([BOOL, 0])] * 4096))])))
    out.append(("count-4097", _hdr() + _rec([(b"v", bytes([SEQ]) + struct.pack("<I", 4097) + bytes([BOOL, 0]) * 4097)])))
    out.append(("bytes-65536", _hdr() + _rec([(b"v", bytes([BYTES]) + struct.pack("<I", 65536) + b"\0" * 65536)])))
    out.append(("bytes-65537", _hdr() + _rec([(b"v", bytes([BYTES]) + struct.pack("<I", 65537) + b"\0" * 65537)])))
    # size: 16 blobs of 64 KiB = 1,048,678 bytes (the review's counterexample) is over DOC_MAX
    blob = bytes([BYTES]) + struct.pack("<I", 65536) + b"\0" * 65536
    out.append(("size-16x64k", _hdr() + _rec([(b"v", _seq([blob] * 16))])))
    fit = _hdr() + _rec([(b"v", _seq([blob] * 15))])
    pad = DOC_MAX - len(fit) - 7                       # one more field "w" (1 + 1 key bytes, tag, u32) = BYTES of pad bytes: exactly DOC_MAX
    exact = _hdr() + _rec([(b"v", _seq([blob] * 15)), (b"w", bytes([BYTES]) + struct.pack("<I", pad) + b"\0" * pad)])
    out.append(("size-exact", exact if pad <= BYTES_MAX else fit))
    out.append(("size-plus1", exact + b"\0" if pad <= BYTES_MAX else fit + b"\0"))
    # nodes: 16 SEQs of 4095 bools + the root and the outer SEQ = 65,538 values: refused NODES (bytes and counts are fine)
    inner = _seq([bytes([BOOL, 1])] * 4095)
    out.append(("nodes-over", _hdr() + _rec([(b"v", _seq([inner] * 16))])))
    out.append(("nodes-under", _hdr() + _rec([(b"v", _seq([inner] * 15))])))
    # every truncation of one document with every tag
    good = encode("t.doc", 3, {"b": True, "h": H(bytes(range(32))), "i": I64(-5), "k": "agi", "r": {"x": 0}, "s": [1, b"\0\xff"], "u": 7})
    out.append(("good", good))
    for i in range(len(good)):
        out.append(("trunc-%03d" % i, good[:i]))
    out.append(("trail", good + b"\0"))
    out.append(("magic", b"P3MX" + good[4:]))
    out.append(("format-0", good[:4] + b"\0" + good[5:]))
    out.append(("format-2", good[:4] + b"\2" + good[5:]))
    return out


def corpus_answer(b):
    try:
        decode(b)
        return "OK@0"
    except WireError as e:
        return "%s@%d" % (e.code, e.at)


def write_corpus(path):
    rows = corpus()
    with open(path, "w", encoding="ascii", newline="\n") as f:
        for name, b in rows:
            f.write("%s\t%s\t%s\n" % (name, b.hex(), corpus_answer(b)))
    return len(rows)


def check_corpus(path):
    n = fails = 0
    for line in Path(path).read_text(encoding="ascii").splitlines():
        name, hx, want = line.split("\t")
        n += 1
        got = corpus_answer(bytes.fromhex(hx))
        if got != want:
            print("modwire corpus %s: want %s, got %s" % (name, want, got))
            fails += 1
    # the corpus itself must still be what corpus() makes (a hand edit of the file is a different corpus)
    if [r[0] for r in corpus()] != [l.split("\t")[0] for l in Path(path).read_text(encoding="ascii").splitlines()]:
        print("modwire corpus: the file is not the corpus this modwire.py makes (regenerate with --write-corpus)")
        fails += 1
    print("modwire corpus: %d documents, %d failed" % (n, fails))
    return 1 if fails else 0


def check_vectors(path):
    n = fails = 0
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        name, hx, ctext = line.split("\t")
        b = bytes.fromhex(hx)
        n += 1
        d, ver, fmt, root = decode(b)
        again = encode(d, ver, root, fmt)
        if again != b:
            print("modwire: vector %s: re-encoded bytes differ" % name)
            fails += 1
        if dump(b) != ctext:
            print("modwire: vector %s: text differs:\n  C:  %s\n  py: %s" % (name, ctext, dump(b)))
            fails += 1
    # negative: the Python decoder refuses what the C decoder refuses
    good = encode("t.x", 1, {"a": 1, "b": True})
    for mutate, code in ((lambda x: x + b"\0", "TRAIL"), (lambda x: x[:-1], "TRUNC"), (lambda x: x[:4] + b"\2" + x[5:], "FORMAT"),
                         (lambda x: x.replace(b"\x03\x01", b"\x03\x02"), "BOOL"), (lambda x: x.replace(b"\x01a", b"\x01z"), "ORDER")):
        n += 1
        try:
            decode(mutate(good))
            print("modwire: a %s mutation was accepted" % code)
            fails += 1
        except WireError as e:
            if e.code != code:
                print("modwire: a %s mutation gave %s" % (code, e.code))
                fails += 1
    # the encoder refuses what it cannot carry, typed (never a Python exception of another kind)
    for name, fn, code in (("lf key", lambda: encode("t.x", 1, {"ack\n": True}), "KEY"),
                           ("unicode key", lambda: encode("t.x", 1, {"\u00e9": 1}), "KEY"),
                           ("upper key", lambda: encode("t.x", 1, {"A": 1}), "KEY"),
                           ("negative u64", lambda: encode("t.x", 1, {"a": -1}), "LEN"),
                           ("float", lambda: encode("t.x", 1, {"a": 1.5}), "TAG"),
                           ("version", lambda: encode("t.x", 70000, {}), "LEN"),
                           ("size", lambda: encode("t.x", 1, {"v": [b"\0" * 65536] * 16}), "SIZE")):
        n += 1
        try:
            fn()
            print("modwire: the encoder accepted %s" % name)
            fails += 1
        except WireError as e:
            if e.code != code:
                print("modwire: the encoder refused %s as %s, not %s" % (name, e.code, code))
                fails += 1
    # an I64 and a U64 of the same number print differently (the text is never an identity, but it must not mislead either)
    n += 1
    if dump(encode("t.x", 1, {"a": 5})) == dump(encode("t.x", 1, {"a": I64(5)})):
        print("modwire: U64 5 and I64 5 print the same")
        fails += 1
    print("modwire: %d vector checks, %d failed" % (n, fails))
    return 1 if fails else 0


def main(argv):
    if len(argv) == 2 and argv[0] == "--check-vectors":
        return check_vectors(argv[1])
    if len(argv) == 2 and argv[0] == "--write-fixtures":
        n = write_fixtures(argv[1])
        print("modwire: wrote 4 good and %d bad fixtures to %s" % (n, argv[1]))
        return 0
    if len(argv) == 2 and argv[0] == "--write-corpus":
        print("modwire: %d corpus documents in %s" % (write_corpus(argv[1]), argv[1]))
        return 0
    if len(argv) == 2 and argv[0] == "--check-corpus":
        return check_corpus(argv[1])
    if len(argv) == 2 and argv[0] == "--dump":
        print(dump(Path(argv[1]).read_bytes()))
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
