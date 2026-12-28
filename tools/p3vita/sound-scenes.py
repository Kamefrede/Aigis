#!/usr/bin/env python3
"""Compares the sound of whole scenes, rooms and single streams between the PS2 original (PCSX2) and the port (the Linux build), unattended.

    sound-scenes.py list units.tsv [--done FILE] > scenes.tsv        the units of sweep-list.py that are left, then the rooms and the streams below
    sound-scenes.py run scenes.tsv OUT --card SAVE --answer-card SAVE --game P3PC [--sessions N] [--only REGEX]
    sound-scenes.py compare OUT/batches/NAME [--spoil WHAT]          one batch again, from its recordings (run --keep); WHAT as in sound-cmp.py

P3VITA_ISO is the disc. P3VITA_PCSX2_ROOT is as in pcsx2/play.py: each session works in its own copy, OUT/rootN, on its own display. OUT/verdicts.tsv has a
line for each unit, OUT/reports/UNIT.txt what sound-cmp.py says about it. OUT holds the game's sound: keep it out of git. Exit code of run: 0 every unit has
a verdict and none is a fault, 1 not so. The same command goes on where it stopped.

How: a batch is a route over a few units of one save. Both sides record it, a unit's verdict comes from sound-cmp.py. A unit that one side does not get
through is played again in a later batch, TRIES times in all, then its verdict is `stuck`, at once when both sides stick. A unit with a fault is played once more by
itself, and only a fault that comes again counts; until then its verdict is `again`. The batch ends there, for
no scene starts after one that is stuck: the units after it move to another batch. A mark, the same effect played alone, tells at the start of a batch where the log and the recording of the original lie. The recordings of a batch are deleted once it is
judged. Those of a unit with a fault are kept as OUT/faults/UNIT, up to KEPT bytes in all.

The list leaves out an event whose script and timeline files are the same bytes as another's, in the same room: `skip` names the other one. A room stands for
each branch of the game's choice of music and ambience by room and date. A stream is played by itself; one that loops goes on past its loop end.
"""
import argparse
import collections
import concurrent.futures
import csv
import hashlib
import importlib.util
import os
import queue
import re
import shutil
import signal
import struct
import sys
import time
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parent


def load(name):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), HERE / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


cues = load("sound-cues")
sweep = load("sweep-scenes")
cmp, disc = cues.cmp, cues.disc
RATE, FLIPS = cmp.RATE, cues.FLIPS

FIELDS = ("id", "kind", "book", "seconds", "start", "skip")
COLUMNS = ("verdict", "id", "kind", "streams", "judged", "faults", "kinds")
AGAIN = "again"             # the verdict of a unit with a fault until it is played once more

# Room, date and time for each branch of K_FldFrame_StartFieldAmbience and of the field music before it (decomp/src/Kosaka/Field/k_fldFrame.c) that an area
# can reach without a story flag.
ROOMS = (("6_1", "5/11", 5), ("6_2", "7/25", 5), ("6_2", "10/20", 5), ("6_1", "1/20", 5), ("7_1", "9/18", 6), ("7_1", "7/25", 4), ("7_1", "5/11", 7), ("7_1", "5/11", 1),
         ("7_9", "7/25", 5), ("7_9", "10/20", 6), ("7_9", "1/20", 6), ("7_2", "1/20", 6), ("7_2", "3/3", 6), ("9_1", "7/25", 5), ("12_1", "10/20", 5),
         ("14_5", "11/18", 6), ("14_2", "11/18", 5), ("33_1", "5/11", 8), ("33_2", "5/11", 8), ("8_1", "5/11", 5), ("8_2", "5/11", 5), ("8_3", "5/11", 5), ("9_1", "5/11", 8),
         ("31_1", "5/11", 8), ("37_1", "5/11", 8))
# One or two streams of each kind that the disc has: channels, rate and loop (adx-check.py)
BGM = ("89", "98", "01", "93", "COMBINE", "61", "FBGM03", "0601", "MAP02", "THEME", "0523", "0552", "ENV_011", "ENV_009", "ENV_055")
FILES = ("SOUND/FBGM04.ADX", "SOUND/FBGM03.ADX", "SOUND/VOICE/V011.ADX", "SOUND/VOICE/V007.ADX", "SOUND2/BATTLE/SK_129.ADX", "SOUND2/BATTLE/E1A2_99.ADX",
         "SOUND2/BATTLE/SK_118.ADX", "SOUND2/BATTLE/SK_117.ADX", "SOUND2/EVENT/EVE_020.ADX", "SOUND2/EVENT/EVE_208.ADX", "SOUND2/EVENT/EVE_157.ADX",
         "SOUND2/EVENT/EVE_146.ADX", "SOUND2/EVENT/EVE_179.ADX", "SOUND2/EVENT/EVE_527.ADX", "SOUND2/EVENT/EVE_244.ADX", "SOUND2/EVENT/EVE_192.ADX")
