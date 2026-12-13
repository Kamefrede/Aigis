#!/usr/bin/env python3
"""selftest.py: checks of the oracle tools that need no game data, no emulator and no Orpheus run (python tools/p3/oracle/selftest.py).

 * fields.json: loads, the paths the tools use resolve, the layouts the decomp asserts (sizeof DatGlobal 0x4898, DatPc 0x364, KwlnTask 0x68) hold
 * gen_fields.py --check against a decomp checkout (ORACLE_DECOMP, or <repo>/decomp) and clang: skipped when either is missing
 * runhook.superblock() is a well formed 8 KiB PS2 card superblock
 * ttycmp: normalisation, port stamps, the timing report on synthetic traces
 * pfdecode: the printf decoder on a synthetic trace
 * dayloop: the tape -> --script spec
 * state_diff: a synthetic pair of RAM images differing in named members
 * rngstate: the two generators (RpRandom, effMiscRand) against known values, advance / undo, the snapshot file round trip, `locate`, the call-trace parser
 * the port's `rngload` parser and loader (src/platform/pad/input_script.c): the block is compiled with clang against a fake 32 MiB guest, loads a snapshot written by rngstate.py and the words land where the generators read them (skipped without clang)
 * btl_state: a synthetic battle (one party member, one foe) decoded and diffed; the Battle / BtlUnit / DatUnit layouts the decoder reads
Exit 0 when all pass.
"""
import os, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
FAILS = []


def check(name, cond, detail=""):
    print(("ok   " if cond else "FAIL ") + name + (" " + str(detail) if detail and not cond else ""))
    if not cond:
        FAILS.append(name)


def test_fields():
    from oraclefields import Fields
    F = Fields()
    check("DatGlobal size", F.rec("DatGlobal")["size"] == 0x4898, F.rec("DatGlobal")["size"])
    check("DatPc size", F.rec("DatPc")["size"] == 0x364)
    check("KwlnTask size", F.rec("KwlnTask")["size"] == 0x68)
    check("MtScene size", F.rec("MtScene")["size"] == 0xb0)
    check("calendarWork at 0x59c", F.locate("DatGlobal", "calendarWork")[0] == 0x59c)
    check("calendarWork.daysSinceApr5 absolute", F.sym("gGlobalWork") + F.locate("DatGlobal", "calendarWork.daysSinceApr5")[0] == 0x0083679c)
    check("calendarWork.time absolute", F.sym("gGlobalWork") + F.locate("DatGlobal", "calendarWork.time")[0] == 0x0083679e)
    check("flags absolute", F.sym("gGlobalWork") + F.locate("DatGlobal", "flags")[0] == 0x0083a21c)
    check("auxData absolute", F.sym("gGlobalWork") + F.locate("DatGlobal", "auxData")[0] == 0x0083a4dc)
    check("KwlnTask.name/next", F.locate("KwlnTask", "name")[0] == 0 and F.locate("KwlnTask", "next")[0] == 0x40)
    check("a flag name", F.flag_name(3125) == "FLG_HERO_HANDS_IN_POCKET", F.flag_name(3125))
    check("no unresolved symbols", not F.unresolved, F.unresolved)
    try:
        F.locate("DatGlobal", "noSuchMember")
        check("a missing member raises", False)
    except KeyError:
        check("a missing member raises", True)


def test_gen_fields_check():
    import oracle_cfg
    try:
        decomp = oracle_cfg.get("decomp")
    except SystemExit:
        print("skip gen_fields --check (no decomp checkout)")
        return
    p = subprocess.run([sys.executable, os.path.join(HERE, "gen_fields.py"), "--check", "--decomp", decomp], capture_output=True, text=True)
    if "no clang" in (p.stdout + p.stderr):
        print("skip gen_fields --check (no clang)")
        return
    check("fields.json is current with the decomp", p.returncode == 0, p.stdout + p.stderr)


def test_superblock():
    import runhook
    b = runhook.superblock()
    check("superblock 8 KiB", len(b) == 8192)
    check("superblock magic", b.startswith(b"Sony PS2 Memory Card Format 1.2.0.0"))
    check("superblock geometry", struct.unpack_from("<HHHHIIIIII", b, 0x28) == (512, 2, 16, 0, 8192, 41, 8151, 0, 1023, 1022))


