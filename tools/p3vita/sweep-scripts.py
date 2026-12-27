#!/usr/bin/env python3
"""Run every script procedure of the game on the port, once with each of its answers, unattended, and report what goes wrong.

    P3VITA_ISO=GAME.iso python3 tools/p3vita/sweep-scripts.py OUT --game P3PC --card SAVE --answer-card ANSWER_SAVE [--covered LOG...] [--only ID,ID] [--count N]

    OUT/results.tsv     one line a procedure, the columns of COLUMNS; the last line of a procedure counts
    OUT/left-out.tsv    what is not run, each with its reason
    OUT/order.tsv       what is to come: the procedure, its rarest commands that no log has (with their number of users), its needs
    OUT/script.log      the lines of P4PC_SCRIPT_LOG, for script-coverage.py
    OUT/faults/ID/      of a procedure that went wrong: orpheus.log from its start, the picture at its end, the route of the run

ID is SCRIPT:PROCEDURE. A script with the name of an earlier one gets ~2, ~3. The result is one of

    done            it ended, and the picture after it is not black
    trap            the game reached a function that the port does not have
    crash           the game ended by itself
    hang            the procedure did not end, or no frame came for --hang seconds
    black           it ended on a black picture
    did not start   the note has the reason
    out of place    it went wrong, but it `needs` something this driver does not give, such as the person talked to: no proof of a fault. The note has what happened

A run of the game plays a batch of procedures. After a result other than done, the rest goes to a new run, as the game's state is unsure. When that
procedure was not the first of its run, it is tried once more as the first, and only that result counts.

A procedure is played up to three times: with the flags of the save, then with every flag it reads set, then with all of them cleared. The second and
the third time come only when it still has answers that nobody took, or commands that no log has. `next` says what is still to come.

Most telling first: the procedures with the rarest command that no log has, then those with answers left. The order is made again after each run. A
procedure that the logs of --covered have in full is left out. The same command goes on after a stop. --retry plays again what went wrong.

The driver enters the procedure's room, on the day its name gives, and starts it as a hit box does. Party, items and ranks are those of the save.
"""
import argparse
import collections
import fcntl
import importlib.util
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import threading
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROUTES = HERE.parent / "p3" / "routes"
sys.path.insert(0, str(HERE))
import playthrough  # noqa: E402


def tool(name):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), HERE / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


sweep_list, coverage, scenes = tool("sweep-list"), tool("script-coverage"), tool("sweep-scenes")

COLUMNS = ("id", "result", "next", "needs", "answers", "not_taken", "seconds", "note")
PASSES = ("save", "set", "clear")       # the flags a procedure reads
CMD_CHOOSE, CMD_IS_FLAG_SET, CMD_RUN, CMD_PLACE = 3, 7, 23, 312
FLAGS = 0x1600                          # as in input_script.c
FLAG_CALENDAR_BUSY = 5136               # set, it keeps the player from walking
LAST_OF_A_RUN = {148, 468, 480, 488, 499}       # a fight, the credits, the clear screen, a game over, the import of a save
NEEDS = {                               # what a command reads that only the real caller gives
    "a fight played to its end": {148, 450, 451},
    "a party member's task": {304, 305, 316},
    "the object touched": {226, 229, 230, 231, 232, 278, 361, 416},
    "the town map": {188, 189, 190, 191},
    "a Tartarus floor": {126, 296, *range(362, 369), 379, 471, 472},
}
MEMBER_SCRIPTS = {name + ".BF" for name in ("AEGIS", "AMADA", "ARAGAKI", "FUKA", "JUNPEI", "KOROMARU", "MITURU", "SANADA", "YUKARI")}
LOADED = {"FIELD.BF": "field", "NPCCOMU.BF": "npccomu", "SITEIBIEVENT.BF": "siteibievent"}      # the FILE of the step `script`
FIGHT_SCRIPTS = "AICALC"
BATHING_MAJOR, BATHING_ROOM = 33, (14, 5)
LOUNGE, ANSWER_LOUNGE = (7, 2), (4, 2)
BEFORE_KYOTO = 16                       # SCR_1N is the night of 11/17

