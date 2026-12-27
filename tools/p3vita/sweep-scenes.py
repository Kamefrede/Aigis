#!/usr/bin/env python3
"""Take the same pictures of every event scene, area and movie on the PS2 original (PCSX2) and on the port (Vita3K), unattended.

    P3VITA_ISO=GAME.iso python3 tools/p3vita/sweep-list.py --kind event --kind area --kind movie > units.tsv
    P3VITA_ISO=GAME.iso python3 tools/p3vita/sweep-scenes.py units.tsv OUT --first --original 3 --port 2 \\
        --vpk GAME.vpk --pcsx2 PCSX2_ROOT --card SAVE --answer-card ANSWER_SAVE

    OUT/UNIT/SIDE/MOMENT-N.png   SIDE is original or port. Both are 640x360 with 256 colours, so a pair can be compared pixel by pixel
    OUT/UNIT/SIDE/status         one line, tab separated: done or failed, seconds, game frames, pictures, the reason of a failure
    OUT/not-pictured.tsv         the units left out by a rule, each with its reason

MOMENT is f0120 for frame 120 of an event. In an area it is stand (where the hero arrives), left and right (the camera turned with L1 and R2), or
busy (a scene of the area's own plays first). N counts neighbouring pictures: light, water and people move. In a movie it is p10_f0078: frame 78 by the
player's own count, at 10 % of its length. The status of a movie says which frame each picture shows, and what was played from the first frame to the last.

A run of an emulator plays a batch of units. When a unit fails, it is recorded and the next run starts after it. A failure in the middle of a batch
is tried once more at the head of its own run, as an earlier unit can be the cause. A unit with a status is not played again: delete the status, or
give --retry-failed. Some events leave a screen effect on that the scene after them in the story ends, and it would cover all later pictures. So a
hallway is pictured at the start of a run and after each event. When it has changed, the rest of the batch goes to a new run. Stop with Ctrl-C or SIGTERM: the emulators end, their roots are deleted, and the same command goes on later.

Dates and times come from the list. An event without a date plays on 5/11 (in The Answer on 3/31), at the hour that suits its place. Story flags,
party and ranks stay those of the save. The hot spring and the beach (BATHING_ROOMS) are pictured without people, in runs of their own: their events
are left out, and an area there that still starts a scene fails without a picture. P3VITA_VITA3K_SEED and VITA3K_APPRUN are read by vita3k-headless.sh.
"""
import argparse
import collections
import fcntl
import os
import re
import shutil
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROUTES = HERE.parent / "p3" / "routes"
SIDES = ("original", "port")
SIZE = "640x360"

ANSWER_MAJORS = {4, 5, 39, *range(41, 49), *range(71, 79)}   # as in sweep-list.py
DARK_HOUR_MAJORS = {*range(20, 29), 31, 32, *range(41, 49), *range(51, 59), *range(71, 79)}
GENERATED_MAJORS = {*range(21, 29), *range(41, 49)}
DORM_MAJOR, ANSWER_DORM_MAJOR = 7, 4
SEASON_DATES = {"3/1": "4/20", "4/27": "6/10", "9/23": "10/20", "12/4": "1/20"}   # a day inside each of sweep-list.py's SEASONS
BEACH_MAJOR, BEACH_DATE = 33, "7/20"   # the first day of the trip
TIME_ORDER = (5, 6, 4, 2, 8, 7, 1, 0, 3)
BEFORE_THE_CALENDAR = {"4/1", "4/2", "4/3", "4/4"}   # days of The Answer that the `date=` of input_script.c refuses
BATHING_ROOMS = {(14, 5): "hot spring", (33, 1): "beach, swimwear", (33, 2): "beach, swimwear", (33, 3): "beach, swimwear"}

