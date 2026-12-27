#!/usr/bin/env python3
"""List what a comparison of the port with the PS2 original has to cover, read from the retail Persona 3 FES (USA) disc.

    P3VITA_ISO=GAME.iso python3 tools/p3vita/sweep-list.py [--kind KIND]... > units.tsv

One unit a line, tab separated, after a header line. Totals go to stderr. The list is game data: keep it out of git.

    kind     event, area, encounter, skill, persona, movie, command or picture (all without --kind)
    id       unique within the kind
    reach    event: number,variant. area: major,minor,alternate minor id. encounter: number. skill: number for P4PC_TEST_SKILLS. persona: number. movie: number for command 426. command: number, or the script. picture: what its reader asks for
    differs  what tells the unit from its neighbours: dates month/day, times of day tN, the light file
    group    units with one group key share files or code: a sweep takes one of each group first
    note     who starts it, what it holds, `unreferenced: reason` when nothing on the disc or in the known code does

Times: t0 before dawn, t1 early morning, t2 morning, t3 lunch, t4 afternoon, t5 after school, t6 evening, t7 late night, t8 Dark Hour.

event      Every EVENT/*.PM2. Its starters are script commands, the dated tables of EVENT/COMUPACK.PAK and EVENT/AEGIS_SEQ.BIN, and CODE_EVENTS.
area       Every room a script, a door, a dungeon floor or the code enters, once per light file whose bytes differ. Which times and dates a story really
           lets the player in is not resolved. People and models that a script or a flag swaps are not lights: the note counts their variants.
encounter  Every number a script, a floor or a room can start, in the Journey (j) and the Answer (a). `cover=ARENA` marks a small set that
           shows every enemy model and every arena. Enemies that join during a fight are in no table and not listed.
skill      Every number with an effect file of its own, or with a user. One group shares the same .BED: nearly every .SE differs, so it does not count.
persona    Every persona with an entry in PERSONA.TBL or PERSONA_F.TBL, and those the boss code summons. One group shares the model's bytes and the
           summoner's cut-in. The light of the summon itself is the same for all of them. Personas that events show are not known.
movie      Every .SFD file. The length comes from the time stamps in the film. One group shares size, pixel format, frame rate and the way it is drawn.
command    Every script command used on the disc, the rarest first, then one unit for each different script with choice texts. A command's calls are counted
           once per different script, the copies in the packs apart. One group shares the function in the executable; all choice texts are one group.
picture    One unit a file: persona pictures and cards, suit cards, link pictures, portraits, cut-ins, people and weapons in hand. One group shares the
           format and the reader in the code. `starter not found` marks a file that the code can read but that no script, text or room table asks for:
           how events choose their people, and what the menus' own tables hold, was not read.
           The note names who uses it, and the fights to see it in when only enemies, items or the party do.
"""
import argparse
import collections
import hashlib
import os
import re
import struct
import sys
import zlib
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parents[1] / "p3" / "tests"), str(Path(__file__).resolve().parents[1] / "p3")]
import disc  # noqa: E402
import flw_dis  # noqa: E402

COLUMNS = ("kind", "id", "reach", "differs", "group", "note")

CMD_FIELD, CMD_FIELD_CLEAR, CMD_EVENT, CMD_EVENT_LINK, CMD_BATTLE, CMD_MOVIE, CMD_CUTIN = 33, 467, 118, 401, 148, 426, 182
CMD_AI_ACTION, CMD_AI_SUMMON, CMD_AI_SUMMON_SKILL, CMD_AI_PERSONA, CMD_AI_BOSS, CMD_AI_ATTACK = 113, 116, 323, 375, 380, 385
AI_COMMANDS = (CMD_AI_ACTION, CMD_AI_SUMMON, CMD_AI_SUMMON_SKILL, CMD_AI_PERSONA, CMD_AI_BOSS, CMD_AI_ATTACK)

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
    end, count, _, major, minor = struct.unpack_from("<5I", data, info + 4)     # the scene stops at `end`, often long before the last frame of the file
    return Scene(end or count, major, minor, data[info + 0x1a], struct.unpack_from("<h", data, info + 0x1c)[0])


def event_records(data, kind):
    """The payloads of an event's records of one kind (mt_evtIds.h EVT_NODE_KIND_*): section 4, 60 bytes a record in the newer layout, 44 in the older."""
    count = struct.unpack_from("<I", data, 0x10)[0]
    for code, size, n, off in struct.iter_unpack("<4i", data[0x20:0x20 + 16 * count]):
        if code == 4:
            for o in range(off, off + size * n, size):
                if struct.unpack_from("<H", data, o)[0] == kind:
                    yield data[o + (0x14 if size >= 60 else 8):o + size]


FRAME_RATES = {1: 24000 / 1001, 2: 24, 3: 25, 4: 30000 / 1001, 5: 30}
Film = collections.namedtuple("Film", "width height rate mpeg chroma")


def film_format(head):
    """Size, frame rate and pixel format from the first sequence header of an MPEG program stream; an MPEG-2 extension names the chroma, MPEG-1 has only 4:2:0."""
    o = head.index(b"\0\0\1\xb3") + 4
    size = int.from_bytes(head[o:o + 3], "big")
    extension = head.find(b"\0\0\1\xb5", o, o + 160)
    chroma = {1: "4:2:0", 2: "4:2:2", 3: "4:4:4"}[head[extension + 5] >> 1 & 3] if extension >= 0 else "4:2:0"
    return Film(size >> 12, size & 0xfff, FRAME_RATES[head[o + 3] & 15], 2 if extension >= 0 else 1, chroma)