START_FLIPS, STEP_FLIPS = 2500, 600
TALK_FLIPS, FIGHT_FLIPS = 6000, 20000
BOOT_SECONDS = 240
FREE_BYTES = 1 << 30
LOG_LINES = 20000

Unit = collections.namedtuple("Unit", "id script index room file date time book needs commands questions flags last debug")
# questions: {number: how many answers}. last: nothing can follow it in its run


# ---- the list

def reach(script, index, calls):
    """The procedure and all it can call."""
    found, todo = set(), [index]
    while todo:
        at = todo.pop()
        if at not in found:
            found.add(at)
            todo += script.jumps.get(at, ())
            todo += [c.args[0] for c in calls[at] if c.command == CMD_RUN and c.args[0] in range(len(script.procedures))]
    return found


def is_bathing(room):
    return room[0] == BATHING_MAJOR or room == BATHING_ROOM


def rooms_of(script):
    return sorted({(int(f[1:4]), int(f[5:8])) for f in script.files if re.match(r"F\d{3}_\d{3}\.", f)})


def place(script, procedure, needed=frozenset()):
    """(room, FILE of the step `script`). needed: the markers that the procedure puts someone on; the game reads through NULL in a room without them."""
    rooms = rooms_of(script)
    if not rooms:
        return LOUNGE if script.journey else ANSWER_LOUNGE, LOADED.get(script.name.split("#")[0]) or min(script.files).lower()
    named = re.match(r"f(\d{3})_(\d{3})", procedure)
    wanted = (int(named[1]), int(named[2])) if named else None
    entered = [r for r in rooms if r[1] != 0 and not is_bathing(r)] or rooms
    entered = [r for r in entered if needed <= script.markers.get(r, set())] or entered
    return wanted if wanted in rooms else entered[0], "room" if script.name.startswith("NS") else "area"


def real_date(month, day):
    return 1 <= month <= 12 and 1 <= day <= 30 - 2 * (month == 2)


def moment(procedure, room, answer):
    """(date, time) from a name such as SCR0407_YUKARI_01, SCR01004_YUKARI_25, SCR_5B_NPC006_01 or SCR_1N_NPC000_01."""
    major = room[0]
    hour = 8 if major in scenes.DARK_HOUR_MAJORS else 6 if major in (scenes.DORM_MAJOR, scenes.ANSWER_DORM_MAJOR) else 5
    if answer:
        return "3/31", hour
    if found := re.match(r"SCR(\d{4,5})_", procedure):
        digits = found[1]
        for month, day in ((int(digits[-4:-2]), int(digits[-2:])), (int(digits[:2]), int(digits[2:]))):
            if real_date(month, day):
                return "%d/%d" % (month, day), hour
    if found := re.match(r"SCR_(\d+)([AB])_", procedure):
        return "%s/%d" % (found[1], 8 if found[2] == "A" else 22), hour
    if found := re.match(r"SCR_(\d)N_", procedure):
        return "11/%d" % (BEFORE_KYOTO + int(found[1])), 6
    return "5/11", hour


def needs_of(script, procedure, room, commands):
    name = script.name.split("#")[0]
    needs = {need for need, group in NEEDS.items() if group & commands}
    if name in MEMBER_SCRIPTS:
        needs.add("a party member's task")
    if name.startswith("DUNGEONAT") or room[0] in scenes.GENERATED_MAJORS:
        needs.add("a Tartarus floor")
    if name == "NPCCOMU.BF" or procedure.startswith("npc_"):
        needs.add("the person talked to")
    return tuple(sorted(needs))


def bathing_events(game):
    found = set()
    for number, data in game.event_files().items():
        scene = sweep_list.scene(data)
        if scene and is_bathing((scene.major, scene.minor)):
            found.add(number)
    return found


def leads_to_bath(calls, events):
    for call in calls:
        if call.command in (sweep_list.CMD_EVENT, sweep_list.CMD_EVENT_LINK) and call.args[:2] in events:
            return True
        if call.command in (sweep_list.CMD_FIELD, sweep_list.CMD_FIELD_CLEAR) and None not in call.args[:2] and is_bathing(call.args[:2]):
            return True
    return False