VOICES = (("204003", 20), ("451001", 221), ("090002", 7), ("090001", 2))


# ---- the list

def header(data):
    """(seconds to the end or the loop end, whether it loops) of an ADX"""
    start, rate, total, version = struct.unpack_from(">H", data, 2)[0] + 4, *struct.unpack_from(">II", data, 8), data[18]
    table = 0x24 if version == 4 else 0x18
    flag, first, _, last = struct.unpack_from(">IIII", data, table) if start - 6 >= table + 20 else (0, 0, 0, 0)
    return (last / rate, True) if flag and last > first else (total / rate, False)


def stream_rows(iso):
    data, music = disc.cvm(iso, "DATA"), disc.cvm(iso, "BGM")

    def read(volume, path, member=None):
        at, size = volume.find(path)
        if member is not None:
            volume.fh.seek(at + 8 + 8 * member)
            place, size = struct.unpack("<II", volume.fh.read(8))
            at += place
        volume.fh.seek(at)
        return volume.fh.read(min(size, 0x800))
    streams = [("BGM/" + name, "sound ambience %s.ADX" % name, 4, read(music, name + ".ADX")) for name in BGM]
    streams += [(name[:-4], "sound file " + name.lower(), 3, read(data, name)) for name in FILES]
    streams += [("SOUND/V%s/%d" % (archive, number), "sound archive %d %d|sound voice %d" % (int(archive[:3]), int(archive[3:]), number), 2,
                 read(data, "SOUND/V%s.AFS" % archive, number)) for archive, number in VOICES]
    for name, start, channel, head in streams:
        seconds, loops = header(head)
        yield ["S:" + name, "stream", "journey", "%.1f" % (seconds + (PAST_LOOP if loops else 0.5)), "%s|%d" % (start, channel), ""]


def make_list(a):
    iso = disc.Disc(os.environ["P3VITA_ISO"])
    data, done, first, rows = disc.cvm(iso, "DATA"), set(a.done.read_text().split()) if a.done else set(), {}, []
    paths = {}
    disc._walk(data, *data.root, "", paths)

    def content(path):
        if path not in paths:
            return b"-"
        at, size = data.find(path)
        data.fh.seek(at)
        return data.fh.read(size)
    for row in sorted(sweep.read_list(a.list), key=lambda row: (row["id"] not in done, "unreferenced" in row["note"])):
        if row["kind"] != "event":
            continue
        unit = sweep.make_unit(row)
        start = next(s for s in unit.steps if s.startswith("event "))
        files = b"|".join(content("EVENT/%s0/%s.PM%d" % (row["id"][:3], row["id"], part)) for part in (1, 2))
        same = first.setdefault((hashlib.sha1(files).digest(), sweep.room(row)), row["id"])
        length = re.search(r"(\d+) frames", row["note"])
        skip = "already compared" if row["id"] in done else "the same script and timeline as " + same if same != row["id"] else ""
        rows.append([row["id"], "event", unit.book, "%.1f" % ((int(length[1]) if length else 1000) / FLIPS), re.sub(r" timeout=\d+| else=\S+", "", start), skip])
    for place, date, hour in ROOMS:
        room = "f%03d_%03d" % tuple(map(int, place.split("_")))
        rows.append(["R:%s@%s@%d" % (room, date.replace("/", "-"), hour), "room", "journey", "14.0",
                     "area %s date=%s time=%d" % (room, date, hour), ""])
    rows += stream_rows(iso)
    out = csv.writer(sys.stdout, delimiter="\t", lineterminator="\n")
    out.writerows([FIELDS] + rows)
    left = [row for row in rows if not row[-1]]
    print("%d units, %s; %.1f h of game time; left out: %s" % (len(left), dict(collections.Counter(r[1] for r in left)), sum(float(r[3]) for r in left) / 3600,
          dict(collections.Counter(r[-1].split(" as ")[0] for r in rows if r[-1]))), file=sys.stderr)
    return 0


# ---- routes