START_FLIPS = 2500
BOOT_SECONDS = 240
FREE_BYTES = 1 << 30
# One fixed state for the game's visual generators: it only has to be the same on both sides.
RANDOM = """rng rp 2265b1f5 91b7584a d8f16adf cd613e30 c386bbc4 1027c4d1 414c343c 1e2feb89 7ed4d57b c2ce6f44 7311d8a3 78e51061 a6cecc1b 612e7696 c9e9c616 \
35bf992d 18072e8c 7ce42c82 0741c7a8 e4b06ce6 d5f4b3b2 63ca828d 6ec9d286 9b810e76 c324c985 c4647159 008a05a6 b2221a58 7204e52d 442e3d43 b8b6d8fe
rng rpj 3
rng rpk 0
rng eff 2265b1f5 91b7584a d8f16adf cd613e30
rngload"""
CHECK_AREA = "f007_004 date=5/11 time=4"    # a hallway without people or moving light
SPOILED = 0.08          # the hallway's difference from the start of the run, root mean square, 1 for black against white
MOST_UNITS_A_RUN = 50   # input_script.c keeps 512 `rng` lines, a unit has 8

Unit = collections.namedtuple("Unit", "id kind book empty steps seconds")   # empty: played with `people off`


# ---- the list

def read_list(path):
    with open(path) as f:
        columns = f.readline().rstrip("\n").split("\t")
        return [dict(zip(columns, line.rstrip("\n").split("\t"))) for line in f]


def room(row):
    if row["kind"] == "area":
        return tuple(int(n) for n in row["reach"].split(",")[:2])
    found = re.match(r"area (\d+),(\d+),", row["note"])
    return (int(found[1]), int(found[2])) if found else None


def left_out(row):
    """Why no picture is taken of this unit, or None."""
    if row["kind"] == "event" and room(row) in BATHING_ROOMS:
        return "left out on request: " + BATHING_ROOMS[room(row)]
    if row["differs"].startswith("piece"):
        return "a part of the generated floors of its block: it cannot be entered alone"
    if row["kind"] == "area" and room(row)[0] == 0:
        return "nothing leads to block 0, and the step `area` does not take it"
    if row["kind"] == "area" and room(row)[0] in GENERATED_MAJORS and room(row)[1] == 0:
        return "a generated floor: entered alone it has no rooms and stays black, so it needs a route through the dungeon"
    if row["kind"] == "movie" and row["reach"] == "-":
        return "no number of the movie table plays this file"
    if row["differs"].startswith("after the story flag"):
        return "its light needs a story flag, which no step can set"
    return None


def first_of_groups(rows):
    """One unit of each group, the most telling one: started by the game, with a light file of its own."""
    best = {}
    for row in rows:
        rank = ("unreferenced" in row["note"], "default light" in row["differs"])
        key = row["kind"], row["group"]
        if key not in best or rank < best[key][0]:
            best[key] = rank, row["id"]
    return {unit for _, unit in best.values()}


# ---- routes

def area_moment(row, major):
    """(date, time) from a text such as `t1-4 4/27-9/22; light=501`."""
    found = re.match(r"t([\d,t-]+)(?: (\d+/\d+)-)?", row["differs"])
    usual = BEACH_DATE if major == BEACH_MAJOR else "5/11"
    if not found:
        return usual, 8 if major in DARK_HOUR_MAJORS else 6
    times = set()
    for span in found[1].replace("t", "").split(","):
        low, _, high = span.partition("-")
        times.update(range(int(low), int(high or low) + 1))
    return SEASON_DATES.get(found[2], usual), next(t for t in TIME_ORDER if t in times)


def event_moment(row, major, answer):
    found = re.search(r"(\d+/\d+)(?: t(\d))?", row["differs"])
    suits = 8 if major in DARK_HOUR_MAJORS else 6 if major == DORM_MAJOR else 5
    if not found:
        return "3/31" if answer else "5/11", suits
    date = "3/31" if found[1] in BEFORE_THE_CALENDAR else found[1]
    return date, int(found[2]) if found[2] else suits