def make_units(scripts, events):
    """(the procedures to play, [(id, reason)] of those left out)"""
    units, out, names = [], [], collections.Counter()
    for script in scripts:
        names[script.name] += 1
        label = script.name + ("~%d" % names[script.name] if names[script.name] > 1 else "")
        calls = collections.defaultdict(list)
        for call in script.calls:
            calls[call.procedure].append(call)
        for index, procedure in enumerate(script.procedures):
            unit = "%s:%s" % (label, procedure)
            if script.name.startswith(FIGHT_SCRIPTS):
                out.append((unit, "it runs only in a fight: use sweep-fights.py with P4PC_SCRIPT_LOG=1"))
                continue
            if script.procedures.index(procedure) != index:
                out.append((unit, "an earlier procedure of the script has the same name"))
                continue
            mine = [call for at in reach(script, index, calls) for call in calls[at]]
            room, file = place(script, procedure, {c.args[1] for c in mine if c.command == CMD_PLACE and c.args[1] is not None})
            if is_bathing(room) or leads_to_bath(mine, events):
                out.append((unit, "left out on request: bath or beach"))
                continue
            answer = room[0] in scenes.ANSWER_MAJORS or not script.journey
            commands = {call.command for call in mine}
            questions = {c.args[0]: script.answers[c.args[0]] for c in mine if c.command == CMD_CHOOSE and c.args[0] in script.answers}
            flags = sorted({c.args[0] for c in mine if c.command == CMD_IS_FLAG_SET and c.args[0] is not None and 0 <= c.args[0] < FLAGS} - {FLAG_CALENDAR_BUSY})
            units.append(Unit(unit, script.id, index, room, file, *moment(procedure, room, answer), "answer" if answer else "journey",
                              needs_of(script, procedure, room, commands), commands, questions, flags, bool(commands & LAST_OF_A_RUN),
                              procedure.lower().startswith(("debug", "test"))))
    return units, out


# ---- the order

def not_taken(unit, seen):
    return sorted((q, n) for q, count in unit.questions.items() for n in range(count) if n not in seen.answers.get((unit.script, q), ()))


def rank(unit, seen, uses):
    """Sorts what finds most to the front."""
    new = [uses[c] for c in unit.commands if c not in seen.done]
    untaken = len(not_taken(unit, seen))
    known = (unit.script, unit.index) in seen.entered
    return not (new or untaken), unit.debug, min(new, default=1 << 30), bool(unit.needs), -len(new), -untaken, known


def is_covered(unit, seen):
    return unit.commands <= seen.done and not not_taken(unit, seen) and (unit.script, unit.index) in seen.entered


# ---- routes

def unit_steps(unit, number, flags):
    """The steps of one procedure: a round for each answer. Its labels hold the number only, as names of procedures can repeat."""
    name, field = "u%d" % number, "f%03d_%03d" % unit.room
    at = "at=0 " if unit.room[0] in scenes.DARK_HOUR_MAJORS or unit.room[0] == scenes.ANSWER_DORM_MAJOR else ""     # as in sweep-scenes.py
    talk = FIGHT_FLIPS if unit.last else TALK_FLIPS
    steps = ["log unit %d begins" % number]
    for pick in range(max(unit.questions.values(), default=1)):
        steps += ["goto %s_go%d if control field=%s" % (name, pick, field)] if pick else []
        steps += ["area %s %sdate=%s time=%d timeout=%d else=%s_away" % (field, at, unit.date, unit.time, START_FLIPS, name),
                  "talk idle=40 until control timeout=3000 else=%s_away" % name, "label %s_go%d" % (name, pick)]
        steps += ["flag %d %d" % (flag, flags == "set") for flag in unit.flags] if flags != "save" else []
        steps += ["script %s %s timeout=%d else=%s_refused" % (unit.file, unit.id.split(":", 1)[1], STEP_FLIPS, name),
                  "log unit %d round %d" % (number, pick),
                  "talk pick=%d idle=60 until event_over stable=60 timeout=%d else=%s_menu%d" % (pick, talk, name, pick), "goto %s_over%d" % (name, pick),
                  "label %s_menu%d" % (name, pick), "log unit %d left with Circle" % number,
                  "spam circle every=30 until event_over timeout=1800 else=%s_stuck" % name, "label %s_over%d" % (name, pick)]
    return steps + ["shot %s" % name, "sleep 6", "log unit %d done" % number, "goto %s_next" % name,
                    "label %s_away" % name, "log unit %d did not start: its room was not entered" % number, "exit 5",
                    "label %s_refused" % name, "log unit %d did not start" % number, "exit 5",
                    "label %s_stuck" % name, "shot %s" % name, "sleep 6", "log unit %d hang" % number, "exit 5", "label %s_next" % name]