BATCH = 240                 # s of game time
LOADING = 8                 # s, for each unit
READING = 2.2               # an event lasts that much longer than its timeline: the text waits
START_FLIPS = 900           # the slowest start seen took 218
LONGEST_SCENE = 120, 6      # s, and for each second of the timeline
PAST_LOOP = 6               # s
AFTER_STOP = 1              # s
LIBRARY = HERE.parent / "p3/routes/lib"


def unit_steps(row):
    if row["kind"] == "stream":
        *loads, start, channel = row["start"].split("|")
        return [*loads, "log unit %s begins" % row["id"], start, "sleep %d" % (float(row["seconds"]) * FLIPS), "sound stop " + channel,
                "sleep %d" % (AFTER_STOP * FLIPS), "log unit %s done" % row["id"]]
    stuck = " else=%s_stuck" % row["id"]
    # A question that leads back to itself gets its next answer (pick): the first one alone would go round for ever.
    fixed, each = LONGEST_SCENE
    play = ["talk pick=0 idle=30 until event_over timeout=%d" % ((fixed + each * float(row["seconds"])) * FLIPS) + stuck]
    quiet_end = []
    if row["kind"] == "room":
        listen = ["sleep 150", *("hold %s 40" % way for way in ("up", "down", "left", "right")), "sleep 60"]
        play = ["talk idle=30 until control timeout=300 else=%s_heard" % row["id"], *listen]      # a room may open with a page of text
        # The Velvet Room, or a room whose own scene runs, gives no control: it is heard all the same, but nothing can start after it.
        quiet_end = ["label %s_heard" % row["id"], *listen, "log unit %s done" % row["id"], "sleep 9", "exit 5"]
    return [sweep.RANDOM, "log unit %s begins" % row["id"], "%s timeout=%d" % (row["start"], START_FLIPS) + stuck, *play, "log unit %s done" % row["id"], "goto %s_over" % row["id"],
            "label %s_stuck" % row["id"], "log unit %s failed" % row["id"], "sleep 9", "exit 5", *quiet_end, "label %s_over" % row["id"]]


def route(rows):
    save = "load_slot1_answer.route" if rows[0]["book"] == "answer" else "load_slot1_any.route"
    steps = ["include %s" % (LIBRARY / save), "sound stop 0", "sound stop 4", "sleep 60"]
    for i in range(cues.MARKS_BEFORE):
        steps += cues.play("mark/%d" % i, cues.MARK, cues.MARK_SECONDS * FLIPS)
    for row in rows:
        steps += unit_steps(row)
    return "\n".join(steps + ["include %s" % (LIBRARY / "sound_end.route"), ""])


def batches(rows, alone=()):
    """[rows] of each batch; the units in `alone` first, each by itself"""
    single, groups = [[row] for row in rows if row["id"] in alone], []
    for row in (row for row in rows if row["id"] not in alone):
        cost = float(row["seconds"]) * (READING if row["kind"] == "event" else 1) + LOADING
        kind = row["book"], row["kind"] == "stream"
        if not groups or groups[-1][0] != kind or groups[-1][1] + cost > BATCH:
            groups.append([kind, 0, []])
        groups[-1][1] += cost
        groups[-1][2].append(row)
    return single + [group for _, _, group in groups]


# ---- judging

def judge(folder, spoil=None):
    """({unit: Report} of the units that both sides played from begin to end, {unit: side} of those a side did not get through, the recordings)"""
    original, port = cmp.Original(folder / "original"), cmp.Port(folder / "port")
    if spoil:
        cmp.spoil(port, spoil)
    both, stuck = [{scene.name for scene in side.scenes if scene.end is None or scene.name in side.failed} for side in (original, port)], {}
    for unit in both[0] | both[1]:
        stuck[unit] = BOTH if unit in both[0] & both[1] else "original" if unit in both[0] else "port"
    calc = cmp.Arithmetic(original, port)
    if all(scene.name in stuck or scene.name.startswith("mark/") for scene in original.scenes):
        return {}, stuck, calc
    calc.tracks = cmp.Tracks(calc, os.environ["P3VITA_ISO"])
    cmp.calibrate(calc)
    reports = {}
    theirs = {scene.name: scene for scene in port.scenes}
    for scene in original.scenes:
        if not scene.name.startswith("mark/") and scene.name in theirs and scene.name not in stuck:
            reports[scene.name] = cmp.Report()
            cmp.compare_scene(calc, scene, theirs[scene.name], reports[scene.name])
    return reports, stuck, calc


