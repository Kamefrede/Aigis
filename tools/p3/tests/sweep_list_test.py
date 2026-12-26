#!/usr/bin/env python3
"""Host test for tools/p3vita/sweep-list.py: its parsers and rules on made-up bytes. Needs no disc.

Run: python3 tools/p3/tests/sweep_list_test.py
"""
import importlib.util
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("sweep_list", ROOT / "tools" / "p3vita" / "sweep-list.py")
sl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sl)
FAILS = []


def check(got, want, what):
    if got != want:
        FAILS.append(what)
        print("FAIL: %s: got %r, want %r" % (what, got, want))


def pack(*files):
    out = b""
    for name, data in files:
        out += name.encode().ljust(252, b"\0") + struct.pack("<I", len(data)) + data + b"\0" * (-len(data) % 64)
    return out


def flow(procedures, code):
    """an FLW0 with the given procedure starts and (op, operand) instructions"""
    procs = b"".join(name.ljust(24, b"\0") + struct.pack("<II", at, 0) for name, at in procedures)
    body = b"".join(struct.pack("<i", c) if isinstance(c, int) else struct.pack("<Hh", *c) for c in code)
    at = 0x20 + 16 * 3
    sections = struct.pack("<IIiI", 0, 32, len(procedures), at) + struct.pack("<IIiI", 1, 32, 0, at + len(procs))
    sections += struct.pack("<IIiI", 2, 4, len(code), at + len(procs))
    head = struct.pack("<II", 0, at + len(procs) + len(body)) + b"FLW0" + b"\0" * 4 + struct.pack("<I", 3) + b"\0" * 12
    return head + sections + procs + body


def pm2(section_size, light):
    info = struct.pack("<4I2I4BhHB3x", 0, 90, 91, 0, 6, 4, 0, 0, 120, 0, light, 0, 0)[:section_size]
    return b"\0" * 0x10 + struct.pack("<I", 1) + b"\0" * 12 + struct.pack("<4i", 0, section_size, 1, 0x30) + info


def test_formats():
    entries = sl.pack_entries(pack(("a.bf", b"x" * 65), ("b.ENV", b"y")) + b"\0" * 300)
    check(entries, {"A.BF": b"x" * 65, "B.ENV": b"y"}, "pack entries, with one longer than a padding step")
    try:
        sl.pack_entries(pack(("a.bf", b"x" * 65))[:-100])
        check("no error", "ValueError", "a cut pack")
    except ValueError:
        pass
    check(sl.tbl_banks(struct.pack("<I", 14) + b"a" * 14 + b"\0" * 14 + struct.pack("<I", 2) + b"bb"), [b"a" * 14, b"bb"], "table banks")
    hit = lambda script, major, minor: b"\xff" * 16 + struct.pack("<HHHH", script, major, minor, 1) + b"\0" * 20
    check(sl.doors(hit(0xffff, 0, 0) + hit(0xffff, 34, 2) + hit(5, 2, 0)), [(34, 2)], "doors of a hit table")
    check(sl.scene(pm2(0x24, 204)), sl.Scene(90, 6, 4, 120, 204), "event scene info: the length is where the scene stops")
    check(sl.scene(pm2(0x10, 0)), None, "an older event file names no room")


def test_scripts():
    commands = [(0, 0)] * 200
    commands[118] = (0, 3)
    push = lambda n: (29, n)
    # arguments are pushed last first: event 140 = 100 + 40, variant from a variable, then a second procedure with a leftover on no stack
    code = [push(0), (30, 1), (0, 0), 100, push(40), (14, 0), (8, 118), push(1), (9, 0), push(5), push(2), (8, 118)]
    calls = sl.script_calls(b"junk" * 4 + flow([(b"init", 0), (b"debug_go", 9)], code), 0, commands)
    check(calls, [sl.Call(118, (140, None, 0), 0, False), sl.Call(118, (2, 5, None), 1, True)], "script calls")


def test_dates():
    directory = [(0, 0)] * 0x90
    dated = struct.pack("<3BxHBB3BB12x", 4, 9, 2, 172, 1, 0, 4, 9, 5, 0) + struct.pack("<3BxHBB3BB12x", 5, 1, 6, 7, 0, 0xff, 5, 2, 1, 0)
    lesson = struct.pack("<BB2xiHBB", 4, 18, 1, 0x325, 3, 0)
    base = 4 + 8 * 0x90
    directory[0x60], directory[0x7d], directory[0x77] = (base, 48), (base + 48, 12), (base + 60, 12)
    prompts = struct.pack("<hHBBhHBB", 255, 9, 9, 0, 3, 600, 20, 0)
    table = b"\1\0\0\0" + b"".join(struct.pack("<II", *d) for d in directory) + dated + lesson + prompts
    starts, procedures = sl.table_events(table)
    check(starts, [(172, 1, "4/9 t2", "dated event"), (0x325, 3, "4/18 t4", "class"), (600, 20, "", "link table 77")], "table events")
    check(dict(procedures), {7: ["5/1 t6"]}, "dated procedures")