def video_packets(data):
    """(time stamp in seconds or None, payload) of the video packets of an MPEG-1 program stream that may start or end anywhere"""
    o = data.find(b"\0\0\1\xba")
    while 0 <= o and o + 6 <= len(data):
        if data[o:o + 3] != b"\0\0\1":
            o = data.find(b"\0\0\1\xba", o + 1)
        elif data[o + 3] == 0xba:
            o += 12
        elif data[o + 3] == 0xb9:
            o += 4
        else:
            end = o + 6 + struct.unpack_from(">H", data, o + 4)[0]
            if data[o + 3] == 0xe0:
                head = re.match(b"\xff*(?:[\x40-\x7f].)?(?:([\x20-\x2f]....)|([\x30-\x3f]....).{5}|\x0f)", data[o + 6:end], re.S)
                stamp = None
                if head and (head[1] or head[2]):
                    high, mid, low = struct.unpack(">BHH", head[1] or head[2])
                    stamp = ((high >> 1 & 7) << 30 | mid >> 1 << 15 | low >> 1) / 90000
                yield stamp, data[o + 6 + (head.end() if head else 0):end]
            o = end


def picture_times(data, rate):
    """When each picture of a piece of a film is shown, from its first time stamp on. A stamp belongs to the first picture that starts in its packet,
    the others follow from their number in the group of pictures."""
    stamps, video = [], b""
    for stamp, payload in video_packets(data):
        if stamp is not None:
            stamps.append((len(video), stamp))
        video += payload
    out, start, length = [], None, 0
    for code in re.finditer(b"\0\0\1(?:\xb8|\0(..))", video, re.S):
        if code[1] is None:
            start, length = None if start is None else start + length / rate, 0
            continue
        number = struct.unpack(">H", code[1])[0] >> 6
        stamp = None
        while stamps and stamps[0][0] <= code.start():
            stamp = stamps.pop(0)[1]
        if stamp is not None:
            start = stamp - number / rate
        length = max(length, number + 1)
        if start is not None:
            out.append(start + number / rate)
    return out


# ---- scripts

Call = collections.namedtuple("Call", "command args procedure debug")


def script_calls(data, index, commands):
    """The command calls of the index-th FLW0 of data, constant arguments as numbers, computed ones as None."""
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
            calls.append(Call(short, args, proc, proc in debug))
        pc += 1
    return calls


def procedure_names(data, index):
    count, o = flw_dis.load(data, index)[0]
    return [flw_dis.cstr(data[o + 32 * j:o + 32 * j + 24]) for j in range(count)]


def procedure_jumps(data, index):
    """{procedure: the procedures it calls, jumps to or runs beside itself}"""
    sections = flw_dis.load(data, index)
    procs, po = sections[0]
    starts = {struct.unpack_from("<I", data, po + 32 * j + 24)[0]: j for j in range(procs)}
    count, o = sections[2]
    out, pc, proc = collections.defaultdict(set), 0, 0
    while pc < count:
        proc = starts.get(pc, proc)
        op, short = struct.unpack_from("<Hh", data, o + 4 * pc)
        name = flw_dis.OPN[op]
        if name in ("JUMP", "CALL", "RUN"):
            out[proc].add(short)
        pc += 2 if name in ("PUSHI", "PUSHF") else 1
    return dict(out)


def answer_counts(data, index):
    """{message: number of answers} of a script's questions"""
    count, base = flw_dis.load(data, index).get(3, (0, 0))
    if not count:
        return {}
    messages = struct.unpack_from("<I", data, base + 0x18)[0]
    entries = [struct.unpack_from("<II", data, base + 0x20 + 8 * k) for k in range(messages)]
    return {k: struct.unpack_from("<H", data, base + 0x20 + at + 26)[0] for k, (kind, at) in enumerate(entries) if kind != 0}


def script_id(data, index):
    """The name that P4PC_SCRIPT_LOG gives a script: the CRC-32 of its procedure table and its number of instructions"""
    sections = flw_dis.load(data, index)
    count, o = sections[0]
    return "%08x/%d" % (zlib.crc32(data[o:o + 32 * count]), sections[2][0])


def portraits(data):
    """{(character, group, variant)} that the texts in data ask for: codes 1f and 22 of frFontIds.h, numbers of two bytes, each one more than its value"""
    def value(low, high):
        return low - 1 & 0xff | (0 if high == 0xff else high - 1) << 8
    keys = {tuple(value(*pair) for pair in struct.iter_unpack("BB", code)) for code in PORTRAIT_CODE.findall(data)}
    return {key for key in keys if key[0] < 100 and key[1] < 16 and key[2] < 16}       # what a file name holds; the rest is other data with the same bytes


def choice_texts(data, index):
    sections = flw_dis.load(data, index)
    return sum(kind == "sel" for _, kind, _ in flw_dis.messages(data, sections)) if sections.get(3, (0,))[0] else 0


PORTRAIT_CODE = re.compile(b"(?:\xf5\x1f|\xf4[\x20\x22])([^\0]{6})", re.S)


class Script:
    def __init__(self, name, calls, procedures, choices):
        self.name = name
        self.calls = calls
        self.procedures = procedures
        self.choices = choices
        self.copies = 0
        self.id = ""
        self.jumps, self.answers = {}, {}
        self.files = set()
        self.markers = {}       # {room: the places it has for people}
        self.portraits = set()
        self.answer = False
        self.journey = False


HBN_HEADERS = {0x10000: 0x28, 0x10001: 0x30, 0x10002: 0x38}


def markers(data):
    """The ids of the places in a room's HBN file that a script can put someone on (K_VPad_CreateHbnResources)."""
    version, lights = struct.unpack_from("<2I", data, 4)
    count = struct.unpack_from("<I", data, 16)[0]
    at = HBN_HEADERS.get(version, 0x48) + 0x20 * lights
    return {struct.unpack_from("<H", data, at + 0x14 * i)[0] & 0x3ff for i in range(count)}