def write_route(path, batch, flags):
    load = "load_slot1_answer.route" if batch[0].book == "answer" else "load_slot1_any.route"
    # P4PC_TURBO=2 draws nothing before `measure`: a picture would be black
    lines = ["include %s" % (ROUTES / "lib" / load), "measure"]
    for number, unit in enumerate(batch):
        lines += unit_steps(unit, number, flags)
    path.write_text("\n".join(lines + ["exit 0", ""]))


# ---- the sweep

class Sweep:
    """What is still to play, and what is known. Several runs share it."""

    def __init__(self, units, options):
        self.options, self.lock = options, threading.Lock()
        self.uses = collections.Counter(command for unit in units for command in unit.commands)
        self.covered, self.seen = coverage.Coverage(), coverage.Coverage()
        self.log = options.out / "script.log"
        for path in coverage.log_files(options.covered):
            with open(path, errors="replace") as f:
                lines = [line for line in f if coverage.LINE.search(line)]
            self.covered.read(lines)
            self.seen.read(lines)
        if self.log.exists():
            with open(self.log, errors="replace") as f:
                self.seen.read(f)
        self.results = self.read_results()
        self.pending, self.first, self.settled = {}, [], 0
        for unit in units:
            old = self.results.get(unit.id)
            if old is None or options.retry and old["result"] != "done":
                self.pending[unit.id] = unit, "save"
            elif old["next"] != "-":
                self.pending[unit.id] = unit, old["next"]
        self.left = options.count or sys.maxsize

    def read_results(self):
        path = self.options.out / "results.tsv"
        if not path.exists():
            path.write_text("\t".join(COLUMNS) + "\n")
            return {}
        rows = [line.split("\t") for line in path.read_text().splitlines()[1:]]
        return {row[0]: dict(zip(COLUMNS, row)) for row in rows if len(row) == len(COLUMNS)}

    def order(self):
        return sorted(self.pending.values(), key=lambda p: rank(p[0], self.seen, self.uses))

    def take(self):
        """(procedures of one story, the state of their flags). One that waits for its second try goes first in its run."""
        with self.lock:
            again = next((i for i in self.first if i in self.pending), None)
            order = self.order()
            if again:
                self.first.remove(again)
                order.sort(key=lambda p: p[0].id != again)
            batch = []
            for unit, flags in order[:0] if self.left <= 0 else order:
                if (unit.book, flags) == (order[0][0].book, order[0][1]):
                    batch.append(unit)
                    if unit.last or len(batch) == min(self.options.batch, self.left):
                        break
            for unit in batch:
                del self.pending[unit.id]
            self.left -= len(batch)
            return batch, order[0][1] if batch else None

    def give_back(self, units, flags, first=False):
        with self.lock:
            self.left += len(units)
            self.pending.update((unit.id, (unit, flags)) for unit in units)
            if first:
                self.first += [unit.id for unit in units]

    def learn(self, lines):
        lines = [line for line in lines if coverage.LINE.search(line)]
        with self.lock:
            self.seen.read(lines)
            with open(self.log, "a") as f:
                f.writelines(line + "\n" for line in lines)

    def settle(self, unit, flags, result, seconds, note):
        with self.lock:
            untaken = not_taken(unit, self.seen)
            later = PASSES[PASSES.index(flags) + 1:]
            more = result == "done" and later and unit.flags and (untaken or unit.commands - self.seen.done)
            taken = [(q, self.seen.answers.get((unit.script, q))) for q in sorted(unit.questions)]
            row = (unit.id, result, later[0] if more else "-", ", ".join(unit.needs) or "-",
                   " ".join("%d:%s" % (q, ",".join(map(str, sorted(entries)))) for q, entries in taken if entries) or "-",
                   " ".join("%d:%d" % answer for answer in untaken) or "-", "%.1f" % seconds, "flags %s%s" % (flags, "; " + note if note else ""))
            with open(self.options.out / "results.tsv", "a") as f:
                f.write("\t".join(re.sub(r"[\t\r\n]", " ", part) for part in row) + "\n")
            if more:
                self.pending[unit.id] = unit, later[0]
            self.settled += 1
            print("%s %d %s: %s, %.0f s, %s" % (time.strftime("%H:%M:%S"), self.settled, unit.id, result, seconds, row[-1]), flush=True)