def test_lights():
    for args, want in (((6, 2, 2, 0), 2), ((6, 2, 2, 1), 502), ((6, 2, 1, 2), 602), ((6, 2, 4, 3), 702), ((6, 2, 5, 1), 102), ((6, 2, 6, 0), 202),
                       ((6, 2, 7, 0), 202), ((6, 2, 0, 0), 402), ((6, 2, 8, 0), 302), ((6, 4, 2, 1), 4), ((6, 4, 5, 1), 104), ((6, 13, 2, 1), 113),
                       ((8, 1, 6, 1), 1), ((8, 1, 0, 1), 401), ((1, 1, 6, 0), 201), ((33, 1, 6, 0), 201), ((21, 0, 8, 0), 0), ((21, 50, 8, 0), 50),
                       ((52, 1, 8, 0), 1), ((4, 2, 1, 1), 202), ((221, 1, 6, 1), 1)):
        check(sl.alternate_minor(*args), want, "light number of %s" % (args,))
    room = {"F006_002.ENV": b"day", "F006_502.ENV": b"day", "F006_602.ENV": b"autumn", "F006_202.ENV": b"night"}
    check(sorted((n, t) for n, _, t in sl.area_lights(room, 6, 2)),
          [(2, "t1-4 3/1-4/26+4/27-9/22"), (202, "t6-7"), (402, "t0,t5,t8 and t1-4 12/4-2/28"), (602, "t1-4 9/23-12/3")], "lights with equal bytes join")
    check(sl.light_file({"F022_000.ENV": b"floor"}, 52, 1, 1), b"floor", "a boss floor takes the light of its block")


def test_encounters():
    slots = [(0, 0)] * 30
    slots[0], slots[1], slots[20], slots[25] = (7, 10), (8, 0), (9, 5), (10, 5)
    table = bytes((100, 0, 0, 0)) + b"".join(struct.pack("<HH", *s) for s in slots)
    check(sl.pickable(table), {7, 10}, "a slot without weight and a bucket without rate are never picked")
    chosen, least = sl.cover({"a": {1, 2}, "b": {2, 3}, "c": {3, 4}, "d": {2, 3}})
    check((sorted(chosen), least), (["a", "c"], 2), "cover")
    check(sl.cover({}), ([], 0), "cover of nothing")
    check(sl.spans([3, 1, 2, 7]), "1-3 7", "spans")


def test_skills():
    entry = struct.pack("<BBH", 0, 1, 5) + struct.pack("<BBH", 9, 4, 7) + struct.pack("<BBH", 12, 1, 6)
    check(sl.learned((b"\0" * 6 + entry).ljust(70, b"\0") * 2, 2, 70, 6), [(0, 5), (0, 6), (1, 5), (1, 6)], "learned skills, without the heart item")
    check(sl.learned((b"\0" * 4 + entry).ljust(622, b"\0"), 1, 622, 4), [(0, 5), (0, 6)], "party skills")
    items = b"".join(struct.pack("<I12x", n) + b"\0" * (n * size) for n, size in ((1, 0x28), (0, 16), (2, 32), (0, 32), (1, 36), (0, 28)))
    items += struct.pack("<I12x", 3) + b"".join(struct.pack("<4xII16x", *row) for row in ((0, 400), (3, 401), (1, 0)))
    check(sl.item_skills(items), [(4000, 400)], "items that act")
    act = lambda command, *args: sl.ai_action(sl.Call(command, args, 0, False))
    check([act(113, 0x2c), act(113, 0x8000), act(113, -1), act(113, 0x1113), act(113, None)],
          [(0x2c, None, []), (None, None, []), (None, None, []), (None, None, [0x113]), (None, None, [])], "AI action words")
    check([act(323, 0x160, 275, 276, 0), act(375, 0xd0, 3), act(385, 0x130), act(116, 9)],
          [(0x160, None, [275, 276]), (3, 0xd0, []), (0x130, None, []), (None, None, [9])], "AI commands")


def test_personas():
    flags = [8, 0x80] + [8] * 190 + [0x30, 0x30, 0x18, 0x30]
    check(sl.persona_owners(flags, [2, 3, 5, 0]), {1: 1, 0xc0: 2, 0xc1: 3}, "persona owners, without empty rows and rows of nobody")