def read_scripts(game):
    """Every script of the disc that can start something, each different one once: a room's pack repeats the script of its major."""
    found = {}
    total = collections.Counter()

    def add(name, data, answer, path, room=None, places=frozenset()):
        at = index = 0
        while (at := data.find(b"FLW0", at)) >= 0:
            total[name.split(":")[0]] += 1
            size = struct.unpack_from("<I", data, at - 4)[0]
            key = hashlib.sha1(data[at - 8:at - 8 + size]).digest()
            if key not in found:
                found[key] = Script(name.split(":")[1] + ("#%d" % index if index else ""), script_calls(data, index, game.commands), procedure_names(data, index), choice_texts(data, index))
                found[key].jumps, found[key].answers = procedure_jumps(data, index), answer_counts(data, index)
            found[key].id = script_id(data, index)
            found[key].files.add(path)
            if room:
                found[key].markers[room] = places
            found[key].copies += 1
            found[key].portraits |= portraits(data)
            found[key].answer |= answer is not False
            found[key].journey |= answer is not True
            at += 4
            index += 1

    for path, entries in game.packs():
        major, minor = int(path[1:4]), int(path[5:8])
        hbn = entries.get("F%03d_%03d.HBN" % (major, minor))
        places = markers(hbn) if hbn else frozenset()
        for name, data in entries.items():
            if name.endswith(".BF"):
                add("FIELD/PACK %s:%s" % (path[-3:], name), data, major in ANSWER_MAJORS, path, (major, minor), places)
    for path in game.data_files:
        if path.endswith(".BF"):
            answer = True if path.endswith("_AEGIS.BF") else False if path[:-3] + "_AEGIS.BF" in game.data_files else None
            add(":".join(path.rsplit("/", 1)), game.data.read(path), answer, path)
    add("COMUPACK:SITEIBIEVENT.BF", game.comu["SITEIBIEVENT.BF"], None, "EVENT/COMUPACK.PAK")
    add("AICALC:AICALC.TBL", game.btl.read("BATTLE/AICALC.TBL"), False, "BATTLE/AICALC.TBL")
    add("AICALC:AICALC_F.TBL", game.btl.read("BATTLE/AICALC_F.TBL"), True, "BATTLE/AICALC_F.TBL")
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
        self.elf = image.iso.read(disc.ELF)
        self.commands = flw_dis.cmd_table(self.elf)
        self.comu = pack_entries(self.data.read("EVENT/COMUPACK.PAK"))
        self.rooms = collections.defaultdict(dict)      # (major, minor): {light, people or door file: bytes}
        self.events = {}
        self.floors = {book: [f[:2] for f in rows(self.data.read("FIELD/TABLE/%s.BIN" % name), "<HH12x")]
                       for book, name in (("j", "DUNGEONAT"), ("a", "DUNGEONFES"))}
        self.answer_dates = [(procedure, "Answer %d/%d t%d" % (month, day, time)) for procedure, _, mode, month, day, time
                             in rows(self.data.read("EVENT/AEGIS_SEQ.BIN"), "<H5B33x") if mode == 0xff]
        self.scripts = read_scripts(self)
        self.listed = {}

    def code(self, address, size):
        return self.elf[address - 0x100000 + 0x80:address - 0x100000 + 0x80 + size]

    def piece(self, path, start, size):
        """size bytes of a file of DATA.CVM, from the end when start is negative"""
        offset, length = self.data.find(path)
        self.data.fh.seek(offset + (max(0, length + start) if start < 0 else start))
        return self.data.fh.read(min(size, length))

    def units(self, kind):
        """The lines of one kind, made once: a kind may read another one's."""
        if kind not in self.listed:
            self.listed[kind] = list(KINDS[kind](self))
        return self.listed[kind]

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


def digest(data):
    return hashlib.sha1(data).hexdigest()[:10]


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


# ---- skills

ACTIVE_SKILLS = 0x1d0       # skillIds.h SKILL_ACTIVE_COUNT: higher numbers are passive and have no row and no sound file
PLAIN_HIT = 0               # the .BED that unused rows repeat
LEARN_SKILL = 1             # datPersonaTypes.h DatPersonaLearnType
PARTY_PERSONAS = 0xc0       # the persona of the first party row
MEMBERS = {1: "hero", 2: "Yukari", 3: "Aigis", 4: "Mitsuru", 5: "Junpei", 6: "Fuuka", 7: "Akihiko", 8: "Ken", 9: "Shinjiro or Metis", 10: "Koromaru"}
BOOKS = (("j", ""), ("a", "_F"))        # the suffix of the Answer's tables

# datCalc.c datCalcGetAttackSkillId, btlAction.c, btlTarget.c, btlVoice.c, btlAIScript.c: numbers written in the code
CODE_SKILLS = {0x00: "weapon attack", **{n: "weapon attack" for n in range(0x15a, 0x160)}, **{n: "all-out attack" for n in (0x140, 0x141, 0x142, 0x14c, 0x14d, 0x14e)},
               **{n: "Fuuka's random support" for n in range(0x147, 0x14c)}, **{n: "random result of 0x115" for n in range(0x100, 0x108)}, 0x122: "random result of a fusion spell",
               0x61: "boss scene", 0x62: "boss scene", 0x6c: "boss scene", 0x126: "boss action", 0x16b: "boss action", 0x155: "enemy calls an enemy"}


def learned(rows_of, count, size, at):
    """[(row, skill)] of a learn table: entries of level u8, type u8, skill u16"""
    return [(row, skill) for row in range(count) for _, kind, skill in struct.iter_unpack("<BBH", rows_of[row * size + at:row * size + at + 4 * (32 if size > 70 else 16)])
            if kind == LEARN_SKILL]


def item_skills(table):
    """[(item number, skill)] of ITEMTBL.BIN: sections of a count, 12 bytes and the rows; the seventh holds the items that act."""
    o = 0
    for size in (0x28, 16, 32, 32, 36, 28):
        o += 16 + size * struct.unpack_from("<I", table, o)[0]
    count = struct.unpack_from("<I", table, o)[0]
    return [(4000 + i, skill) for i, (use, skill) in enumerate(rows(table[o + 16:o + 16 + 28 * count], "<4xII16x")) if use != 3 and skill]