def event_frames(length):
    """The frames of an event to picture: clear of the fades at both ends, one more for each 200 frames, eight at most."""
    count = min(8, 2 + length // 200)
    first, last = min(max(40, length // 10), length // 3), max(length // 2, min(length * 85 // 100, length - 30))
    return sorted({first + (last - first) * i // (count - 1) for i in range(count)})


def series(unit, moment, count, every):
    return [step for n in range(count) for step in ("shot %s.%s-%d" % (unit, moment, n), "sleep %d" % every)]


def event_steps(row, major, answer):
    unit, number = row["id"], tuple(int(n) for n in row["reach"].split(","))
    date, hour = event_moment(row, major, answer)
    link = re.search(r"link (\d+) ", row["note"])
    length = int(re.search(r"(\d+) frames", row["note"])[1])
    steps = ["event E%03d_%03d date=%s time=%d link=%s timeout=%d else=%s_dead" % (*number, date, hour, link[1] if link else 255, START_FLIPS, unit), RANDOM]
    for frame in event_frames(length):
        steps += ["talk idle=30 until event_frame=%d or event_over timeout=6000 else=%s_dead" % (frame, unit),
                  "assert event_frame=%d else=%s_done" % (frame, unit), *series(unit, "f%04d" % frame, 2, 6)]
    steps.append("talk idle=30 until event_over timeout=9000 else=%s_dead" % unit)
    return steps, 180 + length // 8


def older_event_steps(row):
    """An event of the older file layout names no room and no length."""
    return event_steps(dict(row, note=row["note"] + "; 1000 frames"), 0, False)


def area_steps(row, major, minor):
    unit = row["id"]
    date, hour = area_moment(row, major)
    at = "at=0 " if major in DARK_HOUR_MAJORS or major == ANSWER_DORM_MAJOR else ""   # their origin has no floor, and marker 1 can start a boss
    if major == BEACH_MAJOR:
        at = "at=1 "   # the origin of 33,2 is on the way to the next area
    busy = [*series(unit, "busy", 1, 6), "talk idle=40 until control timeout=3000 else=%s_dead" % unit]
    silent = "silent " if (major, minor) in BATHING_ROOMS else ""
    if silent:
        busy = ["log unit %s failed the area starts a scene of its own" % unit, "exit 5"]
    return ["area f%03d_%03d %s%sdate=%s time=%d timeout=%d else=%s_dead" % (major, minor, at, silent, date, hour, START_FLIPS, unit), RANDOM,
            "wait control timeout=240 else=%s_busy" % unit, "goto %s_look" % unit,
            "label %s_busy" % unit, *busy,
            "label %s_look" % unit, "assert field=f%03d_%03d else=%s_left" % (major, minor, unit),
            "sleep 60", *series(unit, "stand", 3, 8),
            "hold l1 30", "sleep 20", *series(unit, "left", 2, 8),
            "hold r2 60", "sleep 20", *series(unit, "right", 2, 8),
            "goto %s_done" % unit,
            "label %s_left" % unit, "log unit %s failed the area sent the hero to another one" % unit, "goto %s_next" % unit], 180


def movie_frames(length):
    return {percent: length * percent // 100 for percent in (10, 30, 50, 70, 90)}


def movie_steps(row):
    unit, length = row["id"], int(re.search(r"(\d+) frames", row["note"])[1])
    limit = 1000 + 2 * length
    steps = ["movie %s timeout=%d else=%s_dead" % (row["reach"], START_FLIPS, unit)]
    for percent, frame in movie_frames(length).items():
        steps += ["wait movie_frame=%d or movie_over stable=1 timeout=%d else=%s_dead" % (frame - 1, limit, unit),   # the picture shows the next frame
                  "assert movie_frame=%d else=%s_done" % (frame - 1, unit), "shot %s.p%d_f%04d-0" % (unit, percent, frame)]
    steps.append("wait movie_over timeout=%d else=%s_dead" % (limit, unit))
    return steps, 240 + length // 5


def check_steps(name):
    return ["area %s timeout=%d else=%s_lost" % (CHECK_AREA, START_FLIPS, name), "wait control timeout=600 else=%s_lost" % name, "sleep 40",
            "shot check.%s" % name, "sleep 6", "log unit %s checked" % name, "goto %s_next" % name, "label %s_lost" % name, "exit 5", "label %s_next" % name]


def make_unit(row):
    unit, place = row["id"], room(row)
    answer = row["differs"].startswith("Answer") or place is not None and place[0] in ANSWER_MAJORS
    if row["kind"] == "area":
        steps, seconds = area_steps(row, *place)
    elif row["kind"] == "movie":
        steps, seconds = movie_steps(row)
    elif place is None:
        steps, seconds = older_event_steps(row)
    else:
        steps, seconds = event_steps(row, place[0], answer)
    steps = ["log unit %s begins" % unit, RANDOM, *steps,
             "label %s_done" % unit, "log unit %s done" % unit, "goto %s_check" % unit,
             "label %s_dead" % unit, "sleep 4", "shot %s.failed-0" % unit, "sleep 6", "log unit %s failed" % unit, "exit 5",
             "label %s_check" % unit, *(check_steps(unit) if row["kind"] in ("event", "movie") else ["label %s_next" % unit])]
    return Unit(unit, row["kind"], "answer" if answer else "journey", place in BATHING_ROOMS, steps, seconds)


def write_route(path, units):
    load = "load_slot1_answer.route" if units[0].book == "answer" else "load_slot1_any.route"
    lines = ["include %s" % (ROUTES / "lib" / load)]
    if units[0].empty:
        lines.append("people off")
    lines += check_steps("start")
    for unit in units:
        lines += unit.steps
    path.write_text("\n".join(lines + ["sleep 9", "exit 0", ""]))


# ---- emulators

def x_lock(display):
    return Path("/tmp/.X%d-lock" % display)


class Emulator:
    """One emulator root and the process group that runs in it."""

    def __init__(self, options, index):
        self.options, self.process = options, None
        self.root = options.work / ("%s-%d" % (self.side, index))
        self.display = options.display + index + (50 if self.side == "port" else 0)
        while x_lock(self.display).exists():   # somebody else's
            self.display += 100
        shutil.rmtree(self.root, ignore_errors=True)
        self.root.mkdir(parents=True)
        self.prepare()

    def spawn(self, command, env, output):
        with open(output, "wb") as out:
            self.process = subprocess.Popen([str(c) for c in command], env=dict(os.environ, P3VITA_DISPLAY=":%d" % self.display, **env),
                                            stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT, start_new_session=True)

    def kill(self):
        if self.process is None:
            return
        for sig, patience in ((signal.SIGTERM, 8), (signal.SIGKILL, 5)):   # Vita3K ignores SIGTERM
            try:
                os.killpg(self.process.pid, sig)
                self.process.wait(patience)
            except (ProcessLookupError, subprocess.TimeoutExpired):
                pass
        self.process.wait()
        self.process = None
        x_lock(self.display).unlink(missing_ok=True)   # a killed Xvfb leaves it

    def remove(self):
        self.kill()
        shutil.rmtree(self.root, ignore_errors=True)


class Original(Emulator):
    side = "original"

    def prepare(self):
        for part in ("app", "portable"):
            subprocess.run(["cp", "-r", "--preserve=mode,links", self.options.pcsx2 / part, self.root], check=True)
        subprocess.run(["chmod", "-R", "u+w", self.root], check=True)
        self.shots, self.log = self.root / "out", self.root / "play.log"

    def start(self, units):
        shutil.rmtree(self.shots, ignore_errors=True)
        self.shots.mkdir()
        write_route(self.root / "batch.route", units)
        self.spawn([sys.executable, HERE / "pcsx2/play.py", self.root / "batch.route", self.shots, "--card", self.options.cards[units[0].book],
                    "--wide", "--renderer", "software", "--no-states"], {"P3VITA_PCSX2_ROOT": str(self.root)}, self.log)


class Port(Emulator):
    side = "port"

    def prepare(self):
        self.env = {"P3VITA_VITA3K": str(self.root), "P3VITA_TITLE_ID": self.options.title_id}
        subprocess.run([HERE / "vita3k-headless.sh", "install", self.options.vpk], env=dict(os.environ, **self.env), check=True)
        seed = Path(os.environ.get("P3VITA_VITA3K_SEED", Path.home() / ".cache/p3vita/vita3k-seed"))
        compiler = "pref/ur0/data/libshacccg.suprx"
        (self.root / compiler).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(seed / compiler, self.root / compiler)
        self.data = self.root / "pref/ux0/data/Orpheus/Persona3FES"
        self.data.mkdir(parents=True, exist_ok=True)
        (self.data / "p3fes.iso").symlink_to(os.environ["P3VITA_ISO"])
        self.shots, self.log = self.data / "shots", self.data / "orpheus.log"

    def start(self, units):
        vita = "ux0:data/Orpheus/Persona3FES"
        for folder in (self.shots, self.data / "save", self.root / "session"):
            shutil.rmtree(folder, ignore_errors=True)
        self.log.unlink(missing_ok=True)
        self.shots.mkdir()
        shutil.copytree(self.options.cards[units[0].book], self.data / "save", copy_function=shutil.copyfile)
        write_route(self.root / "batch.route", units)
        subprocess.run([sys.executable, ROUTES / "flatten.py", self.root / "batch.route", self.data / "route.flat"], check=True)
        (self.data / "orpheus.ini").write_text("[game]\niso = %s/p3fes.iso\n" % vita)
        (self.data / "env.txt").write_text("\n".join((
            "P4PC_INPUT_SCRIPT=%s/route.flat" % vita, "P4PC_SAVE_DIR=%s/save" % vita, "P4PC_TURBO=2", "P4PC_ASPECT=16:9", "P4PC_TRAP_CONTINUE=1", *os.environ.get("P3VITA_SWEEP_ENV", "").split(),
            "P4PC_CAPTURE_PNG=%s/shots/shot_%%d.png" % vita, "")))
        self.spawn([HERE / "vita3k-headless.sh", "exit", "-t", "86400"], self.env, self.root / "harness.log")


# ---- the sweep

class Side:
    """The units one side still has to play."""

    def __init__(self, name, units, options):
        self.name, self.options, self.lock = name, options, threading.Lock()
        self.pending = collections.deque(u for u in units if not self.settled(u))
        self.again = collections.deque()
        self.total = len(self.pending)
        self.settled_now = 0

    def folder(self, unit):
        return self.options.out / unit.id / self.name

    def settled(self, unit):
        status = self.folder(unit) / "status"
        return status.exists() and not (self.options.retry_failed and status.read_text().startswith("failed"))

    def take(self):
        with self.lock:
            if not self.pending:
                return [self.again.popleft()] if self.again else []
            head = self.pending[0]
            batch = [u for u in self.pending if (u.book, u.empty) == (head.book, head.empty)][:self.options.batch]
            for unit in batch:
                self.pending.remove(unit)
            return batch

    def give_back(self, units):
        with self.lock:
            self.pending.extendleft(reversed(units))

    def try_again(self, unit):
        with self.lock:
            self.again.append(unit)

    def settle(self, unit, result, seconds, frames, reason):
        folder = self.folder(unit)
        pictures = len(list(folder.glob("*.png")))
        (folder / "status").write_text("%s\t%.1f\t%d\t%d\t%s\n" % (result, seconds, frames, pictures, reason))
        with self.lock:
            self.settled_now += 1
            print("%s %s %d/%d %s: %s, %.0f s, %d pictures %s" % (time.strftime("%H:%M:%S"), self.name, self.settled_now, self.total, unit.id, result,
                                                              seconds, pictures, reason), flush=True)


UNIT_LINE = re.compile(r"\[input_script\] log: flip=(\d+) unit (\S+) (begins|done|failed|checked)(.*)")
MOVIE_LINE = re.compile(r"\[input_script\] log: flip=\d+ (?:picture \S+\.(\w+)-\d+ shows movie (frame \d+)|movie \d+ over: (.*))")
ELSE_LINE = re.compile(r"\[input_script\] line \d+ (.*) -> else \S+: (.*)")


class Run:
    """One run of an emulator over a batch: follows its log, collects the pictures, settles the units."""

    def __init__(self, side, emulator, units, stop):
        self.side, self.emulator, self.stop = side, emulator, stop
        self.units = collections.OrderedDict((u.id, u) for u in units)
        self.head = units[0].id
        self.current, self.reason, self.last_line = None, "", ""
        self.movie = []
        self.changed, self.flip, self.read = time.time(), 0, 0
        self.spoiled = False

    def new_lines(self):
        if not self.emulator.log.exists():
            return []
        with open(self.emulator.log, "rb") as f:
            f.seek(self.read)
            data = f.read()
        whole = data[:data.rfind(b"\n") + 1]
        self.read += len(whole)
        return whole.decode(errors="replace").splitlines()

    def collect(self, unit):
        folder = self.side.folder(unit)
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True)
        for shot in sorted(self.emulator.shots.glob("shot_%s.*.png" % unit.id)):
            picture = folder / shot.name[len("shot_%s." % unit.id):]
            made = subprocess.run(["magick", shot, "-resize", SIZE + "!", "-dither", "None", "-colors", "256", "PNG8:%s" % picture], capture_output=True)
            if made.returncode != 0:
                picture.unlink(missing_ok=True)
            shot.unlink()

    def close(self, result, flip, reason):
        unit = self.units.pop(self.current)
        self.current = None
        seconds, self.changed = time.time() - self.changed, time.time()
        self.stop.wait(1)   # the last picture may still be on its way to the disk
        self.collect(unit)
        if result == "done" and not list(self.side.folder(unit).glob("*.png")):
            result, reason = "failed", "it ended before its first picture"
        if result == "failed" and unit.id != self.head:
            print("%s %s: failed, %s, once more later" % (self.side.name, unit.id, reason), flush=True)
            self.side.try_again(unit)
        else:
            self.side.settle(unit, result, seconds, flip - self.flip, reason)

    def looks_spoiled(self, name):
        self.stop.wait(1)
        start, now = (self.emulator.shots / ("shot_check.%s.png" % n) for n in ("start", name))
        made = subprocess.run(["magick", "compare", "-metric", "RMSE", start, now, "null:"], capture_output=True, text=True)
        found = re.search(r"\(([\d.e+-]+)\)", made.stderr)
        return not found or float(found[1]) > SPOILED

    def follow(self):
        for line in self.new_lines():
            if "INPUT_SCRIPT" in line or "play.py:" in line or "Error" in line:
                self.last_line = line.strip()[:200]
            if found := ELSE_LINE.search(line):
                self.reason = "%s (%s)" % (found[1], found[2])
            if found := MOVIE_LINE.search(line):
                self.movie.append(found[3] or "%s shows %s" % (found[1], found[2]))
            if not (found := UNIT_LINE.search(line)):
                continue
            flip, unit, what, text = int(found[1]), found[2], found[3], found[4].strip()
            if what == "begins":
                self.current, self.changed, self.flip, self.reason = unit, time.time(), flip, ""
                self.movie = []
            elif what == "checked":
                self.changed = time.time()
                if self.looks_spoiled(unit):
                    print("%s %s: it leaves the picture changed, the next unit gets a new run" % (self.side.name, unit), flush=True)
                    self.spoiled = True
                    return
            elif unit == self.current:
                self.close(what, flip, text or self.reason if what == "failed" else "; ".join(self.movie))

    def overdue(self):
        spent = time.time() - self.changed
        if self.current:
            limit = self.units[self.current].seconds
            return "no end within %d s" % limit if spent > limit else None
        return "the game did not reach its next unit" if spent > BOOT_SECONDS else None

    def play(self):
        """True when at least one unit was settled or tried."""
        count, late = len(self.units), None
        self.emulator.start(list(self.units.values()))
        while self.units and not late and not self.spoiled and not self.stop.is_set():
            ended = self.emulator.process.poll() is not None
            self.follow()
            if ended:
                break
            late = self.overdue()
            self.stop.wait(0.5)
        self.emulator.kill()
        if self.current and not self.stop.is_set():
            self.close("failed", self.flip, "%s: %s" % (late or "the game ended", self.reason or self.last_line))
        self.side.give_back(list(self.units.values()))
        return len(self.units) < count


def work(side, make, index, stop):
    emulator, idle_runs = None, 0
    try:
        while not stop.is_set() and (batch := side.take()):
            if shutil.disk_usage(side.options.out).free < FREE_BYTES:
                print("%s: less than 1 GB free, stopping" % side.name, file=sys.stderr)
                stop.set()
                break
            emulator = emulator or make(side.options, index)
            idle_runs = 0 if Run(side, emulator, batch, stop).play() else idle_runs + 1
            if idle_runs == 3 and not stop.is_set():
                kept = side.options.out / ("%s-%d-boot.log" % (side.name, index))
                if emulator.log.exists():
                    shutil.copyfile(emulator.log, kept)
                print("%s %d: three runs did not reach a unit, giving up: %s" % (side.name, index, kept), file=sys.stderr)
                break
    finally:
        if emulator:
            emulator.remove()


def options():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("list", type=Path)
    p.add_argument("out", type=Path)
    part = p.add_mutually_exclusive_group()
    part.add_argument("--first", action="store_true", help="one unit of each group")
    part.add_argument("--rest", action="store_true", help="all the others")
    part.add_argument("--only", help="these units, with commas, in this order")
    p.add_argument("--kind", choices=("event", "area", "movie"))
    p.add_argument("--original", type=int, default=0, metavar="N", help="PCSX2 runs at once")
    p.add_argument("--port", type=int, default=0, metavar="N", help="Vita3K runs at once")
    p.add_argument("--batch", type=int, default=20, help="units in one run (%(default)s)")
    p.add_argument("--card", type=Path, help="a save of The Journey (a directory with mc0)")
    p.add_argument("--answer-card", type=Path, help="a save of The Answer")
    p.add_argument("--vpk", type=Path)
    p.add_argument("--title-id", default="P3VT00001")
    p.add_argument("--pcsx2", type=Path, help="a directory with app/ and portable/, copied for each run")
    p.add_argument("--work", type=Path, help="where the emulator roots go, about 0.5 GB each (OUT/.work)")
    p.add_argument("--display", type=int, default=600, help="the first X display to use (%(default)s)")
    p.add_argument("--retry-failed", action="store_true")
    a = p.parse_args()
    a.out = a.out.resolve()
    a.work = (a.work or a.out / ".work").resolve()
    a.cards = {"journey": a.card, "answer": a.answer_card}
    if not 1 <= a.batch <= MOST_UNITS_A_RUN:
        p.error("--batch: 1 to %d" % MOST_UNITS_A_RUN)
    if a.original and not a.pcsx2 or a.port and not a.vpk:
        p.error("--original needs --pcsx2, and --port needs --vpk")
    if (a.original or a.port) and "P3VITA_ISO" not in os.environ:
        p.error("P3VITA_ISO is not set")
    return a


def choose(rows, a):
    """(the rows to play, [(id, reason)] of those left out)"""
    rows = [r for r in rows if r["kind"] in ((a.kind,) if a.kind else ("event", "area", "movie"))]
    out = [(r["id"], left_out(r)) for r in rows if left_out(r)]
    rows = [r for r in rows if not left_out(r)]
    if a.only:
        by_id = {r["id"]: r for r in rows}
        wanted = a.only.split(",")
        unknown = [u for u in wanted if u not in by_id]
        if unknown:
            raise SystemExit("not in the list, or left out: " + ", ".join(unknown))
        rows = [by_id[u] for u in wanted]
    elif a.first or a.rest:
        first = first_of_groups(rows)
        rows = [r for r in rows if (r["id"] in first) == a.first]
    return rows, out


def main():
    a = options()
    rows, out = choose(read_list(a.list), a)
    units = [make_unit(r) for r in rows]
    missing = sorted({u.book for u in units if not a.cards[u.book]})
    if (a.original or a.port) and missing:
        raise SystemExit("no save for: %s (--card, --answer-card)" % ", ".join(missing))
    a.out.mkdir(parents=True, exist_ok=True)
    lock = open(a.out / ".lock", "w")
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        raise SystemExit("another sweep writes to %s" % a.out)
    (a.out / "not-pictured.tsv").write_text("".join("%s\t%s\n" % row for row in out))

    stop, threads = threading.Event(), []
    for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, lambda *_: stop.set())
    for name, make, count in ((SIDES[0], Original, a.original), (SIDES[1], Port, a.port)):
        side = Side(name, units, a)
        print("%s: %d units, %d to play, %d left out" % (name, len(units), side.total, len(out)), flush=True)
        threads += [threading.Thread(target=work, args=(side, make, i, stop)) for i in range(count)]
    for thread in threads:
        thread.start()
    for thread in threads:
        while thread.is_alive():
            thread.join(1)
    sys.exit(1 if stop.is_set() else 0)


if __name__ == "__main__":
    main()