def test_movies():
    header = b"\0\0\1\xb3" + bytes((0x28, 0x01, 0x70, 0x24)) + b"\0" * 8
    check(sl.film_format(b"pad" + header), sl.Film(640, 368, 30000 / 1001, 1, "4:2:0"), "an MPEG-1 film")
    check(sl.film_format(header + b"\0\0\1\xb5" + bytes((0x14, 0x84))), sl.Film(640, 368, 30000 / 1001, 2, "4:2:2"), "an MPEG-2 film")
    picture = lambda number: b"\0\0\1\0" + struct.pack(">H", number << 6) + b"slice"
    packet = lambda code, head, body: b"\0\0\1" + bytes((code,)) + struct.pack(">H", len(head + body)) + head + body
    stamp = lambda ticks: b"\xff\xff\x60\x2e" + struct.pack(">BHH", 0x21 | ticks >> 30 << 1, (ticks >> 15 & 0x7fff) << 1 | 1, (ticks & 0x7fff) << 1 | 1)
    film = b"\1cut" + b"\0\0\1\xba" + b"p" * 8 + packet(0xe0, stamp(90000), b"\0\0\1\xb8" + picture(2) + picture(0)) + packet(0xc0, b"", stamp(9) + picture(900))
    film += packet(0xe0, b"\xff\x0f", picture(1) + b"\0\0\1\xb8" + picture(0)) + packet(0xe0, stamp(270000), picture(1)) + b"\0\0\1\xb9"
    check([round(t, 3) for t in sl.picture_times(film, 10)], [1.0, 0.8, 0.9, 1.1, 3.0], "picture times: stamped, counted on, and none from the sound")
    record = lambda kind, value, size: struct.pack("<H", kind).ljust(0x14 if size == 60 else 8, b"\0") + struct.pack("<h", value).ljust(size - (0x14 if size == 60 else 8), b"\0")
    event = lambda size: b"\0" * 0x10 + struct.pack("<I12x", 1) + struct.pack("<4i", 4, size, 2, 0x30) + record(29, 7, size) + record(3, 9, size)
    check([[struct.unpack_from("<h", p)[0] for p in sl.event_records(event(size), 29)] for size in (60, 44)], [[7], [7]], "event records in both layouts")


def test_commands():
    def script(name, copies, *calls):
        out = sl.Script(name, [sl.Call(command, (), 0, debug) for command, debug in calls], ["start"], 0)
        out.copies = copies
        return out
    first, second = script("a", 3, (5, True), (5, True), (6, True)), script("b", 1, (5, False))
    uses = sl.command_uses([first, second])
    check(uses[5], [3, 7, 2, (second, second.calls[0]), False], "uses of a command, with an example outside debug procedures")
    check(uses[6], [1, 3, 1, (first, first.calls[2]), True], "uses of a command that only debug procedures call")
    entry = b"pick".ljust(24, b"\0") + struct.pack("<HHII", 1, 0, 0, 2) + b"ok"
    bmd = b"\0" * 0x18 + struct.pack("<II", 2, 0) + struct.pack("<4I", 1, 0x10, 0, 0x10) + entry
    data = b"\0" * 8 + b"FLW0" + b"\0" * 4 + struct.pack("<I12x", 1) + struct.pack("<IIiI", 3, 1, len(bmd), 0x30) + bmd
    check(sl.choice_texts(data, 0), 1, "choice texts, without the dialogue")
    check(sl.choice_texts(flow([(b"init", 0)], []), 0), 0, "a script without messages")


def test_pictures():
    tmx = lambda width, height, bits: b"\2\0\0\0\0\0\0\0TMX0" + b"\0" * 6 + struct.pack("<HHB", width, height, bits) + b"\0" * 9
    check(sl.tmx_format(tmx(256, 128, 0x14)), "TMX 256x128 16 colours", "a picture's format")
    shape = pack(("a.cin", b"shape"), ("a0.tmx", tmx(64, 64, 0x13)))
    check(sl.pack_shapes(shape), (0, 1, {"TMX 64x64 256 colours"}), "a cut-in")
    check(sl.pack_shapes(pack(("a.cpk", shape), ("b.cpk", shape), ("c.cin", b"shape")))[:2], (2, 1), "a pack of cut-ins")
    text = b"\xf5\x1f\x05\x01\x0d\x01\x02\x01\x01\x01Hi" + b"\xf4\x20\x0a\xff\x03\x01\x01\x01You" + b"\xf4\x43\x0a\x01\x03\x01\x01\x01" + b"\xf4\x20abcdef"
    check(sl.portraits(text), {(4, 12, 1), (9, 2, 0)}, "portraits that a text asks for")
    check(list(sl.portrait_files((4, 12, 1))), ["I_B_04C1"], "a portrait for the whole year")
    check(list(sl.portrait_files((9, 2, 0))), ["I_B_0920A", "I_B_0920B", "I_B_2920A", "I_B_2920B"], "a seasonal portrait with other files in the Answer")
    row = lambda kind, number: struct.pack("<4xHH104x", kind, number)
    check(sl.people(struct.pack("<4I8x", 0x12345678, 0x10001, 3, 0x70) + row(5, 79) + row(4, 0xffff) + row(5, 12)), {79, 12}, "people of a room")


def main():
    for test in (test_formats, test_scripts, test_dates, test_lights, test_encounters, test_skills, test_personas, test_movies, test_commands, test_pictures):
        test()
    print("sweep_list_test: " + ("FAILED (%d)" % len(FAILS) if FAILS else "ok"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