def ai_action(call):
    """(skill or None, persona or None, enemies called) of an AI script's call (btlAIScript.c btlAICommandSetCommandFromWord)"""
    args = call.args
    if call.command in (CMD_AI_ATTACK, CMD_AI_BOSS):
        return args[0], None, []
    if call.command == CMD_AI_SUMMON:
        return None, None, [args[0]]
    if call.command == CMD_AI_SUMMON_SKILL:
        return args[0], None, [e for e in args[1:] if e]
    persona, word = (args[0], args[1]) if call.command == CMD_AI_PERSONA else (None, args[0])
    if word is None or word <= 0 or word & 0xf000 not in (0, 0x1000):
        return None, persona, []
    return (None, persona, [word & 0xfff]) if word & 0x1000 else (word, persona, [])


def enemy_fights(game):
    """{(story, enemy): [encounter]} of the encounters that can start"""
    out = collections.defaultdict(list)
    tables = {book: rows(tbl_banks(game.btl.read("BATTLE/ENCOUNT%s.TBL" % end))[0], "<8x5H10x") for book, end in BOOKS}
    for _, unit, number, *_ in game.units("encounter"):
        for enemy in set(tables[unit[0]][int(number)]) - {0}:
            out[unit[0], enemy].append(unit)
    return out


def ai_users(game):
    """{(story, AI procedure): [enemy]}: the rows of 164 bytes, one an enemy, that name the procedure at +2"""
    out = collections.defaultdict(list)
    for book, end in BOOKS:
        for enemy, (procedure,) in enumerate(rows(tbl_banks(game.btl.read("BATTLE/AICALC%s.TBL" % end))[15], "<2xH160x")):
            if procedure:
                out[book, procedure].append(enemy)
    return out


def ai_calls(game):
    """(story, call, who acts, the enemies that act) of the enemies' AI scripts"""
    users = ai_users(game)
    for script, call, _ in game.calls(*AI_COMMANDS):
        if not script.name.startswith("AICALC"):
            continue
        name = script.procedures[call.procedure]
        for book in "j" * script.journey + "a" * script.answer:
            enemies = users[book, call.procedure]
            fight = "%s%d" % (book, int(name[9:12], 16)) if name.startswith("AI_EVENT_") else ""
            who = "AI of enemy " + spans(enemies) if enemies else "AI in fight " + fight if fight else "AI procedure " + name
            yield book, call, who, enemies


def skill_users(game):
    """{skill: {"hero", "party" or "enemy" or "other": {text}}} and {skill: {fight}}"""
    users, fights = collections.defaultdict(lambda: collections.defaultdict(set)), collections.defaultdict(set)
    found_in = enemy_fights(game)
    names = {"j": "Journey", "a": "Answer"}
    for book, end in BOOKS:
        _, learn, party, *_ = tbl_banks(game.btl.read("BATTLE/PERSONA%s.TBL" % end))
        for persona, skill in learned(learn, 256, 70, 6):
            users[skill]["hero"].add(persona)
        for row, skill in learned(party, 32, 622, 4):
            users[skill]["party"].add(MEMBERS[struct.unpack_from("<H", party, 622 * row)[0]])
        for enemy, row in enumerate(rows(tbl_banks(game.btl.read("BATTLE/UNIT%s.TBL" % end))[0], "<14x8H30xH")):
            for skill in set(row[:8]) - {0} | {row[8]}:
                if found_in[book, enemy] or skill != PLAIN_HIT:
                    users[skill]["enemy"].add(enemy)
                    fights[skill] |= set(found_in[book, enemy])
        for result, *_ in rows(tbl_banks(game.btl.read("BATTLE/SKILL%s.TBL" % end))[2], "<HHH"):
            if result:
                users[result]["fusion"].add(names[book])
        for item, skill in item_skills(game.data.read("EVENT/%sITEMTBL.BIN" % ("AEGIS_" if end else ""))):
            users[skill]["item"].add(item)
    for book, call, who, enemies in ai_calls(game):
        skill = ai_action(call)[0]
        if skill:
            users[skill]["ai"].add(who)
            for enemy in enemies:
                fights[skill] |= set(found_in[book, enemy])
            if who.startswith("AI in fight "):
                fights[skill].add(who[12:])
    return users, fights


def by_story(units):
    return sorted(units, key=lambda u: (u[0] == "a", int(u[1:])))


def users_text(users):
    out = []
    if "hero" in users:
        out.append("hero with persona " + shorten(["%03x" % p for p in users["hero"]]))
    if "party" in users:
        out.append("party " + ", ".join(sorted(users["party"])))
    if "enemy" in users:
        out.append("enemy " + shorten(["%d" % e for e in sorted(users["enemy"])]))
    if "ai" in users:
        out.append(shorten(users["ai"], 3))
    if "fusion" in users:
        out.append("fusion spell of the hero")
    if "item" in users:
        out.append("item " + shorten(["%d" % i for i in users["item"]]))
    return out