def verdict(row, report, before):
    """`before`: the kinds of the faults of the first play, None in the first play. Only a fault that comes twice counts: tones, the disc and the pages of a
    talk fall differently each time."""
    twice = [fault for fault, kind in zip(report.faults, report.kinds) if before is None or kind in before]
    what = "ok" if not twice else AGAIN if before is None else "FAULT"
    text = " | ".join(twice) if twice or not before else "only once: " + ", ".join(dict.fromkeys(before + report.kinds))
    return {"verdict": what, "id": row["id"], "kind": row["kind"], "streams": report.streams, "judged": report.judged, "faults": text,
            "kinds": "|".join(dict.fromkeys(report.kinds)) if what == AGAIN else ""}


def file_name(unit):
    return unit.replace("/", "_").replace(":", "_")


def keep(out, unit, calc):
    """The recordings of a unit with a fault, a part of the batch each"""
    folder = out / "faults" / file_name(unit)
    if sum(f.stat().st_size for f in (out / "faults").rglob("*") if f.is_file()) > KEPT:
        return
    folder.mkdir(parents=True, exist_ok=True)
    for name, side in (("original", calc.o), ("port", calc.p)):
        scene = next(s for s in side.scenes if s.name == unit)
        with wave.open(str(folder / (name + ".wav")), "wb") as wav:
            wav.setnchannels(2)
            wav.setsampwidth(2)
            wav.setframerate(RATE)
            wav.writeframes(side.pcm[2 * max(scene.at - RATE, 0):2 * (scene.end + RATE)].tobytes())


# ---- the run

KEPT = 1 << 29
TRIES = 3
UNITS = "units.txt"
BOTH = "original and the port alike"


class Run:
    def __init__(self, a):
        self.out, self.keep_all, self.game, self.sessions = a.out.resolve(), a.keep, a.game, a.sessions
        self.unfinished = [file.parent for file in sorted(self.out.glob("batches/*/" + UNITS)) if any(file.parent.glob("*/finished"))]
        self.cards = {"journey": a.card, "answer": a.answer_card}
        self.table = self.out / "verdicts.tsv"
        self.rows = [row for row in cues.read_rows(a.list) if not row["skip"] and (not a.only or re.search(a.only, row["id"]))]
        table = cues.read_rows(self.table) if self.table.exists() else []
        self.done = {row["id"]: row for row in table if row["verdict"] != AGAIN}
        self.again = {row["id"]: row for row in table if row["verdict"] == AGAIN}
        self.tries = collections.Counter()
        self.places = queue.Queue()
        for i in range(a.sessions):
            root = self.out / ("root%d" % i)
            cues.make_root(Path(os.environ["P3VITA_PCSX2_ROOT"]), root)
            self.places.put((root, ":%d" % (a.display + i)))
        (self.out / "reports").mkdir(exist_ok=True)

    def left(self):
        return [row for row in self.rows if row["id"] not in self.done]

    def next_batches(self, flying):
        """[(folder, rows)] to start now, first what an earlier run left half recorded. Few at once: the recordings of a batch are 100 MB."""
        taken = {row["id"] for group, _ in flying.values() for row in group}
        rows = {row["id"]: row for row in self.left() if row["id"] not in taken}
        free, found = self.sessions - len(flying), []
        for folder in self.unfinished:
            group = [rows.get(unit) for unit in (folder / UNITS).read_text().split()]
            if all(group) and (folder / cues.ROUTE).read_text() == route(group) and len(found) < free:
                found.append((folder, group))
                for row in group:
                    del rows[row["id"]]
            elif folder not in flying and not self.keep_all:
                shutil.rmtree(folder)
        self.unfinished = []
        for group in batches(list(rows.values()), self.again)[:free - len(found)]:
            folder = self.out / "batches" / hashlib.sha1(route(group).encode()).hexdigest()[:10]
            shutil.rmtree(folder, ignore_errors=True)
            folder.mkdir(parents=True)
            (folder / cues.ROUTE).write_text(route(group))
            (folder / UNITS).write_text("\n".join(row["id"] for row in group) + "\n")
            found.append((folder, group))
        return found

    def side(self, folder, name, card):
        """(exit code, seconds) of one side of a batch"""
        if (folder / name / "finished").exists():
            return 0, float((folder / name / "finished").read_text())
        place = self.places.get()
        try:
            began = time.time()
            return cues.record(argparse.Namespace(card=card, game=self.game, fps=0), folder, name, *place), time.time() - began
        finally:
            self.places.put(place)

    def missed(self, row, why):
        self.tries[row["id"]] += 1
        if self.tries[row["id"]] >= TRIES or why.endswith(BOTH):      # the scene itself does not play: no freeze
            self.again.pop(row["id"], None)
            self.done[row["id"]] = dict.fromkeys(COLUMNS, "-") | {"verdict": "stuck", "id": row["id"], "kind": row["kind"], "faults": why}

    def settle(self, folder, group, results):
        """Verdicts for what the recordings of a batch hold"""
        try:
            reports, stuck, calc = judge(folder)
        except (SystemExit, OSError, ValueError, IndexError, disc.DiscError) as error:
            reports, stuck, calc = {}, {}, None
            print("%s: no verdict: %s" % (folder.name, error), flush=True)
        for row in group:
            unit = row["id"]
            if unit in reports:
                first = self.again.pop(unit, None)
                judged = verdict(row, reports[unit], first and first["kinds"].split("|"))
                (self.again if judged["verdict"] == AGAIN else self.done)[unit] = judged
                (self.out / "reports" / (file_name(unit) + ".txt")).write_text("\n".join(reports[unit].lines) + "\n")
                if judged["verdict"] == "FAULT":
                    keep(self.out, unit, calc)
            elif unit in stuck:
                self.missed(row, "does not end on the " + stuck[unit])
        if not reports and not stuck:
            self.missed(group[0], "no usable recording")
        cues.write_rows(self.table, COLUMNS, [*self.done.values(), *self.again.values()])
        if not self.keep_all:
            shutil.rmtree(folder, ignore_errors=True)
        print("%s: %d units, %d judged, %d with a fault, stuck: %s; original %.0f s (code %d), port %.0f s (code %d); %d of %d done" % (
              folder.name, len(group), len(reports), sum(bool(r.faults) for r in reports.values()), stuck or "none", results[0][1], results[0][0], results[1][1],
              results[1][0], len(self.rows) - len(self.left()), len(self.rows)), flush=True)


