#!/usr/bin/env python3
"""state_diff.py A B [--names=A,B] [--json] [--no-ignore] : compare the GAME state of two RAM images (a PCSX2 savestate .p2s, or an Orpheus P4PC_DUMP_RAM dump .bin)
field by field, never raw RAM.

The field table is generated from the decomp headers (gen_fields.py -> fields.json): DatGlobal at gGlobalWork, DatPc gPcs[PC_MAX], MtScene, with every struct
member, offset, size and element type taken from the headers (compiled for the EE's type widths). A difference is reported as a path through those structs
(`gGlobalWork.heroStatus.socialLink.progress[3]`, `gPcs[2].equipments[1].value`) and flags by their FLG_ name. When a header member is renamed the path follows after
`gen_fields.py` is re-run; a table older than the decomp is reported by `gen_fields.py --check`.

Compared too: the item counts behind heroEquip.itemCounts, the RpRandom generator state (RpRandomGlobals at rwGlobals + *iGpffffba88, 31 words and the two indices), the
models the engine holds (sMdlListTails: the model ids per ModelType as a multiset), the kwln task-name multiset. Left out on purpose (IGNORE below, printed with --list-ignore): host pointers (every pointer-typed member: guest heap addresses), play time and the
other counters that differ by run length, memory that is not game state.

Output per region: MATCH, EXPECTED (every difference is one the unaligned RNG or the standing time of a checkpoint explains: the EXPECTED table says why, per member), or DIFF with the
differing members and both values. Exit code 0 when no region is DIFF (1 otherwise), 2 on a usage error.
"""
import struct, sys, os, json
from collections import Counter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p2s
from oraclefields import Fields

F = Fields()

# path -> reason. A path is `<root>[.<member>[idx]]...` with the element index of an array in brackets; a prefix ignores everything below it.
IGNORE = {
    "gGlobalWork.auxData[47]": "play time in game frames: depends on how long each side ran before the checkpoint",
    "gPcs[0].persona": "gPcs[0] is the unused slot (pcId 0): its persona area holds guest heap pointers",
    "gMtScene.shakeOffset": "screen-shake state",
    "gMtScene.unk_40": "the unnamed tail of the scene object (0x70 bytes): resource-list heap pointers and timers",
}
# Differences that are reported but expected while the two RNG streams are not aligned (an earlier batch / an earlier batch measured): the region shows "EXPECTED" instead of "DIFF" when every
# difference in it is one of these. `path` is a prefix of the member path with array indices as `[*]`.
EXPECTED = {
    "gGlobalWork.auxData[56]": "rng: sfl_cursor.c stores a voice id there (a random pick)",
    "gPcs[*].equipments[*].defense": "rng: rolled equipment values",
    "gPcs[*].equipments[*].evasion": "rng: rolled equipment values",
    "gGlobalWork.heroStatus.physicalState.fatigueCounter": "rng: the day change rolls the fatigue counter of the hero",
    "gGlobalWork.heroStatus.physicalState.oldFatigueCounter": "rng: copy of the fatigue counter taken at the day change",
    "gPcs[*].physicalState.physicalCondition": "rng: the day change rolls whether a party member is tired or sick (Yukari SICK in retail, GOOD in the port on 5/12)",
    "gGlobalWork.heroStatus.physicalState.physicalCondition": "rng: the day change rolls the hero's condition",
    "gPcs[*].physicalState.fatigueCounter": "rng: the day change rolls the fatigue counters of the party",
    "gPcs[*].physicalState.oldFatigueCounter": "rng: copy of the fatigue counter taken at the day change",
    "gGlobalWork.flags bit 3125": "timing: FLG_HERO_HANDS_IN_POCKET is set after 60 standing frames (k_vpad.c), the checkpoints stand a different time",
    "gGlobalWork.heroName": "inputs: the New Game name entry differs between the retail tape and the port route by design",
}
# Exact-address expectations (not generalised: `gPcs[0]` stays `gPcs[0]`). Gate 612 made the old `unused1d0` (gPcs[0] + 0x1d0, 320 bytes) a part of `altEquipments[20]`; a
# blanket `gPcs[*].altEquipments` entry would hide every party member's real equipment differences (the paths are generalised to `[*]`). What the hero's name does there is
# the nominal pcId-0 alias of gDatNameWork (datApplySaveImage, g_data_2.c: memset/memcpy of firstName 0x12 bytes at 0x00833bb0, secondName 0x12 at 0x00833bd0, fullName 0x24 at
# 0x00833bf0; retail 00179118..ac), so only the leaves (and blobs) that lie wholly inside those three byte ranges of gPcs[0].altEquipments are expected.
EXPECTED_ADDR = (
    ("gPcs[0].altEquipments[", ((0x00833bb0, 0x00833bc2), (0x00833bd0, 0x00833be2), (0x00833bf0, 0x00833c14)), "inputs: the hero's name (gDatNameWork first/second/full name, the pcId-0 alias of gPcs[0].altEquipments)"),
)
IGNORE_NOTES = {
    "every pointer-typed member": "guest heap addresses (allocator order differs between retail and the port)",
    "gFrameCount and the other counters": "host frame counter: the port counts from process start, retail from the savestate/boot",
    "RW heap contents, GS/VU/SPR/IOP RAM": "host- or emulator-internal",
    "task / scene object addresses, kwln task work": "heap addresses; the task NAMES are compared",
    "play time (save header), real-time clocks": "wall/emulated time",
}
# members behind a pointer that are game state: path -> (element type, count, label function)
DEREFS = {
    "gGlobalWork.heroEquip.itemCounts": ("u16", 300, lambda i: "item id %d" % (4000 + i)),   # DatHeroEquipment.itemCounts: "Stock of each consumable item id from 4000 (300 entries)"
}
BITSETS = ("flags", "charIdBits", "personaSlotBits")   # u32 arrays that hold one bit per id: reported as set/clear lists