def test_ttycmp():
    import ttycmp
    check("norm numbers", ttycmp.norm("loaded 12 of 0x1f at id=ab") == "loaded N of N at id=N", ttycmp.norm("loaded 12 of 0x1f at id=ab"))
    retail = ["f%5d ra=0035b8c4 %r" % (f, t) for f, t in [(100, "procedure start <a>"), (110, "start <a>"), (300, "Scene data load..."), (420, "procedure start <b>"), (430, "end <b>")]]
    port = ["[f%d] %s" % (f, t) for f, t in [(50, "procedure start <a>"), (55, "start <a>"), (150, "Scene data load..."), (210, "procedure start <b>"), (215, "end <b>")]]
    with tempfile.TemporaryDirectory() as d:
        r, p = os.path.join(d, "r.txt"), os.path.join(d, "p.out")
        open(r, "w").write("\n".join(retail) + "\n")
        open(p, "w").write("p4diag: noise\n" + "\n".join(port) + "\n")
        res = ttycmp.compare(r, [p], {"--from": "procedure start <a>", "--to": "end <b>"}, {"--timing", "--structural"})
        name, blocks, out, info = res[0]
        check("ttycmp identical sequences", blocks == 0, out)
        check("ttycmp timing scale 2.0", abs(info["timing"]["scale_whole"] - 2.0) < 0.01, info)
        port2 = port[:3] + ["[f151] ## NO EVENT ##"] + port[3:]
        open(p, "w").write("\n".join(port2) + "\n")
        blocks = ttycmp.compare(r, [p], {"--from": "procedure start <a>", "--to": "end <b>"}, {"--timing"})[0][1]
        check("ttycmp finds an extra line", blocks == 1, blocks)


def test_pfdecode():
    import pfdecode

    class Ram:
        def __init__(self):
            self.fmt = {0x200000: b"procedure start <%s>\n\0", 0x200100: b"value %d at %x\n\0"}

        def cstr(self, a, n=0):
            return self.fmt[a].split(b"\0")[0].decode()

        def bytes(self, a, n):
            return b"\0" * n
    with tempfile.TemporaryDirectory() as d:
        t = os.path.join(d, "t.jsonl")
        mem = b"f006_002_init\0\0\0" + b"\0" * 33
        open(t, "w").write("f12 #1 draws=0 ra=0035b8c4 in 00200000 %08x 0 0 0 0 0 0\n  mem %08x: %s\n" % (0x300000, 0x300000, " ".join("%08x" % struct.unpack_from("<I", mem, i)[0] for i in range(0, 48, 4))))
        open(t, "a").write("f13 #2 draws=0 ra=0035b8c4 in 00200100 ffffffff 1f 0 0 0 0 0 0\n  mem 00000000: %s\n" % " ".join(["00000000"] * 12))
        out = pfdecode.decode(t, Ram())
        check("pfdecode %s", out[0].endswith("'procedure start <f006_002_init>'"), out[0])
        check("pfdecode %d %x", out[1].endswith("'value -1 at 1f'"), out[1])


def test_dayloop():
    import dayloop
    t = dayloop.Tape()
    t.press(30, "down", 20)
    t.spam("cross", 100, 90, 1000)
    check("dayloop script spec", t.script_arg() == "down@30:20,cross@100:6/90*10", t.script_arg())
    check("dayloop walk text", "wait:" in t.walk_text() and t.walk_text().rstrip().endswith("exit"))
    t.poke_pos(20, 0x1000, 1.0, 2.0, 3.0)
    check("dayloop pokes", t.hook_args()[:2] == ["--poke", "0x00001000=0x3f800000@20"], t.hook_args()[:2])