def run(a):
    job = Run(a)
    for number in (signal.SIGINT, signal.SIGTERM):
        signal.signal(number, cues.interrupted)
    with concurrent.futures.ThreadPoolExecutor(a.sessions) as pool:
        flying = {}         # {folder: (its rows, its two sides)}
        while True:
            for folder, group in job.next_batches(flying):
                flying[folder] = group, [pool.submit(job.side, folder, name, job.cards[group[0]["book"]]) for name in ("original", "port")]
            if not flying:
                break
            concurrent.futures.wait([side for _, sides in flying.values() for side in sides if not side.done()], return_when=concurrent.futures.FIRST_COMPLETED)
            for folder in [folder for folder, (_, sides) in flying.items() if all(side.done() for side in sides)]:
                group, sides = flying.pop(folder)
                job.settle(folder, group, [side.result() for side in sides])
    counts = collections.Counter(job.done[row["id"]]["verdict"] for row in job.rows)
    print("%s: %s" % (job.table, dict(counts)))
    return 0 if set(counts) == {"ok"} else 1


def compare_one(a):
    reports, stuck, _ = judge(a.batch, a.spoil)
    for report in reports.values():
        print("\n".join(report.lines))
    print("%d units, %d with a fault, stuck: %s" % (len(reports), sum(bool(r.faults) for r in reports.values()), stuck or "none"))
    return 1 if stuck or any(r.faults for r in reports.values()) else 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = p.add_subparsers(dest="command", required=True)
    c = commands.add_parser("list")
    c.add_argument("list", type=Path)
    c.add_argument("--done", type=Path, help="ids of units that need no comparison, with spaces or lines")
    c = commands.add_parser("run")
    c.add_argument("list", type=Path)
    c.add_argument("out", type=Path)
    c.add_argument("--card", type=Path, required=True)
    c.add_argument("--answer-card", type=Path, required=True, help="a save of The Answer")
    c.add_argument("--game", type=Path, required=True)
    c.add_argument("--sessions", type=int, default=2, help="games at once, both sides together")
    c.add_argument("--display", type=int, default=720, help="the first X display, one for each session")
    c.add_argument("--only", metavar="REGEX", help="these ids")
    c.add_argument("--keep", action="store_true", help="keep the recordings of every batch")
    c = commands.add_parser("compare")
    c.add_argument("batch", type=Path)
    c.add_argument("--spoil", metavar="WHAT")
    a = p.parse_args()
    sys.exit({"list": make_list, "run": run, "compare": compare_one}[a.command](a))


if __name__ == "__main__":
    main()