def list_skills(game):
    users, fights = skill_users(game)
    attributes = [use for _, use in rows(tbl_banks(game.btl.read("BATTLE/SKILL.TBL"))[0], "<bb")]
    names = [flw_dis.cstr(n) for n, in rows(tbl_banks(game.btl.read("BATTLE/MSG.TBL"))[1], "<19s")]
    effects = {n: digest(game.btl.read("SKILL/%03X.BED" % n)) for n in range(512)}
    first = {}
    for n in range(512):
        first.setdefault(effects[n], n)
    empty = []
    for n in range(512):
        who = users_text(users[n]) + ([CODE_SKILLS[n]] if n in CODE_SKILLS else [])
        if effects[n] == effects[PLAIN_HIT] and (n >= ACTIVE_SKILLS or not who):
            empty.append(n)
            continue
        files = ["SKILL/%03X.%s" % (n, end) for end in ("BED", "SE") if "SKILL/%03X.%s" % (n, end) in game.btl_files]
        note = [" ".join(files) + (", same effect as 0x%03x" % first[effects[n]] if first[effects[n]] != n else "")]
        note.append("; ".join(who) if who else "unreferenced: no persona, enemy, item, fusion, AI script or listed code uses it; other boss code was not searched" + (", its row is marked unused" if attributes[n] == -1 else ""))
        only_others = who and not {"hero", "fusion"} & set(users[n])
        if only_others and fights[n]:
            note.append("fights " + ", ".join(by_story(fights[n])[:4]) + (" +%d more" % (len(fights[n]) - 4) if len(fights[n]) > 4 else ""))
        elif only_others and {"enemy", "ai"} & set(users[n]):
            note.append("no fight found: its enemies are in no encounter that can start, or join later")
        note.append("the port's hook plays it on the hero" if n < ACTIVE_SKILLS else "past the hook's last number")
        yield "skill", "s%03x" % n, "0x%x" % n, names[n] or "no name", "effect of 0x%03x" % first[effects[n]], "; ".join(note)
    print("skill: %d numbers only repeat the plain hit and nothing uses them, left out: %s" % (len(empty), spans(empty)), file=sys.stderr)


# ---- personas

PERSONA_EMPTY, PERSONA_PARTY = 0x08, 0x10       # flags of a persona row
# btlVoice.c, btlBossElizabeth.c btlUnitInitPersona: personas that the code gives to an enemy
CODE_PERSONAS = {0x06: "boss", 0x07: "boss", 0xd0: "boss", 0xd1: "boss", 0xd2: "boss"}


def persona_owners(flags, party):
    """{persona: member} of one story: the hero's have an entry without the party flag, the party's go by the row of the party table."""
    out = {n: 1 for n, flag in enumerate(flags) if not flag & (PERSONA_EMPTY | PERSONA_PARTY)}
    for row, member in enumerate(party):
        n = PARTY_PERSONAS + row
        if member in MEMBERS and n < len(flags) and flags[n] & PERSONA_PARTY and not flags[n] & PERSONA_EMPTY:
            out[n] = member
    return out


def persona_owners_of(game):
    """{persona: {story: member}}"""
    out = collections.defaultdict(dict)
    for book, end in BOOKS:
        entries, _, party, *_ = tbl_banks(game.btl.read("BATTLE/PERSONA%s.TBL" % end))
        owners = persona_owners([flags for flags, in rows(entries, "<H12x")], [struct.unpack_from("<H", party, 622 * row)[0] for row in range(32)])
        for n, member in owners.items():
            out[n][book] = member
    return out


def list_personas(game):
    names = [flw_dis.cstr(n) for n, in rows(tbl_banks(game.btl.read("BATTLE/MSG.TBL"))[3], "<17s")]
    models = {n: digest(game.btl.read("MODEL/PERSONA/PS%03X.RMD" % n)) for n in range(256)}
    dummy = models[0]
    owners = persona_owners_of(game)
    bosses = collections.defaultdict(set)
    for n, source in CODE_PERSONAS.items():
        bosses[n].add(source + " code")
    for _, call, who, _ in ai_calls(game):
        persona = ai_action(call)[1]
        if persona:
            bosses[persona].add(who)
    unused = [n for n in range(256) if n not in owners and n not in bosses and models[n] != dummy]
    first = {}
    for n in range(256):
        first.setdefault(models[n], n)
    for n in sorted({*owners, *bosses, *unused}):
        stories = owners.get(n, {})
        members = sorted(set(stories.values()))
        note = ["MODEL/PERSONA/PS%03X.RMD" % n + (", the empty model" if models[n] == dummy else "")]
        if stories:
            note.append("summoned by " + ", ".join(MEMBERS[m] for m in members))
        if n in bosses:
            note.append("an enemy's: " + shorten(bosses[n]))
        if not stories and n not in bosses:
            note.append("unreferenced: a model without an entry that can be summoned")
        note.append("whether an event shows it is not known")
        by = "+".join(MEMBERS[m] for m in members) or ("enemy" if n in bosses else "nobody")
        story = "Journey and Answer" if len(stories) == 2 else {"j": "Journey", "a": "Answer"}[next(iter(stories))] if stories else "no story table"
        yield ("persona", "p%03x" % n, "0x%x" % n, "%s; %s" % (names[n] if n < len(names) and names[n] else "no name", story),
               "model of 0x%03x, summon by %s" % (first[models[n]], by), "; ".join(note))


# ---- movies

MOVIE_TABLE, MOVIE_ROWS = 0x5d4b70, 44      # h_sfdply.c gSfdMovieTable: how it is drawn, address of the path, 32 bytes
EVENT_MOVIE = 29                            # the event record that plays one
CODE_MOVIES = {0x01: "the title", 0x23: "the title", 0x20: "the Journey's staff roll", 0x21: "the Journey's staff roll", 0x2a: "the Answer's staff roll"}     # op_root.c, ed_sr.c
FILM_PIECE = 1 << 18