def test_state_diff():
    import p2s, state_diff
    from oraclefields import Fields
    F = Fields()
    a, b = bytearray(p2s.EE), bytearray(p2s.EE)
    g = F.sym("gGlobalWork")
    off = F.locate("DatGlobal", "heroUnit.hp")[0]
    struct.pack_into("<H", a, g + off, 100)
    struct.pack_into("<H", b, g + off, 90)
    fo = F.locate("DatGlobal", "flags")[0]
    struct.pack_into("<I", b, g + fo + 4 * 97, 1 << 21)     # bit 3125
    ra, rb = p2s.Ram(bytes(a)), p2s.Ram(bytes(b))
    lines, results, _ = state_diff.compare(ra, rb, "A", "B")
    text = "\n".join(lines)
    check("state_diff names heroUnit.hp", "gGlobalWork.heroUnit.hp" in text and "A=100" in text and "B=90" in text, text[:400])
    check("state_diff names the flag", "FLG_HERO_HANDS_IN_POCKET" in text, text[:400])
    same = state_diff.compare(ra, ra, "A", "B")[1]
    check("state_diff matches an identical pair (all-zero RAM has no RNG and no item-count pointer to follow: those regions differ by design)",
          all(v == "MATCH" for k, v in same.items() if not k.startswith(("RpRandom", "gGlobalWork.heroEquip.itemCounts"))), [k for k, v in same.items() if v != "MATCH"])


def test_rngstate():
    import rngstate
    s = {"rp": [(i * 0x9e3779b1) & 0xffffffff for i in range(31)], "rpj": 3, "rpk": 0, "eff": [0x12345678, 0x9abcdef0, 0x0fedcba9, 0x87654321], "prev": 5, "mt": [], "mti": 0, "frame": 1}
    t = rngstate.advance(s, rp=100, eff=100)
    back = rngstate.advance(t, rp=-100)
    check("rngstate RpRandom advance / undo round trip", back["rp"] == s["rp"] and (back["rpj"], back["rpk"]) == (3, 0))
    # the generator by hand: state[3] += state[0]; value = state[3] >> 1
    u = {k: (list(v) if isinstance(v, list) else v) for k, v in s.items()}
    v = rngstate.rp_draw(u)
    check("rngstate RpRandom first value", v == ((s["rp"][3] + s["rp"][0]) & 0xffffffff) >> 1 and u["rpj"] == 4 and u["rpk"] == 1, hex(v))
    e = {k: (list(v) if isinstance(v, list) else v) for k, v in s.items()}
    x0, x1, x2, x3 = s["eff"]
    want = (((x1 << 2) & 0xffffffff) | (x0 >> 30)) ^ (((x3 << 1) & 0xffffffff) | (x2 >> 31))
    check("rngstate effMiscRand first value and state shift", rngstate.eff_draw(e) == want and e["eff"] == [want, x0, x1, x2])
    # wrap: j reaches the end -> j = 0, k += 1 without a wrap test
    w = {"rp": list(range(31)), "rpj": 30, "rpk": 27, "eff": [0] * 4, "prev": 0, "mt": [], "mti": 0, "frame": 0}
    rngstate.rp_draw(w)
    check("rngstate RpRandom wrap rule", (w["rpj"], w["rpk"]) == (0, 28), (w["rpj"], w["rpk"]))
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, "s.rng")
        rngstate.write(t, path, "test")
        r = rngstate.load(path)
        check("rngstate snapshot file round trip", r["rp"] == t["rp"] and r["eff"] == t["eff"] and r["rpj"] == t["rpj"] and r["prev"] == t["prev"])
        # a trace file: two calls of a generator, in the format of p4hook --call-trace
        tp = os.path.join(d, "t.txt")
        sim = {k: (list(v) if isinstance(v, list) else v) for k, v in s.items()}
        vals = [rngstate.rp_draw(sim) for _ in range(3)]
        with open(tp, "w") as f:
            for i, val in enumerate(vals):
                f.write("f%d #%d draws=0 ra=0019933c in 00000000\n  mem 00000000: 00000000\nf%d #%d ret v0=%08x f0=00000000\n" % (10 + 2 * i, i + 1, 10 + 2 * i, i + 1, val))
        calls = rngstate.parse_trace(tp)
        check("rngstate call-trace parser", [c[4] for c in calls] == vals and [c[0] for c in calls] == [10, 12, 14], calls)
        check("rngstate locate", rngstate.locate(s, vals, "rp") == [0] and rngstate.locate(rngstate.advance(s, rp=1), vals, "rp") == [1])


