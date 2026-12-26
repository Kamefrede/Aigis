#!/usr/bin/env python3
"""List what a comparison of the port with the PS2 original has to cover, read from the retail Persona 3 FES (USA) disc.

    P3VITA_ISO=GAME.iso python3 tools/p3vita/sweep-list.py [--kind event|area|encounter]... > units.tsv

One unit a line, tab separated, after a header line. Totals go to stderr. The list is game data: keep it out of git.

    kind     event, area or encounter (all without --kind)
    id       unique within the kind
    reach    event: number,variant. area: major,minor,alternate minor id. encounter: number
    differs  what tells the unit from its neighbours: dates month/day, times of day tN, the light file
    group    units with one group key share files or code: a sweep takes one of each group first
    note     who starts it, what it holds, `unreferenced: reason` when nothing on the disc or in the known code does

Times: t0 before dawn, t1 early morning, t2 morning, t3 lunch, t4 afternoon, t5 after school, t6 evening, t7 late night, t8 Dark Hour.

event      Every EVENT/*.PM2. Its starters are script commands, the dated tables of EVENT/COMUPACK.PAK and EVENT/AEGIS_SEQ.BIN, and CODE_EVENTS.
area       Every room a script, a door, a dungeon floor or the code enters, once per light file whose bytes differ. Which times and dates a story really
           lets the player in is not resolved. People and models that a script or a flag swaps are not lights: the note counts their variants.
encounter  Every number a script, a floor or a room can start, in the Journey (j) and the Answer (a). `cover=ARENA` marks a small set that
           shows every enemy model and every arena. Enemies that join during a fight are in no table and not listed.
"""
import argparse
import collections
import hashlib
import os
import struct
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parents[1] / "p3" / "tests"), str(Path(__file__).resolve().parents[1] / "p3")]
import disc  # noqa: E402
import flw_dis  # noqa: E402

COLUMNS = ("kind", "id", "reach", "differs", "group", "note")

CMD_FIELD, CMD_FIELD_CLEAR, CMD_EVENT, CMD_EVENT_LINK, CMD_BATTLE = 33, 467, 118, 401, 148
WANTED = (CMD_FIELD, CMD_FIELD_CLEAR, CMD_EVENT, CMD_EVENT_LINK, CMD_BATTLE)

# comuTimerSequence.c, comuFunction.c, datCalendar.c: events started with numbers written in the code
CODE_EVENTS = {(0x8c, 4): "", (0x8d, 1): "4/21", (0x6f, 2): "4/27", (0x320, 1): "", (0x321, 1): "", (0x322, 1): "", (0x323, 1): "",
               (0x328, 1): "", (0x329, 1): "", (0x32a, 1): "", (0x32b, 1): "", (0x32c, 2): "", (0x334, 1): "", (0x335, 1): "", (0x35d, 1): ""}
CODE_AREAS = {(6, 3): "comuTimerSequence.c", (7, 1): "comuTimerSequence.c", (7, 2): "comuTimerSequence.c", (1, 1): "the town map"}
SHOP_AREAS = ((8, 4), (8, 5), (8, 6), (8, 7))     # fclShop.c: a menu loads them, so the light is that of the plain number

ANSWER_MAJORS = {4, 5, 39, *range(41, 49), *range(71, 79)}
SCRIPT_ARENA = (221, 1)     # battle.c btlScrCmd_CALL_BATTLE, for a row without an arena
ARENA_BASE = 200            # k_event.c: a row without an arena fights in the floor's major + 200, minor 1
REAPER = 0x1fa              # encountIds.h
THEBEL_BOSS_SPAWNS = range(0x1d2, 0x1d6)    # k_unit.c K_FldUnit_SpawnEnemies: 0x1d2 + n in 51,1; the rows of one enemy kind

SEASONS = ("3/1-4/26", "4/27-9/22", "9/23-12/3", "12/4-2/28")
DAYTIME = (1, 2, 3, 4)


DEBUG = " (debug)"          # after a caller whose procedure is named debug or test


# ---- file formats

def pack_entries(data):
    """{upper-case name: bytes} of a PAC, FPC or PAK: a 256-byte header (name 252, u32 size), then the data padded to 64 bytes."""
    out, o = {}, 0
    while o + 256 <= len(data):
        name = flw_dis.cstr(data[o:o + 252])
        if not name:
            break
        size = struct.unpack_from("<I", data, o + 252)[0]
        if o + 256 + size > len(data):
            raise ValueError("%s runs past the end of its pack" % name)
        out[name.upper()] = data[o + 256:o + 256 + size]
        o += 256 + (size + 63) // 64 * 64
    return out