UNIT_LINE = re.compile(r"\[input_script\] log: flip=\d+ unit (\d+) (begins|round|done|did not start|hang|left with Circle)(.*)")
CRASH_LINE = re.compile(r"p4pc: +(CRASH signal \d+|instruction 0: .*)")
ELSE_LINE = re.compile(r"\[input_script\] line \d+ (.*) -> else \S+: ")


class Run:
    """One run of the game over a batch: follows its log and settles the procedures."""

    def __init__(self, sweep, batch, flags, index, stop):
        self.sweep, self.batch, self.flags, self.stop = sweep, batch, flags, stop
        self.options = sweep.options
        self.folder = self.options.out / (".run-%d" % index)
        self.display = self.options.display + index
        self.waiting = dict(enumerate(batch))
        self.current = None
        self.seen = coverage.Coverage()         # of this run alone
        self.lines = collections.deque(maxlen=LOG_LINES)
        self.trap = self.reason = self.crash = self.last_line = ""
        self.circle = False
        self.changed = self.moved = self.began = time.monotonic()
        self.read, self.finished = 0, False

    def start(self):
        shutil.rmtree(self.folder, ignore_errors=True)
        self.folder.mkdir(parents=True)
        write_route(self.folder / "batch.route", self.batch, self.flags)
        command = [self.options.runner, "-b", self.options.game, "-o", self.folder, "-r", self.folder / "batch.route", "-t", 86400, "-d", ":%d" % self.display,
                   "-s", self.options.cards[self.batch[0].book], "P4PC_SCRIPT_LOG=1", "P4PC_TURBO=2"]
        with open(self.folder / "runner.log", "w") as out:
            self.process = subprocess.Popen(list(map(str, command)), stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT, start_new_session=True)

    def new_lines(self):
        log = self.folder / "orpheus.log"
        if not log.exists():
            return []
        with open(log, "rb") as f:
            f.seek(self.read)
            data = f.read()
        whole = data[:data.rfind(b"\n") + 1]
        self.read += len(whole)
        return whole.decode(errors="replace").splitlines()

    def is_black(self, number):
        """None without a picture."""
        shot, until = self.folder / ("shot_u%d.png" % number), time.monotonic() + 5
        while time.monotonic() < until:
            try:
                return playthrough.brightest(shot, playthrough.DARK + 1) <= playthrough.DARK
            except (OSError, ValueError, IndexError, struct.error, zlib.error):      # it is still being written
                self.stop.wait(0.2)
        return None

    def close(self, result, note=""):
        """The current procedure has ended. Anything but done ends the run."""
        number, unit = self.current, self.waiting.pop(self.current)
        self.current = None
        seconds = time.monotonic() - self.began
        self.sweep.learn(self.lines)
        if self.trap:
            result, note = "trap", self.trap
        elif result == "done":
            black = self.is_black(number)
            if (unit.script, unit.index) not in self.seen.entered:
                result, note = "did not start", "the game has another version of this script here, or writes no script log"
            elif black:
                result, note = "black", "the picture after it is black"
            elif black is None:
                note = "no picture"
        if self.circle:
            note = "; ".join(filter(None, (note, "Cross did not end it")))
        self.finished = result != "done"
        if self.finished and unit is not self.batch[0]:
            print("%s: %s, %s; once more as the first of a run" % (unit.id, result, note), flush=True)
            self.sweep.give_back([unit], self.flags, first=True)
            return
        if self.finished:
            self.keep(unit, number)
        if unit.needs and result in ("trap", "crash", "hang", "black"):
            result, note = "out of place", "%s: %s" % (result, note)
        self.sweep.settle(unit, self.flags, result, seconds, note)

    def keep(self, unit, number):
        folder = self.options.out / "faults" / re.sub(r"[^\w.~#-]", "_", unit.id)
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True)
        (folder / "orpheus.log").write_text("\n".join(self.lines) + "\n")
        for name in ("batch.route", "shot_u%d.png" % number):
            if (self.folder / name).exists():
                shutil.copyfile(self.folder / name, folder / name)

    def feed(self, line):
        self.lines.append(line)
        self.seen.read([line])
        if found := playthrough.Watch.PERF.search(line):
            if int(found[1]):
                self.moved = time.monotonic()
        elif "p4pc: TRAP " in line:
            self.trap = self.trap or line.strip()
        elif found := CRASH_LINE.search(line):
            self.crash += found[1] + " "
        elif "INPUT_SCRIPT" in line or "Alignment fault" in line or line.startswith("p4pc: "):
            self.last_line = line.strip()
        elif found := ELSE_LINE.search(line):
            self.reason = found[1]
        if not (found := UNIT_LINE.search(line)):
            return
        number, what = int(found[1]), found[2]
        self.changed = self.moved = time.monotonic()
        if what == "begins":
            self.current, self.began = number, self.changed
            self.trap = self.reason = self.crash = self.last_line = ""
            self.circle = False
            self.lines.clear()
        elif what == "left with Circle":
            self.circle = True
        elif what == "done":
            self.close("done")
        elif what == "did not start":
            self.close("did not start", "; ".join(filter(None, (found[3].strip(": "), self.reason))))
        elif what == "hang":
            self.close("hang", "it waits for something: " + self.reason)

    def overdue(self):
        now = time.monotonic()
        if self.current is None:
            return "the save was not loaded" if now - self.changed > BOOT_SECONDS else None
        if now - self.moved > self.options.hang:
            return "no frame for %d s" % self.options.hang
        return "no end within %d s" % self.options.limit if now - self.changed > self.options.limit else None

    def play(self):
        """True when the game reached at least one procedure."""
        late = None
        self.start()
        try:
            while self.waiting and not (self.finished or late or self.stop.is_set()):
                ended = self.process.poll() is not None
                for line in self.new_lines():
                    if not self.finished:
                        self.feed(line)
                if ended:
                    break
                late = self.overdue()
                self.stop.wait(0.3)
        finally:
            playthrough.stop(self.process)
        if self.current is not None and not self.stop.is_set():
            self.close("hang" if late else "crash", late or "exit code %d; %s" % (self.process.returncode, self.crash.strip() or self.last_line))
        reached = len(self.waiting) < len(self.batch)
        self.sweep.give_back(list(self.waiting.values()), self.flags)
        return reached