def scalar_fmt(t, size):
    if t.startswith("f") and t[1:].isdigit():
        return {4: "<f", 8: "<d"}[size]
    signed = (t.startswith("s") and t[1:].isdigit()) or t in ("int", "short", "long", "char")
    return {1: "<b" if signed else "<B", 2: "<h" if signed else "<H", 4: "<i" if signed else "<I", 8: "<q" if signed else "<Q"}.get(size)


def fmt_val(v):
    if isinstance(v, float):
        return repr(v)
    return "%d (0x%x)" % (v, v & 0xffffffff) if v < 0 or v > 9 else str(v)


class Differ:
    def __init__(self, na, nb, use_ignore=True):
        self.na, self.nb = na, nb
        self.ignore = IGNORE if use_ignore else {}
        self.lines = []
        self.skipped = Counter()

    def ignored(self, path):
        for p in self.ignore:
            if path == p or path.startswith(p + ".") or path.startswith(p + "["):
                self.skipped[p] += 1
                return True
        return False

    # one leaf (scalar element or blob)
    def leaf(self, path, base, off, f, a, b):
        t = f["elem"]
        size = f["esize"]
        fmt = scalar_fmt(t, size)
        if fmt and size <= 8 and len(a) == size:
            va, vb = struct.unpack(fmt, a)[0], struct.unpack(fmt, b)[0]
            self.lines.append("  %s (0x%08x): %s=%s %s=%s" % (path, base + off, self.na, fmt_val(va), self.nb, fmt_val(vb)))
        else:
            self.blob(path, base + off, a, b)

    def blob(self, path, addr, a, b):
        n = sum(1 for i in range(len(a)) if a[i] != b[i])
        first = next(i for i in range(len(a)) if a[i] != b[i])
        self.lines.append("  %s (0x%08x+%#x): %d bytes differ, first at +%#x: %s=%s %s=%s" % (path, addr, len(a), n, first, self.na, a[first:first + 8].hex(), self.nb, b[first:first + 8].hex()))

    def bitset(self, path, a, b, names):
        for i in range(len(a) // 4):
            wa, wb = struct.unpack_from("<I", a, i * 4)[0], struct.unpack_from("<I", b, i * 4)[0]
            x = wa ^ wb
            for bit in range(32):
                if x >> bit & 1:
                    n = i * 32 + bit
                    nm = names(n) if names else None
                    self.lines.append("  %s bit %d (0x%x)%s: set in %s, clear in %s" % (path, n, n, " " + nm if nm else "", self.na if wa >> bit & 1 else self.nb, self.nb if wa >> bit & 1 else self.na))

    def member(self, path, base, off, f, a, b):
        """one struct member: a and b are its bytes"""
        if a == b:
            return
        if self.ignored(path):
            return
        kind = f["kind"]
        if kind == "ptr" or f["ctype"].endswith("Func"):
            self.skipped["pointer members"] += 1
            return
        count, esize = f["count"], f["esize"]
        if f["name"] in BITSETS and f["elem"] == "u32":
            self.bitset(path, a, b, F.flag_name if f["name"] == "flags" else None)
            return
        if count > 1:
            if kind == "scalar" and (esize == 1 and count > 8):
                self.blob(path, base + off, a, b)
                return
            shown = 0
            ndiff = sum(1 for i in range(count) if a[i * esize:(i + 1) * esize] != b[i * esize:(i + 1) * esize])
            for i in range(count):
                ea, eb = a[i * esize:(i + 1) * esize], b[i * esize:(i + 1) * esize]
                if ea == eb:
                    continue
                if shown >= 16:
                    self.lines.append("  %s: ... %d more differing elements of %d" % (path, ndiff - shown, count))
                    break
                shown += 1
                self.element(path + "[%d]" % i, base, off + i * esize, f, ea, eb)
        else:
            self.element(path, base, off, f, a, b)

    def element(self, path, base, off, f, a, b):
        if self.ignored(path):
            return
        if f["kind"] == "record":
            self.record(path, base, off, F.rec(f["elem"]), a, b)
        else:
            self.leaf(path, base, off, f, a, b)

    def record(self, path, base, off, rec, a, b):
        covered = bytearray(len(a))
        for f in rec["fields"]:
            lo, hi = f["off"], f["off"] + f["size"]
            covered[lo:hi] = b"\1" * (hi - lo)
            self.member(path + "." + f["name"], base, off + f["off"], f, a[lo:hi], b[lo:hi])
        gaps = [i for i in range(len(a)) if not covered[i] and a[i] != b[i]]
        if gaps:
            self.lines.append("  %s: %d differing padding bytes (not a member), first at +%#x" % (path, len(gaps), gaps[0]))


def rng(r):
    """the RpRandom generator: RpRandomGlobals (state, jptr, kptr, end) at rwGlobals + *iGpffffba88, RNG_WORDS state words"""
    off = r.s32(F.sym("iGpffffba88"))
    base = F.sym("rwGlobals") + off
    rec = F.rec("RpRandomGlobals")
    if not (0 < base < 0x2000000 - rec["size"]):
        return {"ok": False, "base": hex(base)}
    vals = {f["name"]: r.u32(base + f["off"]) for f in rec["fields"]}
    n = F.const("RNG_WORDS")
    state = vals["state"]
    if not (0x100000 <= state < 0x2000000 - n * 4):
        return {"ok": False, "base": hex(base), "ptrs": {k: hex(v) for k, v in vals.items()}}
    return {"ok": True, "j": (vals["jptr"] - state) // 4, "k": (vals["kptr"] - state) // 4, "words": struct.unpack_from("<%dI" % n, r.d, state)}


def _generic(path):
    import re
    return re.sub(r"\[\d+\]", "[*]", path)


def expected_reason(line):
    """the reason when the difference line is an expected one (EXPECTED), else None. Lines look like `  gPcs[2].physicalState.fatigueCounter (0x...): ...` or `  gGlobalWork.flags bit 3125 (...) ...`"""
    t = line.strip().split(" (")[0].split(": ")[0]
    g = _generic(t)
    for k, why in EXPECTED.items():
        if g.startswith(_generic(k)):
            return why
    import re
    m = re.search(r"\(0x([0-9a-f]{8})(?:\+(0x[0-9a-f]+))?\)", line)
    if m:
        lo = int(m.group(1), 16)
        hi = lo + (int(m.group(2), 16) if m.group(2) else 1)
        for prefix, ranges, why in EXPECTED_ADDR:
            if t.startswith(prefix) and any(a <= lo and hi <= b for a, b in ranges):
                return why
    return None


def compare(ra, rb, na="A", nb="B", use_ignore=True):
    lines, results = [], {}
    sink = Differ(na, nb, use_ignore)

    def region(title, diffs):
        if not diffs:
            results[title] = "MATCH"
        elif all(expected_reason(d) for d in diffs):
            results[title] = "EXPECTED"
        else:
            results[title] = "DIFF"
        lines.append("[%s] %s" % (results[title], title))
        for d in diffs:
            why = expected_reason(d)
            lines.append(d + ("   [expected: %s]" % why if why else ""))

    def run(title, fn):
        sink.lines = []
        fn()
        region(title, sink.lines)

    for t, r in ((na, ra), (nb, rb)):
        s = p2s.summary(r)
        sc = "scene=f%03d_%03d" % s["scene"] if s["scene"] and s["scene"][0] != 65535 else "scene=(none/transition)"
        lines.append("%s: day=%d time=%d %s frame=%d" % (t, s["days"], s["time"], sc, s["frame"]))
    # gGlobalWork: one region per top-level member
    root = F.d["roots"]["gGlobalWork"]
    base = F.sym(root["symbol"])
    rec = F.rec(root["record"])
    for f in rec["fields"]:
        addr = base + f["off"]
        a, b = ra.bytes(addr, f["size"]), rb.bytes(addr, f["size"])
        run("gGlobalWork.%s @0x%08x+%#x" % (f["name"], addr, f["size"]), lambda f=f, a=a, b=b: sink.member("gGlobalWork." + f["name"], base, f["off"], f, a, b))
    # members behind a pointer
    for path, (et, count, label) in DEREFS.items():
        root_name, _, sub = path.partition(".")
        off, _ = F.locate(F.d["roots"][root_name]["record"], sub)
        pa, pb = ra.u32(base + off), rb.u32(base + off)
        size = count * struct.calcsize(scalar_fmt(et, 2))
        sink.lines = []
        if all(0x100000 <= p < 0x2000000 - size for p in (pa, pb)):
            a, b = ra.bytes(pa, size), rb.bytes(pb, size)
            for i in range(count):
                x, y = struct.unpack_from("<H", a, i * 2)[0], struct.unpack_from("<H", b, i * 2)[0]
                if x != y:
                    sink.lines.append("  %s[%d] (%s): %s=%d %s=%d" % (path, i, label(i), na, x, nb, y))
        else:
            sink.lines.append("  %s pointer not usable: %s=%#x %s=%#x" % (path, na, pa, nb, pb))
        region("%s (u%d[%d] behind 0x%08x)" % (path, 16, count, base + off), sink.lines)
    # gPcs
    root = F.d["roots"]["gPcs"]
    pbase, prec, pcount = F.sym(root["symbol"]), F.rec(root["record"]), root["count"]
    for i in range(pcount):
        addr = pbase + i * prec["size"]
        a, b = ra.bytes(addr, prec["size"]), rb.bytes(addr, prec["size"])
        run("gPcs[%d] @0x%08x" % (i, addr), lambda i=i, a=a, b=b, addr=addr: sink.record("gPcs[%d]" % i, addr, 0, prec, a, b))
    # the scene object (MtScene: fldMajorId/fldMinorId/flags/...)
    root = F.d["roots"]["gMtScene"]
    srec, sbase = F.rec(root["record"]), F.sym(root["symbol"])
    a, b = ra.bytes(sbase, srec["size"]), rb.bytes(sbase, srec["size"])
    run("gMtScene @0x%08x" % sbase, lambda: sink.record("gMtScene", sbase, 0, srec, a, b))
    # RNG
    xa, xb = rng(ra), rng(rb)
    d = []
    if not xa.get("ok") or not xb.get("ok"):
        d.append("  generator not located: %s=%s %s=%s" % (na, xa, nb, xb))
    else:
        if (xa["j"], xa["k"]) != (xb["j"], xb["k"]):
            d.append("  front/rear index: %s=(%d,%d) %s=(%d,%d)" % (na, xa["j"], xa["k"], nb, xb["j"], xb["k"]))
        nd = sum(1 for p, q in zip(xa["words"], xb["words"]) if p != q)
        if nd:
            d.append("  %d of %d state words differ (the draw history differs)" % (nd, len(xa["words"])))
    results_before = len(results)
    region("RpRandom generator state (RpRandomGlobals via rwGlobals + *iGpffffba88)", d)
    if d and results["RpRandom generator state (RpRandomGlobals via rwGlobals + *iGpffffba88)"] == "DIFF" and xa.get("ok") and xb.get("ok"):
        results["RpRandom generator state (RpRandomGlobals via rwGlobals + *iGpffffba88)"] = "EXPECTED"     # the streams are not aligned (retail draws once per frame, even idle)
        lines[-len(d) - 1] = "[EXPECTED] RpRandom generator state (RpRandomGlobals via rwGlobals + *iGpffffba88)"
    # the models the engine holds (sMdlListTails): per ModelType the ids, as a multiset (the order is the load order, which differs by timing)
    la, lb = p2s.model_lists(ra), p2s.model_lists(rb)
    d = []
    for t in sorted(set(la) | set(lb)):
        xa, xb = Counter(la.get(t, [])), Counter(lb.get(t, []))
        if xa != xb:
            d.append("  type %d models: only in %s %s; only in %s %s" % (t, na, sorted((xa - xb).elements()), nb, sorted((xb - xa).elements())))
    region("model lists (sMdlListTails: model ids per ModelType)", d)
    # tasks
    ca, cb = Counter(p2s.tasks(ra)), Counter(p2s.tasks(rb))
    d = ["  task '%s': %s=%d %s=%d" % (n, na, ca[n], nb, cb[n]) for n in sorted(set(ca) | set(cb)) if ca[n] != cb[n]]
    region("kwln task names (%d vs %d)" % (sum(ca.values()), sum(cb.values())), d)
    return lines, results, sink.skipped


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    names = ("A", "B")
    for a in sys.argv[1:]:
        if a.startswith("--names="):
            names = tuple(a.split("=", 1)[1].split(","))
    if "--list-ignore" in sys.argv:
        for k, v in list(IGNORE.items()) + list(IGNORE_NOTES.items()):
            print("%-42s %s" % (k, v))
        sys.exit(0)
    if len(args) != 2:
        print(__doc__)
        sys.exit(2)
    if F.unresolved:
        print("note: symbols not found in the decomp, fields.json used the recorded fallback address: %s (regenerate: gen_fields.py)" % ", ".join(F.unresolved), file=sys.stderr)
    ra, rb = p2s.Ram.load(args[0]), p2s.Ram.load(args[1])
    lines, results, skipped = compare(ra, rb, *names, use_ignore="--no-ignore" not in sys.argv)
    nd = sum(1 for v in results.values() if v == "DIFF")
    ne = sum(1 for v in results.values() if v == "EXPECTED")
    nm = len(results) - nd - ne
    if "--json" in sys.argv:
        print(json.dumps({"regions": results, "match": nm, "expected": ne, "diff": nd, "lines": lines}, indent=1))
    else:
        print("\n".join(lines))
        print("\n%d regions match, %d differ only in expected ways (RNG, standing time: EXPECTED), %d differ" % (nm, ne, nd))
    sys.exit(1 if nd else 0)