def test_rngload_c():
    import shutil, rngstate, re
    clang = shutil.which("clang")
    if not clang:
        print("skip rngload C harness (no clang)")
        return
    src = open(os.path.join(HERE, "..", "..", "..", "src", "platform", "pad", "input_script.c"), encoding="utf-8").read()
    a = src.index("/* ---- rngload: a retail RNG snapshot")
    i = src.index("static void rngLoadFile(const char *path, unsigned flip)")
    code = src[a:src.index("\n}\n", i) + 3]
    harness = """
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
static uint8_t mem[0x02000000];
#define IS_TOP 0x01FFFFFCu
#define P4_G2H(a) (mem + (a))
static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, mem + a, 4); return v; }
static void die(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc(10, stderr); exit(1); }
uint32_t p4pc_flip_count(void) { return 7; }
""" + code + """
int main(int argc, char **argv) {
    uint32_t g = 0x00960070u + 0x100u, state = 0x01000000u, off = 0x100u, e = state + 31 * 4;
    memcpy(mem + 0x007ce778u, &off, 4); memcpy(mem + g, &state, 4); memcpy(mem + g + 12, &e, 4);
    rngLoadFile(argv[1], 1);
    printf("%u %u\\n", (rd32(g + 4) - state) / 4, (rd32(g + 8) - state) / 4);
    for (int i = 0; i < 31; i++) printf("%08x ", rd32(state + 4 * i));
    printf("\\n%08x %08x %08x %08x %x %u %08x %08x %u %u\\n", rd32(0x00957bf0u), rd32(0x00957bf4u), rd32(0x00957bf8u), rd32(0x00957bfcu), rd32(0x007ce510u), rd32(0x007cdbc4u), rd32(0x0095d410u), rd32(0x0095d410u + 623 * 4), 0, 0);
    return 0;
}
"""
    s = {"rp": [(i * 0x01000193 + 7) & 0xffffffff for i in range(31)], "rpj": 5, "rpk": 2, "eff": [1, 2, 3, 0xfffffffe], "prev": 0x2a, "mt": [(i * 3 + 1) & 0xffffffff for i in range(624)], "mti": 9, "frame": 1}
    with tempfile.TemporaryDirectory() as d:
        c, exe, snap = (os.path.join(d, n) for n in ("t.c", "t.exe", "s.rng"))
        open(c, "w").write(harness)
        rngstate.write(s, snap, "selftest")
        cc = subprocess.run([clang, "-O1", "-w", "-o", exe, c], capture_output=True, text=True)
        check("rngload C harness compiles", cc.returncode == 0, cc.stderr[-300:])
        if cc.returncode != 0:
            return
        out = subprocess.run([exe, snap], capture_output=True, text=True)
        lines = out.stdout.splitlines()
        check("rngload loads the snapshot: j / k, the 31 words, effMiscRand, prev, MT index and words",
              len(lines) >= 3 and lines[0].split() == ["5", "2"] and lines[1].split() == ["%08x" % w for w in s["rp"]] and lines[2].split()[:6] == ["00000001", "00000002", "00000003", "fffffffe", "2a", "9"]
              and lines[2].split()[6:8] == ["%08x" % s["mt"][0], "%08x" % s["mt"][623]], lines[:3])