def list_movies(game):
    table = {}
    for number, (drawn, path) in enumerate(rows(game.code(MOVIE_TABLE, 40 * MOVIE_ROWS), "<II32x")):
        table[flw_dis.cstr(game.code(path, 64)).replace("\\", "/").upper()] = number, drawn
    starts = collections.defaultdict(list)
    for number, source in CODE_MOVIES.items():
        starts[number].append(source)
    for _, call, source in game.calls(CMD_MOVIE):
        if call.args[0] is None:
            print("movie: %s plays a computed number" % source, file=sys.stderr)
        else:
            starts[call.args[0]].append("script " + source)
    for key, data in game.event_files().items():
        for payload in event_records(data, EVENT_MOVIE):
            starts[struct.unpack_from("<h", payload)[0]].append("event E%03d_%03d" % key)

    files = sorted(p for p in game.data_files if p.endswith(".SFD"))
    for path in files:
        head = game.piece(path, 0, FILM_PIECE)
        film = film_format(head)
        times = picture_times(head, film.rate) + picture_times(game.piece(path, -FILM_PIECE, FILM_PIECE), film.rate)
        seconds = max(times) - min(times) + 1 / film.rate
        number, drawn = table.get(path, (None, None))
        note = "%s; %d bytes; %d frames; " % (path, game.data_files[path], round(seconds * film.rate))
        if number is None:
            note += "unreferenced: the movie table does not name this file"
        elif starts[number]:
            note += callers(starts[number])
        else:
            note += "unreferenced: no script, event or known code plays this number"
        look = "%dx%d MPEG-%d %s, %.2f frames a second" % (film.width, film.height, film.mpeg, film.chroma, film.rate)
        yield ("movie", path[:-4].split("/", 1)[1].lower() if path.startswith("SFD/") else path[:-4].lower(), "-" if number is None else "%d" % number,
               "%d:%04.1f" % divmod(seconds, 60), look + (", drawn as %d" % drawn if drawn is not None else ", not drawn"), note)
    missing = ["%d by %s" % (number, shorten(starts[number]) if starts[number] else "nobody") for path, (number, _) in table.items() if path not in game.data_files]
    print("movie: %d numbers have no file: %s" % (len(missing), "; ".join(missing)), file=sys.stderr)


# ---- script commands

def command_uses(scripts):
    """{command: [calls in different scripts, calls with every copy, different scripts, first (script, call), only debug procedures call it]}"""
    out = {}
    for script in scripts:
        for command, calls in collections.Counter(c.command for c in script.calls).items():
            use = out.setdefault(command, [0, 0, 0, None, True])
            use[0] += calls
            use[1] += calls * script.copies
            use[2] += 1
        for call in script.calls:
            use = out[call.command]
            if use[3] is None or use[4] and not call.debug:
                use[3] = script, call
            use[4] &= call.debug
    return out


def list_commands(game):
    uses = command_uses(game.scripts)
    names = flw_dis.func_names(str(Path(__file__).resolve().parents[2] / "decomp"))
    for command, (calls, copies, scripts, (script, call), debug) in sorted(uses.items(), key=lambda u: (u[1][0], u[0])):
        function = game.commands[command][0]
        note = "%d calls in %d different scripts, %d with every copy; e.g. %s procedure %s" % (calls, scripts, copies, script.name, script.procedures[call.procedure])
        if debug:
            note += "; unreferenced: only debug procedures call it"
        yield "command", "c%03d" % command, "%d" % command, names.get(function, "no name"), "function %08x" % function, note
    texts, seen = [s for s in game.scripts if s.choices], collections.Counter()
    for script in sorted(texts, key=lambda s: (s.choices, s.name)):
        seen[script.name] += 1      # rooms can hold different scripts under one name
        yield "command", "choices:%s" % script.name + ("~%d" % seen[script.name] if seen[script.name] > 1 else ""), script.name, "%d choice texts" % script.choices, "choice texts", "in %d copies of the script" % script.copies
    print("command: %d of %d commands are used, %d once or twice; %d choice texts in %d different scripts, %d with every copy" % (
        len(uses), len(game.commands), sum(u[1] <= 2 for u in uses.values()), sum(s.choices for s in texts), len(texts), sum(s.choices * s.copies for s in texts)), file=sys.stderr)


# ---- pictures

EVENT_PORTRAIT, EVENT_CUTIN = 35, 36        # the event records that ask for them
SEASONAL_GROUPS = 3                         # h_chrdsp.c: portraits of a lower group have an A (June to September) and a B file
ANSWER_PORTRAITS = {9: 29}                  # h_chrdsp.c: another character's files in the Answer
CODE_CUTINS = {(4, 4, 2, 0): "battle tutorial"}      # bp_tut.c
NPC_REMAPS, NPC_SEASONAL, NPC_MEMBERS = (0x69aee0, 4), (0x69af00, 190), (0x69b0d0, 11)      # mdlFile.c: rows of flag, from, to; numbers; numbers
CODE_NPCS = {1201, 1202, 1203, 1204, 1205, 1206, 46, 0x91, 0x3e6}       # mdlFileResolveNpcModelPath: the hero by weapon, the Answer's
NPC_ROW = 5                                 # the type of a room file's row that places a person
WEAPON_HANDS = {"": "one hand", "_H": "the hero's one hand", "_R": "right hand", "_L": "left hand", "_R_H": "the hero's right fist", "_L_H": "the hero's left fist",
             "_F": "Metis's hand"}
HERO_WEAPONS = 1                            # the owner bit of the hero in a weapon's row
TMX_BITS = {0x00: "32 bits", 0x01: "24 bits", 0x02: "16 bits", 0x13: "256 colours", 0x14: "16 colours"}


def tmx_format(data):
    if data[8:12] != b"TMX0":
        raise ValueError("not a TMX")
    width, height, bits = struct.unpack_from("<HHB", data, 0x12)
    return "TMX %dx%d %s" % (width, height, TMX_BITS.get(bits, "format %02x" % bits))


def pack_shapes(data):
    """(shapes of cut-in packs, shapes that lie beside such packs, picture formats) of a .CPK, or of a .BIN that holds some"""
    packed, loose, formats = 0, 0, set()
    for name, part in pack_entries(data).items():
        if name.endswith(".CPK"):
            _, inside, inner = pack_shapes(part)
            packed, formats = packed + inside, formats | inner
        elif name.endswith(".CIN"):
            loose += 1
        elif name.endswith(".TMX"):
            formats.add(tmx_format(part))
    return packed, loose, formats


def people(room_file):
    """The people a room's .FBN places: rows of 112 bytes from 0x18, type and model number at +4."""
    count = struct.unpack_from("<I", room_file, 8)[0]
    placed = (struct.unpack_from("<HH", room_file, 0x1c + 112 * n) for n in range(count) if 0x20 + 112 * n <= len(room_file))
    return {number for kind, number in placed if kind == NPC_ROW}