def work(sweep, index, stop):
    idle = 0
    while not stop.is_set():
        if shutil.disk_usage(sweep.options.out).free < FREE_BYTES:
            print("less than 1 GB free, stopping", file=sys.stderr)
            stop.set()
            return
        batch, flags = sweep.take()
        if not batch:
            shutil.rmtree(sweep.options.out / (".run-%d" % index), ignore_errors=True)
            return
        run = Run(sweep, batch, flags, index, stop)
        idle = 0 if run.play() else idle + 1
        if idle == 3 and not stop.is_set():
            print("three runs did not reach a procedure, giving up: %s" % run.folder, file=sys.stderr)
            stop.set()


def parse(arguments=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("out", type=Path)
    p.add_argument("--game", type=Path, help="the p3pc of a Linux build. Without it, only the order is written")
    p.add_argument("--card", type=Path, help="a save of The Journey (a directory with mc0)")
    p.add_argument("--answer-card", type=Path, help="a save of The Answer")
    p.add_argument("--covered", type=Path, nargs="+", default=[], metavar="LOG", help="logs of other runs with P4PC_SCRIPT_LOG=1, or folders of them")
    p.add_argument("--only", help="these procedures, with commas")
    p.add_argument("--count", type=int, default=0, help="stop after this many results")
    p.add_argument("--batch", type=int, default=8, help="procedures in one run (%(default)s)")
    p.add_argument("--runs", type=int, default=1, help="games at once (%(default)s)")
    p.add_argument("--display", type=int, default=640, help="the first X display to use (%(default)s)")
    p.add_argument("--hang", type=int, default=60, help="seconds without a frame (%(default)s)")
    p.add_argument("--limit", type=int, default=600, help="seconds for one answer of a procedure (%(default)s)")
    p.add_argument("--retry", action="store_true", help="play again what is not done")
    p.add_argument("--runner", type=Path, default=HERE / "run-linux.sh", help=argparse.SUPPRESS)
    a = p.parse_args(arguments)
    a.out = a.out.resolve()
    a.game = a.game and a.game.resolve()
    a.cards = {"journey": a.card, "answer": a.answer_card}
    if a.batch < 1 or a.runs < 1:
        p.error("--batch and --runs start at 1")
    if a.game and not (a.card or a.answer_card):
        p.error("--game needs --card or --answer-card")
    return a


def write_order(path, sweep):
    lines = []
    for unit, _ in sweep.order():
        new = sorted(unit.commands - sweep.seen.done, key=lambda c: (sweep.uses[c], c))[:5]
        lines.append("%s\t%s\t%s\n" % (unit.id, " ".join("c%03d(%d)" % (c, sweep.uses[c]) for c in new) or "-", ", ".join(unit.needs) or "-"))
    path.write_text("".join(lines))


def sweep_all(units, out, a):
    a.out.mkdir(parents=True, exist_ok=True)
    lock = open(a.out / ".lock", "w")
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        raise SystemExit("another sweep writes to %s" % a.out)
    if a.only:
        by_id = {unit.id: unit for unit in units}
        wanted = a.only.split(",")
        if unknown := [i for i in wanted if i not in by_id]:
            raise SystemExit("not in the list, or left out: " + ", ".join(unknown))
        units = [by_id[i] for i in wanted]
    sweep = Sweep(units, a)
    for unit in units:
        if a.game and not a.cards[unit.book]:
            out.append((unit.id, "no save of this story: --card or --answer-card"))
            sweep.pending.pop(unit.id, None)
        elif not a.only and unit.id not in sweep.results and is_covered(unit, sweep.covered):
            out.append((unit.id, "the logs of --covered have it, with all its commands and answers"))
            del sweep.pending[unit.id]
    (a.out / "left-out.tsv").write_text("".join("%s\t%s\n" % row for row in out))
    write_order(a.out / "order.tsv", sweep)
    print("%d procedures to play, %d left out" % (len(sweep.pending), len(out)), flush=True)
    if not a.game:
        return 0
    stop = threading.Event()
    for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, lambda *_: stop.set())
    threads = [threading.Thread(target=work, args=(sweep, i, stop)) for i in range(a.runs)]
    for thread in threads:
        thread.start()
    for thread in threads:
        while thread.is_alive():
            thread.join(1)
    totals = collections.Counter(row["result"] for row in sweep.read_results().values())
    print("; ".join("%s: %d" % pair for pair in totals.most_common()), flush=True)
    return int(stop.is_set())


def main():
    a = parse()
    game = sweep_list.Game(os.environ["P3VITA_ISO"])
    return sweep_all(*make_units(game.scripts, bathing_events(game)), a)


if __name__ == "__main__":
    sys.exit(main())