def test_btl_state():
    import p2s, btl_state
    from oraclefields import Fields
    F = Fields()
    img = bytearray(p2s.EE)
    g, unit, dat, act = 0x01000000, 0x01100000, 0x01200000, 0x01300000
    struct.pack_into("<I", img, F.sym("gBtl"), g)
    ul = F.field("Battle", "unitLists")["off"]
    struct.pack_into("<II", img, g + ul + 8 * 1, unit, unit)    # genus 1: one foe
    struct.pack_into("<H", img, unit + F.field("BtlUnit", "charId")["off"], 17)
    struct.pack_into("<I", img, unit + F.field("BtlUnit", "datUnit")["off"], dat)
    struct.pack_into("<H", img, dat + F.field("DatUnit", "hp")["off"], 50)
    struct.pack_into("<H", img, dat + F.field("DatUnit", "sp")["off"], 21)
    struct.pack_into("<II", img, g + F.field("Battle", "actionList")["off"], act, act)
    struct.pack_into("<H", img, act + F.field("BtlAction", "currState")["off"], 5)
    struct.pack_into("<I", img, act + F.field("BtlAction", "unit")["off"], unit)
    a = p2s.Ram(bytes(img))
    us = btl_state.units(a)
    check("btl_state decodes a foe", len(us) == 1 and us[0]["charId"] == 17 and us[0]["hp"] == 50 and us[0]["sp"] == 21, us)
    check("btl_state decodes the action list", btl_state.actions(a) == [(5, 17, 0)], btl_state.actions(a))
    struct.pack_into("<H", img, dat + F.field("DatUnit", "hp")["off"], 44)
    ls = btl_state.diff(a, p2s.Ram(bytes(img)), "retail", "port")
    check("btl_state diff names the HP", len(ls) == 1 and "hp" in ls[0] and "retail 50" in ls[0] and "port 44" in ls[0], ls)
    check("btl_state layouts (decomp asserts: BtlUnit.charId 0xa4, datUnit 0xa2c, next 0xa34; DatUnit hp 8, bad 0xc)",
          (F.field("BtlUnit", "charId")["off"], F.field("BtlUnit", "datUnit")["off"], F.field("BtlUnit", "next")["off"], F.field("DatUnit", "hp")["off"], F.field("DatUnit", "bad")["off"]) == (0xa4, 0xa2c, 0xa34, 8, 0xc))


def test_state_diff_expected():
    """gate 612: DatPc.unused1d0 became part of altEquipments[20]; the hero-name expectation is an exact address range of gPcs[0], not a generalised `gPcs[*].altEquipments`"""
    import state_diff
    from oraclefields import Fields
    F = Fields()
    gp = F.sym("gPcs")
    alt = F.field("DatPc", "altEquipments")
    check("DatPc.altEquipments is 20 elements at 0x180", alt["count"] == 20 and alt["off"] == 0x180, alt)
    check("the old unused1d0 is gone", all(f["name"] != "unused1d0" for f in F.rec("DatPc")["fields"]))
    lo, hi = gp + alt["off"], gp + alt["off"] + alt["size"]
    check("the three name ranges lie inside gPcs[0].altEquipments", all(lo <= a and b <= hi for a, b in state_diff.EXPECTED_ADDR[0][1]), (hex(lo), hex(hi)))
    name_leaf = "  gPcs[0].altEquipments[11].accuracy (0x00833bb0): retail=1 port=2"
    check("the hero name's first byte is expected", state_diff.expected_reason(name_leaf) is not None)
    check("the byte after firstName is not", state_diff.expected_reason("  gPcs[0].altEquipments[11].defense (0x00833bc2): retail=1 port=2") is None)
    check("a pcId 0 equipment outside the name bytes is a DIFF", state_diff.expected_reason("  gPcs[0].altEquipments[4].id (0x00833b18): retail=1 port=2") is None)
    check("a real pcId 2 equipment mismatch at the same offset is a DIFF", state_diff.expected_reason("  gPcs[2].altEquipments[11].accuracy (0x%08x): retail=1 port=2" % (gp + 2 * 0x364 + alt["off"] + 11 * 20 + 12)) is None)
    check("a pcId 2 equipment mismatch is a DIFF at the pcId 0 name address too", state_diff.expected_reason("  gPcs[2].altEquipments[11].accuracy (0x00833bb0): retail=1 port=2") is None)
    check("a blob inside the second name range is expected", state_diff.expected_reason("  gPcs[0].altEquipments[16].x (0x00833bd0+0x12): 3 bytes differ, first at +0x0: retail=00 port=01") is not None)
    check("a blob running past the range is not", state_diff.expected_reason("  gPcs[0].altEquipments[16].x (0x00833bd0+0x14): 3 bytes differ, first at +0x0: retail=00 port=01") is None)


if __name__ == "__main__":
    for t in (test_fields, test_gen_fields_check, test_superblock, test_ttycmp, test_pfdecode, test_dayloop, test_state_diff, test_state_diff_expected, test_rngstate, test_rngload_c, test_btl_state):
        t()
    print("%d failed" % len(FAILS))
    sys.exit(1 if FAILS else 0)