def portrait_files(key, answer=True):
    """The stems of the files that a portrait's number leads to."""
    character, group, variant = key
    for who in (character, *([ANSWER_PORTRAITS[character]] if answer and character in ANSWER_PORTRAITS else [])):
        for season in ("A", "B") if group < SEASONAL_GROUPS else ("",):
            yield "I_B_%02d%X%d%s" % (who, group, variant, season)


def persona_pictures(game):
    owners = persona_owners_of(game)
    for folder, prefix, what, reader in (("CAMP/PERSONA/", "PST_", "persona picture", "h_camp.c, _h_camp_persona.c"), ("CARD/PERSONA/", "I_PRC", "persona card", "gc_res.c")):
        for path in sorted(p for p in game.data_files if p.startswith(folder) and p.endswith(".TMX")):
            number = path.rsplit("/", 1)[1][len(prefix):-4]
            known = owners.get(int(number, 16)) if re.fullmatch("[0-9A-F]{3}", number) else None
            note = "persona " + number.lower() if known else "unreferenced: no persona that can be summoned has this number"
            yield path, "persona 0x" + number.lower(), what, tmx_format(game.piece(path, 0, 64)), reader, note
    literal = game.elf.upper()
    for folder, what, reader in (("CARD/SARCANA/", "suit card", "gc_res.c"), ("CAMP/COMMU/TIM2_LAEGE/", "link card", "_h_camp_comu.c"),
                                 ("CAMP/COMMU/TIM2_BUSTUP/", "link portrait", "_h_camp_comu.c")):
        for path in sorted(p for p in game.data_files if p.startswith(folder) and p.endswith(".TMX")):
            name = path.rsplit("/", 1)[1][:-4]
            named = folder == "CAMP/COMMU/TIM2_LAEGE/"
            note = "the code names the file" if path.encode() in literal else "unreferenced: the executable does not name it" if named else "starter not found: the reader's own table was not read"
            yield path, name.lower(), what, tmx_format(game.piece(path, 0, 64)), reader, note


def portrait_pictures(game):
    asked = collections.defaultdict(list)
    for script in game.scripts:
        for key in script.portraits:
            asked[key].append("script " + script.name)
    for path in game.data_files:
        event = path.startswith("EVENT/E") and path.endswith(".PM1")
        if event or path.endswith(".BMD") or path.startswith(("FACILITY/", "CAMP/")) and path.endswith(".PAK"):
            for key in portraits(game.data.read(path)):
                asked[key].append(("event " if event else "text ") + path.rsplit("/", 1)[1][:-4])
    for event, data in game.event_files().items():
        for payload in event_records(data, EVENT_PORTRAIT):
            if payload[0] == 0:
                asked[struct.unpack_from("<3h", payload, 8)].append("event E%03d_%03d" % event)
    sources = collections.defaultdict(list)
    for key, where in asked.items():
        for stem in portrait_files(key):
            sources[stem] += where
    for path in sorted(p for p in game.data_files if p.startswith("BUSTUP/") and p.endswith(".BIN")):
        stem = path[7:-4]
        parts = re.fullmatch("I_B_(..)(.)(.)([AB]?)", stem)
        if not parts:
            yield path, "-", "portrait", "", "h_chrdsp.c", "shown for a portrait without a file" if stem == "BUST_DUMMY" else "unreferenced: no reader makes this name"
            continue
        if ("\0i_bust_%s_%s%s%s.tmx\0" % parts.groups()).lower().encode() not in game.elf:
            note = "unreferenced: the code's name table lacks it, so the empty portrait shows"
        elif sources[stem]:
            note = callers(sources[stem])
        else:
            note = "starter not found: no script, event text or event record asks for it"
        reach = "character %s, group %s, variant %s" % parts.groups()[:3] + {"A": ", June to September", "B": ", other months"}.get(parts[4], "")
        yield path, reach, "portrait", "", "h_chrdsp.c", note
    files = {p[7:-4] for p in game.data_files if p.startswith("BUSTUP/")}
    missing = [key for key in asked if not any(stem in files for stem in portrait_files(key))]
    print("picture: %d portraits are asked for, %d of them have no file: %s" % (len(asked), len(missing), shorten("%d,%d,%d" % k for k in missing)), file=sys.stderr)


def cutin_pictures(game):
    asked, sequences = collections.defaultdict(list), 0
    for key, source in CODE_CUTINS.items():
        asked[key].append(source)
    for _, call, source in game.calls(CMD_CUTIN):
        asked[call.args[3:7]].append("script " + source)
    for event, data in game.event_files().items():
        for payload in event_records(data, EVENT_CUTIN):
            if payload[0] == 0 and payload[0x10] == 0:
                asked[struct.unpack_from("<4h", payload, 4)].append("event E%03d_%03d" % event)
            sequences += payload[0] == 0 and payload[0x10] == 1
    sources = {"C%02d_%d%X%02d" % key: where for key, where in asked.items() if None not in key}
    for path in sorted(p for p in game.data_files if p.startswith("CUTIN/SHAPE/") and p.endswith(".CPK")):
        stem = path[12:-4]
        if ("\0%s.cpk\0" % stem.lower()).encode() not in game.elf:
            note = "unreferenced: the code's name table lacks it, so C01_1100 shows"
        else:
            note = callers(sources[stem]) if stem in sources else "starter not found: no event record or script command asks for it"
        yield path, stem.lower(), "cut-in", game.data.read(path), "h_cutin.c field", note
    for path in sorted(p for p in game.btl_files if re.fullmatch(r"BATTLE/CUTIN/[^/]*\.(CPK|BIN)", p)):
        stem = path.rsplit("/", 1)[1][:-4]
        member = re.fullmatch("(AGS_)?PER_EFC0_(..)_00", stem)
        if path.encode() in game.elf.upper():
            note = "the code names the file"
        elif member:
            note = "summon by member %d%s" % (int(member[2], 16), " in the Answer" if member[1] else "")
            if int(member[2], 16) not in MEMBERS:
                note = "starter not found: no member has this number"
        elif stem.startswith("PER_MIX"):
            note = "fusion spell plate %s" % stem[7:]
        elif path.endswith(".CPK"):
            note = "starter not found: battle code makes the name from four numbers that were not read"
        else:
            note = "unreferenced: no name in the code leads to it"
        yield path, stem.lower(), "battle cut-in", game.btl.read(path), "h_cutin.c, h_perefect2.c, h_permixefc.c battle", note
    print("picture: %d event cut-ins take their number from a sequence, not resolved" % sequences, file=sys.stderr)