def tbl_banks(data):
    """The banks of a TBL: u32 size, payload, the next bank at the next multiple of 16."""
    banks, o = [], 0
    while o + 4 <= len(data):
        size = struct.unpack_from("<I", data, o)[0]
        banks.append(data[o + 4:o + 4 + size])
        o = (o + 4 + size + 15) // 16 * 16
    return banks


def rows(data, fmt):
    return list(struct.iter_unpack(fmt, data[:len(data) // struct.calcsize(fmt) * struct.calcsize(fmt)]))


SCENE_INFO_SIZE = 0x24
Scene = collections.namedtuple("Scene", "frames major minor variant light")


def scene(data):
    """A PM2's EvtSceneInfo (section 0). None for the older layout, which names no room."""
    count = struct.unpack_from("<I", data, 0x10)[0]
    sections = {code: (size, n, off) for code, size, n, off in struct.iter_unpack("<4i", data[0x20:0x20 + 16 * count])}
    info_size, _, info = sections[0]
    if info_size < SCENE_INFO_SIZE:
        return None
    frames, _, major, minor = struct.unpack_from("<4I", data, info + 8)
    return Scene(frames, major, minor, data[info + 0x1a], struct.unpack_from("<h", data, info + 0x1c)[0])


# ---- scripts

Call = collections.namedtuple("Call", "command args procedure debug")


def script_calls(data, index, commands, wanted=WANTED):
    """The calls of the index-th FLW0 of data to the wanted commands, constant arguments as numbers, computed ones as None."""
    sections = flw_dis.load(data, index)
    procs, po = sections[0]
    starts = {struct.unpack_from("<I", data, po + 32 * j + 24)[0]: j for j in range(procs)}
    debug = {j for j in range(procs) if flw_dis.cstr(data[po + 32 * j:po + 32 * j + 24]).lower().startswith(("debug", "test"))}
    count, o = sections[2]
    calls, stack, pc, proc = [], [], 0, 0

    def pop():
        return stack.pop() if stack else None

    while pc < count:
        if pc in starts:
            proc, stack = starts[pc], []
        op, short = struct.unpack_from("<Hh", data, o + 4 * pc)
        name = flw_dis.OPN[op]
        if name == "PUSHI":
            stack.append(struct.unpack_from("<i", data, o + 4 * pc + 4)[0])
            pc += 1
        elif name == "PUSHF":
            stack.append(None)
            pc += 1
        elif name == "PUSHS":
            stack.append(short)
        elif name in ("PUSHIX", "PUSHIF", "PUSHREG", "PUSHLIX", "PUSHLFX", "PUSHSTR"):
            stack.append(None)
        elif name in ("POPIX", "POPFX", "POPLIX", "POPLFX", "IF"):
            pop()
        elif op in flw_dis.BIN:
            right, left = pop(), pop()
            known = left is not None and right is not None
            stack.append({"ADD": left + right, "SUB": left - right, "MUL": left * right}.get(name) if known else None)
        elif name == "MINUS":
            value = pop()
            stack.append(None if value is None else -value)
        elif name == "NOT":
            pop()
            stack.append(None)
        elif name == "COMM":
            args = tuple(pop() for _ in range(commands[short][1]))
            if short in wanted:
                calls.append(Call(short, args, proc, proc in debug))
        pc += 1
    return calls


class Script:
    def __init__(self, name, calls):
        self.name = name
        self.calls = calls
        self.answer = False
        self.journey = False


def read_scripts(game):
    """Every script of the disc that can start something, each different one once: a room's pack repeats the script of its major."""
    found = {}
    total = collections.Counter()

    def add(name, data, answer):
        at = index = 0
        while (at := data.find(b"FLW0", at)) >= 0:
            total[name.split(":")[0]] += 1
            size = struct.unpack_from("<I", data, at - 4)[0]
            key = hashlib.sha1(data[at - 8:at - 8 + size]).digest()
            if key not in found:
                found[key] = Script(name.split(":")[1] + ("#%d" % index if index else ""), script_calls(data, index, game.commands))
            found[key].answer |= answer is not False
            found[key].journey |= answer is not True
            at += 4
            index += 1

    for path, entries in game.packs():
        major = int(path[1:4])
        for name, data in entries.items():
            if name.endswith(".BF"):
                add("FIELD/PACK %s:%s" % (path[-3:], name), data, major in ANSWER_MAJORS)
    for path in game.data_files:
        if path.endswith(".BF"):
            answer = True if path.endswith("_AEGIS.BF") else False if path[:-3] + "_AEGIS.BF" in game.data_files else None
            add(":".join(path.rsplit("/", 1)), game.data.read(path), answer)
    add("COMUPACK:SITEIBIEVENT.BF", game.comu["SITEIBIEVENT.BF"], None)
    add("AICALC:AICALC.TBL", game.btl.read("BATTLE/AICALC.TBL"), False)
    add("AICALC:AICALC_F.TBL", game.btl.read("BATTLE/AICALC_F.TBL"), True)
    print("scripts: %d read, %d different (%s)" % (sum(total.values()), len(found), ", ".join("%s %d" % k for k in sorted(total.items()))), file=sys.stderr)
    return list(found.values())


class Game:
    def __init__(self, path):
        image = disc.Disc(path)
        image.check()
        self.data, self.btl = disc.cvm(image, "DATA"), disc.cvm(image, "BTL")
        self.data_files, self.btl_files = {}, {}
        disc._walk(self.data, *self.data.root, "", self.data_files)
        disc._walk(self.btl, *self.btl.root, "", self.btl_files)
        self.commands = flw_dis.cmd_table(image.iso.read(disc.ELF))
        self.comu = pack_entries(self.data.read("EVENT/COMUPACK.PAK"))
        self.rooms = collections.defaultdict(dict)      # (major, minor): {light, people or door file: bytes}
        self.events = {}
        self.floors = {book: [f[:2] for f in rows(self.data.read("FIELD/TABLE/%s.BIN" % name), "<HH12x")]
                       for book, name in (("j", "DUNGEONAT"), ("a", "DUNGEONFES"))}
        self.answer_dates = [(procedure, "Answer %d/%d t%d" % (month, day, time)) for procedure, _, mode, month, day, time
                             in rows(self.data.read("EVENT/AEGIS_SEQ.BIN"), "<H5B33x") if mode == 0xff]
        self.scripts = read_scripts(self)

    def packs(self):
        """(file name, entries) of FIELD/PACK. A room's lights come from its PAC, or from its FPC when the PAC has none of that name."""
        for path in sorted((p for p in self.data_files if p.startswith("FIELD/PACK/F")), key=lambda p: (p[-3:] != "PAC", p)):
            entries = pack_entries(self.data.read(path))
            name = path.rsplit("/", 1)[1]
            room = self.rooms[int(name[1:4]), int(name[5:8])]
            for entry, data in entries.items():
                if entry.endswith((".ENV", ".FBN")) or entry == "H%s.BIN" % name[1:8]:
                    room.setdefault(entry, data)
            yield name, entries

    def event_files(self):
        """{(event, variant): PM2 bytes}"""
        if not self.events:
            for path in sorted(p for p in self.data_files if p.startswith("EVENT/E") and p.endswith(".PM2")):
                number, variant = path.rsplit("/", 1)[1][1:-4].split("_")
                self.events[int(number), int(variant)] = self.data.read(path)
        return self.events

    def books(self, script, call):
        """In which of the two stories a call runs: a dated script by its procedure, a room's script by the room."""
        if script.name == "SITEIBIEVENT.BF":
            return "a" if call.procedure in dict(self.answer_dates) else "j"
        return "j" * script.journey + "a" * script.answer

    def calls(self, *commands):
        """(script, call, the caller as text)"""
        for script in self.scripts:
            for call in script.calls:
                if call.command in commands:
                    yield script, call, "%s:%d%s" % (script.name, call.procedure, DEBUG if call.debug else "")


def shorten(names, most=4):
    names = sorted(set(names))
    return ", ".join(names[:most]) + (" +%d more" % (len(names) - most) if len(names) > most else "")


def callers(names):
    return ("only debug scripts start it: " if all(n.endswith(DEBUG) for n in names) else "from ") + shorten(names)


def spans(numbers):
    """1,2,3,7 -> 1-3 7"""
    out = []
    for n in sorted(set(numbers)):
        if out and out[-1][1] == n - 1:
            out[-1][1] = n
        else:
            out.append([n, n])
    return " ".join("%d" % a if a == b else "%d-%d" % (a, b) for a, b in out)


# ---- events

def table_events(table):
    """What comuTable.bin starts: a list of (event, variant, date text, source) and {procedure of SiteibiEvent.bf: [date text]}."""
    directory = rows(table[4:4 + 8 * 0x90], "<II")

    def part(n):
        offset, size = directory[n]
        return table[offset:offset + size] if offset else b""

    starts, procedures = [], collections.defaultdict(list)
    for m, d, t, number, variant, sub in rows(part(0x60), "<3BxHBB16x"):
        date = "%d/%d t%d" % (m, d, t)
        if sub == 0xff:
            procedures[number].append(date)
        else:
            starts.append((number, variant, date, "dated event"))
    for m, d, afternoon, number, variant, _ in rows(part(0x7d), "<BB2xiHBB"):
        starts.append((number, variant, "%d/%d t%d" % (m, d, 4 if afternoon else 2), "class"))
    for m, d, number, variant in rows(part(0x70), "<BBHB5x"):
        starts.append((number, variant, "%d/%d" % (m, d), "date message"))

    def prompts(data, source):
        for place, number, variant, _ in rows(data, "<hHBB"):
            if place != 255 and number:
                starts.append((number, variant, "", source))

    for link in range(0x1e):
        rank = part(link)
        for r in range(8, min(0x4f4, len(rank)), 14):
            prompts(rank[r:r + 12], "link %d hangout" % link)
        prompts(rank[0x4f4:0x4fa], "link %d closing" % link)
        prompts(part(0x20 + link)[8:8 + 36 * 6], "link %d rank" % link)
    for row in rows(part(0x72), "<24s"):
        prompts(row[0][2:14], "invitation")
    for n in (0x77, 0x78, 0x79, 0x7a):
        prompts(part(n), "link table %02x" % n)
    for row in rows(part(0x7b), "<26s"):
        prompts(row[0][2:8], "link record")
    return starts, procedures


def list_events(game):
    dates, sources, whole = collections.defaultdict(list), collections.defaultdict(list), {}
    starts, procedures = table_events(game.comu["COMUTABLE.BIN"])
    for procedure, date in game.answer_dates:
        procedures[procedure].append(date)
    for number, variant, date, source in starts:
        sources[number, variant].append(source)
        if date:
            dates[number, variant].append(date)
    for script, call, source in game.calls(CMD_EVENT, CMD_EVENT_LINK):
        number, variant = call.args[:2]
        if number is None:
            print("event: %s starts a computed event number" % source, file=sys.stderr)
        elif variant is None:
            whole[number] = source
        else:
            sources[number, variant].append(source)
            if script.name == "SITEIBIEVENT.BF":
                dates[number, variant] += procedures.get(call.procedure, [])
    for key, date in CODE_EVENTS.items():
        sources[key].append("game code")
        if date:
            dates[key].append(date)

    files = game.event_files()
    numbers = {number for number, _ in sources}
    for key, data in files.items():
        s = scene(data)
        found = sources.get(key, [])
        if found:
            note = callers(found)
        elif key[0] in whole:
            note = "from %s, variant computed" % whole[key[0]]
        elif key[0] in numbers:
            note = "unreferenced: only other variants of this event are started"
        else:
            note = "unreferenced: no script, table or known code starts this event number"
        if s is None:
            yield "event", "E%03d_%03d" % key, "%d,%d" % key, "older file layout", "older layout", "names no room; " + note
            continue
        light = "light=%03d" % s.light if s.light else "light by date and time"
        area = "%d,%d,%d" % (s.major, s.minor, s.variant)
        if (s.major, s.minor) not in game.rooms:
            note += "; its room has no pack"
        when = shorten(dates[key]) if key in dates else "date not fixed"
        yield ("event", "E%03d_%03d" % key, "%d,%d" % key, "%s; %s" % (when, light), "%s/%s" % (area, s.light or "date"),
               "area %s; %d frames; %s" % (area, s.frames, note))
    missing = [k for k in sources if k not in files]
    print("event: %d started events have no file: %s" % (len(missing), shorten("%d,%d" % k for k in missing)), file=sys.stderr)


# ---- areas

FLOOR_PIECES = (*range(1, 9), 18)    # k_fldrc.c K_Fldrc_QueueFieldResources
LIGHT_KEPT_BY_DAY = {(6, 4), (6, 5), (6, 7), (6, 8), (6, 21), (6, 22), (7, 1), (7, 3), (7, 4), (7, 5), (7, 6), (7, 7), (7, 14), (7, 15), (9, 3), (9, 4),
                     (9, 5), (9, 6), (10, 2), (14, 2), (15, 1), (16, 4), (16, 5)}
LIGHT_KEPT_AFTER_SCHOOL = {(7, 14), (7, 15), (9, 3), (9, 4), (9, 5), (9, 6)}
LIGHT_KEPT = {(15, 6), (6, 22), (7, 10), (7, 11), (7, 12), (7, 13), (8, 3), (9, 5), (16, 4), (16, 5)}


def alternate_minor(major, minor, time, season):
    """k_fldrc.c K_Fldrc_GetAltMinorId: the number of the light file, for a time of day and an index of SEASONS.
    The Answer's dorm (major 4) also takes +300 by a story flag: list_areas adds that one."""
    if (major, minor) == (15, 6):
        return minor
    if major == 1:
        return 201 if time == 6 else 1
    if (20 <= major <= 28 or 40 <= major <= 48) and minor >= 50:
        return minor
    if (major, minor) == (33, 1) and time == 6:
        return 201
    if (21 <= major <= 28 or 41 <= major <= 48) and minor == 0 or 51 <= major <= 58 or 71 <= major <= 78 or 30 <= major <= 38 or major >= 200:
        return minor
    if major == 4:
        return minor + 200
    if major in (5, 8, 39) and (major != 8 or time not in (0, 8)) or (major, minor) in LIGHT_KEPT:
        return minor
    if time in DAYTIME:
        if season == 0 or (major, minor) in LIGHT_KEPT_BY_DAY:
            return minor
        return minor + (100 if (major, minor) == (6, 13) and season == 1 else 400 + 100 * season)
    if time == 5 and (major, minor) in LIGHT_KEPT_AFTER_SCHOOL:
        return minor
    return minor + {0: 400, 5: 100, 6: 200, 7: 200, 8: 300}[time]


def light_file(room, major, minor, alternate):
    """The .ENV of a room, or None when the pack has none and the default light stays."""
    if 51 <= major <= 58:
        return room.get("F%03d_000.ENV" % (major - 30))
    return room.get("F%03d_%03d.ENV" % (major, alternate))


def doors(hits):
    """The rooms that a room's hit table (44-byte rows) leads to without a script."""
    return [(major, minor) for script, major, minor in rows(hits, "<16xHHH22x") if script == 0xffff and major]


def when_text(moments):
    """{(time, season)} as text; a time whose seasons are all there is named without dates."""
    by_seasons = collections.defaultdict(list)
    for time in range(9):
        seasons = tuple(s for s in range(4) if (time, s) in moments)
        if seasons:
            by_seasons[seasons].append(time)
    return " and ".join("t" + spans(times).replace(" ", ",t") + ("" if len(seasons) == 4 else " " + "+".join(SEASONS[s] for s in seasons))
                        for seasons, times in by_seasons.items())


def area_lights(room, major, minor):
    """[(alternate minor id, light bytes or None, text)]: one per light of the room whose bytes differ."""
    lights = {}
    for time in range(9):
        for season in range(4):
            alternate = alternate_minor(major, minor, time, season)
            data = light_file(room, major, minor, alternate)
            lights.setdefault(data, (alternate, set()))[1].add((time, season))
    out = [(alternate, data, when_text(moments) if len(lights) > 1 else "always") for data, (alternate, moments) in lights.items()]
    if major == 4:
        data = light_file(room, major, minor, minor + 300)
        if data not in lights:
            out.append((minor + 300, data, "after the story flag"))
    return out


def list_areas(game):
    entered = collections.defaultdict(list)
    fixed = collections.defaultdict(set)
    for script, call, source in game.calls(CMD_FIELD, CMD_FIELD_CLEAR):
        major, minor, _, alternate = call.args
        if major is None or minor is None:
            print("area: %s enters a computed room" % script.name, file=sys.stderr)
            continue
        entered[major, minor].append(source)
        if alternate:
            fixed[major, minor].add(alternate)
    for book, floors in game.floors.items():
        numbers = collections.defaultdict(list)
        for floor, room in enumerate(floors):
            if room[0]:
                numbers[room].append(floor)
        for room, where in numbers.items():
            entered[room].append("%s floor %s" % ({"j": "Journey", "a": "Answer"}[book], spans(where)))
    for room, source in CODE_AREAS.items():
        entered[room].append(source)

    stages = {(s.major, s.minor) for s in map(scene, game.event_files().values()) if s}
    waiting, seen = list(set(entered) | stages), set()
    while waiting:
        here = waiting.pop()
        if here not in seen:
            seen.add(here)
            for there in doors(game.rooms.get(here, {}).get("H%03d_%03d.BIN" % here, b"")):
                entered[there].append("door of %d,%d" % here)
                waiting.append(there)

    menus = set(SHOP_AREAS) - set(entered)
    for room in SHOP_AREAS:
        entered[room].append("the shop menu")

    for (major, minor), sources in sorted(entered.items()):
        room = game.rooms.get((major, minor))
        name = "F%03d_%03d" % (major, minor)
        if room is None:
            yield "area", name, "%d,%d,%d" % (major, minor, minor), "no files", name, "unreferenced: entered by %s, but its pack is not on the disc" % shorten(sources)
            continue
        people = sum(n.endswith(".FBN") for n in room)
        lights = [(minor, light_file(room, major, minor, minor), "always")] if (major, minor) in menus else area_lights(room, major, minor)
        for alternate in sorted(fixed[major, minor]):
            data = light_file(room, major, minor, alternate)
            if data not in [d for _, d, _ in lights]:
                lights.append((alternate, data, "a script asks for it"))
        for alternate, data, when in lights:
            light = "light=%03d" % alternate if data is not None else "default light, no file"
            yield ("area", "%s_%03d" % (name, alternate), "%d,%d,%d" % (major, minor, alternate), "%s; %s" % (when, light), name,
                   "%d people files; %s" % (people, callers(sources)))
    closed = {room for room in game.rooms if room not in entered and room[0] < ARENA_BASE}
    print("area: %d rooms serve only as stages of events, see the events" % len(closed & stages), file=sys.stderr)
    for major, minor in sorted(closed - stages):
        name = "F%03d_%03d" % (major, minor)
        if (major, 0) in entered and minor in FLOOR_PIECES:
            yield ("area", name, "%d,0,0" % major, "piece %d" % minor, "F%03d_000" % major, "a room the generated floors of %d are built from" % major)
            continue
        yield "area", name, "%d,%d,%d" % (major, minor, minor), "-", name, "unreferenced: no script, door, floor, event or known code leads here"


# ---- encounters

def pickable(table):
    """The numbers one floor group can start (k_fldCamera.c K_Encount_PickEnemyEncounter). Rare-shadow floors force the last bucket."""
    rates, slots = table[:3], rows(table[4:], "<HH")
    out = set()
    for rate, bucket in ((rates[0], slots[:20]), (rates[1], slots[20:25]), (1, slots[25:30])):
        if rate:
            out |= {number for number, weight in bucket if number and weight}
    return out


def cover(shows):
    """{unit: set of things it shows} -> (few units that together show everything, a number no set can go below)."""
    left, chosen = set().union(*shows.values()) if shows else set(), []
    holders = collections.defaultdict(set)
    for unit, things in shows.items():
        for thing in things:
            holders[thing].add(unit)
    used, floor = set(), 0
    for thing in sorted(left, key=lambda t: (len(holders[t]), str(t))):
        if not holders[thing] & used:
            used |= holders[thing]
            floor += 1
    while left:
        best = max(sorted(shows), key=lambda u: len(shows[u] & left))
        chosen.append(best)
        left -= shows[best]
    for unit in list(chosen):
        rest = [u for u in chosen if u != unit]
        if rest and shows[unit] <= set().union(*(shows[u] for u in rest)):
            chosen = rest
    return chosen, floor


def list_encounters(game):
    fights, shows, tables = {}, {}, {}
    for book, name in (("j", "ENCOUNT"), ("a", "ENCOUNT_F")):
        banks = tbl_banks(game.btl.read("BATTLE/%s.TBL" % name))
        table = tables[book] = [(row[:5], row[5:]) for row in rows(banks[0], "<8x5HHH6x")]
        groups = [pickable(banks[3][i:i + 124]) for i in range(0, len(banks[3]) - 123, 124)]
        found = collections.defaultdict(lambda: (set(), set()))     # number: (arenas, starters)

        def start(number, arena, source):
            own = table[number][1]
            found[number][0].add(own if own != (0, 0) else arena)
            found[number][1].add(source)

        for script, call, source in game.calls(CMD_BATTLE):
            if book in game.books(script, call) and call.args[0] is not None:
                start(call.args[0], SCRIPT_ARENA, source)
        for floor, (major, minor) in enumerate(game.floors[book]):
            generated = (21 <= major <= 28 or 41 <= major <= 48) and minor == 0
            if not generated and not 51 <= major <= 58:
                continue
            group, _, enemies = struct.unpack_from("<HBB", banks[1], 10 * floor)
            if group >= len(groups):
                print("encounter: %s floor %d (%d,%d) names group %d, past the end of the table" % (name, floor, major, minor, group), file=sys.stderr)
            elif enemies or not generated:
                for number in groups[group]:
                    start(number, (major + ARENA_BASE, 1), "floors of %d" % major)
            if generated:
                start(REAPER, (major + ARENA_BASE, 1), "the Reaper, floors of %d" % major)
        if book == "j":
            for (major, minor) in game.rooms:
                if 31 <= major <= 37 and 1 <= minor <= 20:
                    group = struct.unpack_from("<H", banks[2], 200 * (major - 31) + 10 * (minor - 1))[0]
                    for number in groups[group]:
                        start(number, (major + ARENA_BASE, 1), "rooms of %d" % major)
            for number in THEBEL_BOSS_SPAWNS:
                start(number, (51 + ARENA_BASE, 1), "room 51,1")
        idle = sum(any(row[0]) for i, row in enumerate(table) if i not in found)
        print("encounter: %s has %d rows with enemies that nothing starts" % (name, idle), file=sys.stderr)
        empty = [n for n in found if not any(table[n][0])]
        if empty:
            print("encounter: %s started without enemies, left out: %s" % (name, shorten("%d by %s" % (n, shorten(found.pop(n)[1])) for n in empty)), file=sys.stderr)
        for number, (arenas, sources) in found.items():
            fights[book, number] = arenas, sources
            enemies = {("enemy", e) for e in table[number][0] if e}
            for arena in arenas:
                shows[book, number, arena] = enemies | {("arena", arena)}

    chosen, least = cover(shows)
    print("encounter: %d fights show every enemy model and arena; no set can have fewer than %d" % (len(chosen), least), file=sys.stderr)
    marks = collections.defaultdict(list)
    for book, number, arena in chosen:
        marks[book, number].append("%d_%03d" % arena)
    for (book, number), (arenas, sources) in sorted(fights.items(), key=lambda f: (f[0][0] == "a", f[0][1])):
        enemies = [e for e in tables[book][number][0] if e]
        arena_text = " ".join("%d_%03d" % a for a in sorted(arenas))
        notes = ["enemies " + " ".join("%d" % e for e in enemies), "arena " + arena_text, callers(sources)]
        notes += ["no model file for enemy %d" % e for e in sorted(set(enemies)) if "MODEL/PACK/EM%03X.PAC" % e not in game.btl_files]
        notes += ["no pack for arena %d_%03d" % a for a in sorted(arenas) if a not in game.rooms]
        if marks[book, number]:
            notes.insert(0, "cover=" + ",".join(marks[book, number]))
        yield ("encounter", "%s%d" % (book, number), "%d" % number, {"j": "Journey", "a": "Answer"}[book],
               "%s@%s" % ("+".join("%d" % e for e in sorted(set(enemies))), arena_text.replace(" ", "+")), "; ".join(notes))


KINDS = {"event": list_events, "area": list_areas, "encounter": list_encounters}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--kind", action="append", choices=KINDS, help="only this kind; may be given more than once")
    a = ap.parse_args()
    if not os.environ.get("P3VITA_ISO"):
        raise SystemExit("sweep-list: P3VITA_ISO must name the disc image")
    try:
        game = Game(os.environ["P3VITA_ISO"])
    except disc.DiscError as e:
        raise SystemExit("sweep-list: %s" % e)
    print("\t".join(COLUMNS))
    for kind in a.kind or KINDS:
        units = list(KINDS[kind](game))
        for unit in units:
            print("\t".join(unit))
        print("%s: %d units, %d groups, %d unreferenced" % (kind, len(units), len({u[4] for u in units}), sum("unreferenced:" in u[5] for u in units)), file=sys.stderr)


if __name__ == "__main__":
    main()