def people_pictures(game):
    placed = collections.defaultdict(set)
    for (major, minor), room in game.rooms.items():
        for name, data in room.items():
            if name.endswith(".FBN"):
                for number in people(data):
                    placed[number].add("room %d,%d" % (major, minor))
    for flag, old, new in rows(game.code(NPC_REMAPS[0], 6 * NPC_REMAPS[1]), "<HHH"):
        if placed[old]:
            placed[new].add("%05d after a story flag" % old)
    for number in {*CODE_NPCS, *(n for n, in rows(game.code(NPC_MEMBERS[0], 2 * NPC_MEMBERS[1]), "<H") if n)}:
        placed[number].add("a party member's place")
    seasonal = {n for n, in rows(game.code(NPC_SEASONAL[0], 2 * NPC_SEASONAL[1]), "<H")}
    files = set()
    for path in sorted(p for p in game.btl_files if p.startswith("MODEL/NPC/")):
        name = path.rsplit("/", 1)[1]
        parts = re.fullmatch(r"N(\d{5})([AB]?)\.RMD", name)
        if not parts:
            note = "the empty place of a party member" if name == "KARA.RMD" else "unreferenced: no reader makes this name"
            yield path, "-", "person", "RMD", "mdlFile.c", note
            continue
        number, season = int(parts[1]), parts[2]
        files.add(number)
        if bool(season) != (number in seasonal):
            note = "unreferenced: the reader takes " + ("the A or B file" if number in seasonal else "the file without a letter")
        else:
            note = callers(placed[number]) if placed[number] else "starter not found: no room file places this person"
        reach = "person %d" % number + {"A": ", 1 June to 30 September", "B": ", other days"}.get(season, "")
        yield path, reach, "person", "RMD", "mdlFile.c" + (" by season" if season else ""), note
    missing = [n for n in placed if placed[n] and n not in files and n < 60000]
    print("picture: %d people placed without a file: %s" % (len(missing), spans(missing)), file=sys.stderr)


def weapon_pictures(game):
    owners = collections.defaultdict(int)
    for end in ("", "AEGIS_"):
        table = game.data.read("EVENT/%sITEMTBL.BIN" % end)
        for number, (owner,) in enumerate(rows(table[16:16 + 40 * struct.unpack_from("<I", table)[0]], "<4xI32x")):
            owners[number] |= owner
    paths = sorted(p for p in game.btl_files if p.startswith("MODEL/WEAPON/WP") and p.endswith(".RMD"))
    pairs = {p[15:18] for p in paths if p[18:-4] == "_L"}
    for path in paths:
        number, kind = path[15:18], path[18:-4]
        owner = owners.get(int(number, 16), 0)
        if not owner:
            note = "unreferenced: no weapon row has this number"
        elif kind in ("_H", "_R_H", "_L_H") and not owner & HERO_WEAPONS:
            note = "unreferenced: only the hero's reader takes it, and the weapon is not the hero's"
        elif kind == "" and owner == HERO_WEAPONS:
            note = "unreferenced: the hero's reader takes the H, R or L file"
        elif kind in ("", "_H") and number in pairs:
            note = "unreferenced: a weapon of two hands is read as its R and L files"
        else:
            note = "weapon 0x%s, owner bits %x" % (number.lower(), owner)
        yield path, "weapon 0x" + number.lower(), "weapon", "RMD", "mdlFile.c, " + WEAPON_HANDS[kind], note


def list_pictures(game):
    totals, packed, loose = collections.Counter(), 0, 0
    for source in (persona_pictures, portrait_pictures, cutin_pictures, people_pictures, weapon_pictures):
        for path, reach, what, look, reader, note in source(game):
            if what == "portrait":
                look = " + ".join(sorted(pack_shapes(game.data.read(path))[2])) or "no picture"
            elif isinstance(look, bytes):
                inside, beside, formats = pack_shapes(look)
                if path.endswith(".CPK"):
                    inside, beside = beside, 0
                packed, loose = packed + inside, loose + beside
                note = "%d shapes; " % (inside + beside) + note
                look = " + ".join(sorted(formats)) or "no picture"
            totals[what] += 1
            totals[what, "unreferenced" if "unreferenced:" in note else "starter not found" if "starter not found:" in note else "used"] += 1
            yield "picture", path.rsplit(".", 1)[0].lower(), reach, what, "%s, %s" % (look, reader), note
    for what in [k for k in totals if isinstance(k, str)]:
        print("picture: %d %s files, %d with a starter, %d starter not found, %d unreferenced" % (
            totals[what], what, totals[what, "used"], totals[what, "starter not found"], totals[what, "unreferenced"]), file=sys.stderr)
    print("picture: %d cut-in shapes in packs, %d beside them" % (packed, loose), file=sys.stderr)


KINDS = {"event": list_events, "area": list_areas, "encounter": list_encounters, "skill": list_skills, "persona": list_personas, "movie": list_movies, "command": list_commands,
         "picture": list_pictures}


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
        units = game.units(kind)
        for unit in units:
            print("\t".join(unit))
        print("%s: %d units, %d groups, %d unreferenced" % (kind, len(units), len({u[4] for u in units}), sum("unreferenced:" in u[5] for u in units)), file=sys.stderr)


if __name__ == "__main__":
    main()
