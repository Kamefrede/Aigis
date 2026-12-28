#!/usr/bin/env python3
"""Play every script procedure on the PS2 original (PCSX2) and on the port, and compare what each one leaves behind.

    P3VITA_ISO=GAME.iso python3 tools/p3vita/compare-scripts.py OUT play --game P3PC --pcsx2 ROOT --card SAVE --answer-card ANSWER_SAVE
    P3VITA_ISO=GAME.iso python3 tools/p3vita/compare-scripts.py OUT play --vpk VPK --card SAVE --answer-card ANSWER_SAVE
    python3 tools/p3vita/compare-scripts.py OUT compare

    OUT/port.jsonl, OUT/original.jsonl   one line a procedure: how each of its answers ended, the state it left, the commands it ran
    OUT/kept-SIDE-BOOK.txt               the state that each procedure starts from
    OUT/faults/ID/orpheus.log            the port's log of each round that crashed, from its beginning, with the route of its session
    OUT/faults/ID/vita3k.log             with --vpk: what Vita3K said of it, with the registers when it ended the game
    OUT/compared.tsv                     one line a procedure: the result, and each field that differs
    OUT/ignored.tsv                      the differences that count for nothing, each with its reason

A procedure is played once with each of its answers. Before each one the driver puts the save's state back, enters the procedure's room, seeds the random
numbers and starts it, all by the same steps on both sides (docs/input-scripts.md: `state`, `trace`). A round ends when the game gives the control back,
or when the script asks for another day, scene, floor, fight or film: it stands still there, and what it asks for never begins. At a shop, a save or a
status menu the driver presses nothing but Circle, so that it buys nothing.
The state is what the game's save holds (datBuildSaveImage), and the scripts' own variables.

The end of a round is `done`; `asks` (the script asked for a day, scene, floor, fight or film); `circle` (only Circle ended it); `hang` (nothing ended it); `refused` (the script did not start); `away` (its room was not
entered); `crash` (the game ended or stood still). The results of `compare`:

    same            both ended alike and left the same state after the same commands. Two hangs are the same
    end             they ended in different ways
    state           the state differs
    commands        only the commands differ: their order, their arguments or their number
    one side        only one side has played it so far

`play` goes on where it stopped: a side plays what its file does not have. `play --again` plays what `compare` found different once more, alone in its
session, and the new line counts.

With --vpk the port is the Vita build in Vita3K (run-vita3k.sh, with its environment), each session with a root and a display of its own. It writes port.jsonl
too, so it needs an OUT of its own. An original that has been played once serves every build: copy original.jsonl and kept-original-*.txt into OUT, and
`compare` says when the two sides did not start from the same state. Vita3K reads zero from an address that is not there and goes on, where a console ends
the game: the first such access of a round ends it as `crash`, and its line in the log is the note.

ROOT is as P3VITA_PCSX2_ROOT of tools/p3vita/pcsx2/play.py; each session gets a copy of its own made of hard links.
"""
import argparse
import collections
import fcntl
import importlib.util
import json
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
sys.path.insert(0, str(HERE))
import playthrough  # noqa: E402

SIDES = ("port", "original")
SEED = 77
AREA_FLIPS, CONTROL_FLIPS, START_FLIPS = 2500, 1500, 300
CIRCLE_EVERY, CIRCLE_PRESSES = 30, 12     # the same number of presses on both sides, however long the menu loads
QUIET_FLIPS = 45            # a script can end some flips before the scene it asked for begins
BOOT_SECONDS = 150
SILENT_SECONDS = {"port": 150, "vita": 400, "original": 400}      # the original needs up to 200 s for the flips of a hang when all sessions are busy
FREE_BYTES = 1 << 30
ADDRESSES = range(0x100000, 0x4000000)      # a number like this is a place in memory, not the same on both sides


def tool(name):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), HERE / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


# ---- routes

BOSS_FLOORS = (*range(51, 59), *range(71, 79))      # K_Scene_IsBossFloor


def leave_steps(sweep, unit, name):
    """A boss floor that is entered from itself registers the model of its Access Point twice: the second one is NULL, which only the PS2 can read."""
    if unit.room[0] not in BOSS_FLOORS:
        return []
    lounge = sweep.ANSWER_LOUNGE if unit.book == "answer" else sweep.LOUNGE
    return ["area f%03d_%03d date=%s time=6 timeout=%d else=%s_away" % (*lounge, unit.date, AREA_FLIPS, name),
            "talk idle=40 until control timeout=%d else=%s_away" % (CONTROL_FLIPS, name)]


def round_steps(sweep, unit, number, pick, options):
    name, tag = "u%d_%d" % (number, pick), "%d.%d" % (number, pick)
    dark = unit.room[0] in sweep.scenes.DARK_HOUR_MAJORS or unit.room[0] == sweep.scenes.ANSWER_DORM_MAJOR
    steps = ["label %s" % name, "log round %s begins" % tag, "trace 0", "state back", *leave_steps(sweep, unit, name),
             "area f%03d_%03d %sdate=%s time=%d timeout=%d else=%s_away" % (*unit.room, "at=0 " if dark else "", unit.date, unit.time, AREA_FLIPS, name),
             "talk idle=40 until control timeout=%d else=%s_away" % (CONTROL_FLIPS, name)]
    steps += ["flag %d %d" % (flag, options.flags == "set") for flag in unit.flags] if options.flags != "save" else []
    steps += ["trace %d" % SEED,
              "script %s %s timeout=%d else=%s_refused" % (unit.file, unit.id.split(":", 1)[1], START_FLIPS, name),
              "talk pick=%d idle=60 until script_stops=%d timeout=%d else=%s_menu" % (pick, QUIET_FLIPS, options.flips, name),
              "goto %s_menu if script_waits" % name]
    steps += ["poke %s %s" % tuple(options.spoil.split("="))] if options.spoil else []
    ends = lambda how: ["trace 0", "state write %s" % tag, "log round %s %s" % (tag, how)]
    steps += ends("done") + ["goto %s_next" % name, "label %s_menu" % name,
              "spam circle every=%d until script_over=%d timeout=%d else=%s_stuck" % (CIRCLE_EVERY, QUIET_FLIPS, CIRCLE_EVERY * CIRCLE_PRESSES, name)]
    steps += ends("circle") + ["goto %s_next" % name, "label %s_stuck" % name] + ends("hang") + ["exit 5"]
    steps += ["label %s_away" % name, "log round %s away" % tag, "exit 5"]
    return steps + ["label %s_refused" % name] + ends("refused") + ["label %s_next" % name]


def write_route(path, sweep, side, batch, options):
    load = "load_slot1_answer.route" if batch[0].book == "answer" else "load_slot1_any.route"
    lines = ["include %s" % (ROUTES / "lib" / load)] if side == "port" else []      # the original starts from a savestate of the same moment
    lines += ["wait control timeout=3000", "state keep"]
    for number, unit in enumerate(batch):
        for pick in range(max(unit.questions.values(), default=1)):
            lines += round_steps(sweep, unit, number, pick, options)
    path.write_text("\n".join(lines + ["exit 0", ""]))


# ---- play

ROUND = re.compile(r"\[input_script\] log: flip=(\d+) round (\d+)\.(\d+) (\w+)")
ASKS = re.compile(r"\[script\] asks (\d+)$")
STANDS = re.compile(r"\[script\] stands at (\d+)$")
STATE = re.compile(r"\[state\] (\S+) (\w+)(?: ([0-9a-f]+) ([0-9a-f]+))?$")
RAN = re.compile(r"\[script\] ran (.*)$")
TRAP = re.compile(r"p4pc: TRAP (.*)$")
VITA_FAULT = re.compile(r"Invalid \w+ at 0x.*|Alignment fault at PC .*|PC is 0x.*|Unhandled access to .*|Unimplemented instruction at .*")
VITA_LOG_LINES = 200


class Side:
    """What one side has still to play."""

    def __init__(self, name, units, options, wanted):
        self.name, self.options, self.lock = name, options, threading.Lock()
        self.path = options.out / (name + ".jsonl")
        done = read_results(self.path) if wanted is None else {}
        self.pending = collections.deque(u for u in units if u.id not in done and (wanted is None or u.id in wanted))
        self.total, self.settled, self.began = len(self.pending), 0, time.monotonic()

    def take(self):
        with self.lock:
            batch = []
            while self.pending and len(batch) < self.options.batch and (not batch or self.pending[0].book == batch[0].book):
                batch.append(self.pending.popleft())
                if batch[-1].last:
                    break
            return batch

    def give_back(self, units):
        with self.lock:
            self.pending.extendleft(reversed(units))

    def settle(self, unit, rounds, seconds):
        row = {"id": unit.id, "book": unit.book, "flags": self.options.flags, "seconds": round(seconds, 1), "rounds": rounds}
        with self.lock:
            with open(self.path, "a") as f:
                f.write(json.dumps(row, separators=(",", ":")) + "\n")
            self.settled += 1
            pace = (time.monotonic() - self.began) / self.settled
            print("%s %s %d of %d, %.1f s each: %s: %s" % (time.strftime("%H:%M:%S"), self.name, self.settled, self.total, pace, unit.id,
                                                          " ".join(r["end"] for r in rounds)), flush=True)


class Session:
    """One run of the game over a batch."""

    def __init__(self, sweep, side, index, batch, stop):
        self.sweep, self.side, self.batch, self.stop, self.options = sweep, side, batch, stop, side.options
        self.index = index
        self.folder = self.options.out / (".%s-%d" % (side.name, index))
        self.vita = side.name == "port" and self.options.vpk
        self.silent_seconds = SILENT_SECONDS["vita" if self.vita else side.name]
        self.emulator_log, self.emulator_rest, self.emulator_lines, self.fault = None, "", collections.deque(maxlen=VITA_LOG_LINES), None
        self.read, self.kept, self.lines = 0, [], []
        self.waiting = dict(enumerate(batch))
        self.rounds, self.round, self.settled = [], None, 0
        self.heard = self.unit_began = time.monotonic()

    def start(self):
        shutil.rmtree(self.folder / "out", ignore_errors=True)
        (self.folder / "out").mkdir(parents=True)
        route, book = self.folder / "batch.route", self.batch[0].book
        write_route(route, self.sweep, self.side.name, self.batch, self.options)
        self.log = self.folder / "out" / "orpheus.log"
        env = dict(os.environ)
        if self.side.name == "port":
            display = ":%d" % (self.options.display + self.index)
            if self.vita:
                root = self.folder / "vita3k"
                shutil.rmtree(root / "session", ignore_errors=True)
                env.update(P3VITA_VITA3K=str(root), P3VITA_VBLANK_RATE="240")
            command = [HERE / ("run-vita3k.sh" if self.vita else "run-linux.sh"), "-b", self.options.vpk or self.options.game, "-o", self.folder / "out", "-r", route,
                       "-t", 86400, "-d", display, "-s", self.options.cards[book], "P4PC_TURBO=2", "P4PC_INPUT_STATE_LOG=0", *(["P3VITA_DIAG="] if self.vita else [])]
            out = open(self.folder / "runner.log", "w")
        else:
            env.update(P3VITA_PCSX2_ROOT=str(own_root(self.options, self.folder)), P3VITA_DISPLAY=":%d" % (self.options.display + 40 + self.index))
            command = [sys.executable, HERE / "pcsx2/play.py", route, self.folder / "out", "--state", self.options.out / ("start-%s.p2s" % book),
                       "--card", self.options.cards[book],
                       "--scripts", "--no-states", "--renderer", "null"]
            out = open(self.log, "w")
        with out:
            self.process = subprocess.Popen(list(map(str, command)), stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT, env=env, start_new_session=True)

    def new_lines(self):
        if not self.log.exists():
            return []
        with open(self.log, "rb") as f:
            f.seek(self.read)
            data = f.read()
        whole = data[:data.rfind(b"\n") + 1]
        self.read += len(whole)
        return whole.decode(errors="replace").splitlines()

    def follow_emulator(self):
        """Vita3K's log is deleted with the session, so it stays open."""
        if self.emulator_log is None:
            path = self.folder / "vita3k/session/vita3k.log"
            if not path.exists():
                return
            self.emulator_log = open(path, errors="replace")
        *whole, self.emulator_rest = (self.emulator_rest + self.emulator_log.read()).split("\n")
        for line in whole:
            self.emulator_lines.append(line)
            if self.fault is None and (found := VITA_FAULT.search(line)):
                self.fault = found[0]

    def keep_fault(self, unit):
        """The next session overwrites its log."""
        folder = self.options.out / "faults" / re.sub(r"[^\w.~#-]", "_", unit.id)
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "orpheus.log").write_text("\n".join(self.lines) + "\n")
        shutil.copyfile(self.folder / "batch.route", folder / "batch.route")
        if self.vita:
            (folder / "vita3k.log").write_text("\n".join(self.emulator_lines) + "\n")

    def feed(self, line):
        self.lines.append(line)
        if found := STATE.search(line):
            tag, part, offset, data = found.groups()
            if tag == "kept":
                self.kept.append(line[line.index("kept"):])
            elif self.round and offset:
                self.round["state"].append([part, int(offset, 16), data])
        elif (found := RAN.search(line)) and self.round:
            self.round["ran"].append(found[1])
        elif (found := ASKS.search(line)) and self.round:
            self.round["asks"] = int(found[1])
        elif (found := STANDS.search(line)) and self.round:
            self.round["stands"] = int(found[1])
        elif (found := TRAP.search(line)) and self.round:
            self.round.setdefault("trap", found[1])
        elif "INPUT_SCRIPT FAIL" in line and self.round:
            self.round["fail"] = line.strip()
        elif found := ROUND.search(line):
            self.heard = time.monotonic()
            flip, number, pick, what = int(found[1]), int(found[2]), int(found[3]), found[4]
            if what == "begins":
                if self.kept:
                    (self.options.out / ("kept-%s-%s.txt" % (self.side.name, self.batch[0].book))).write_text("\n".join(self.kept) + "\n")
                    self.kept = []
                if number not in self.waiting:
                    raise SystemExit("a round of a procedure that has ended")
                if pick == 0:
                    self.settle_before(number)
                    self.rounds, self.unit_began = [], self.heard
                self.lines = [line]
                self.round = {"pick": pick, "end": "crash", "flips": flip, "state": [], "ran": []}
            else:
                self.end_round(what, flip)

    def end_round(self, what, flip=None):
        self.round["end"] = "asks" if what == "done" and "asks" in self.round else what
        self.round["flips"] = flip - self.round["flips"] if flip is not None else 0
        self.rounds.append(self.round)
        self.round = None

    def settle_before(self, number):
        for earlier in [n for n in self.waiting if n < number]:
            self.close(earlier)

    def close(self, number):
        self.side.settle(self.waiting.pop(number), self.rounds, time.monotonic() - self.unit_began)
        self.rounds = []
        self.settled += 1

    def play(self):
        """True when it got somewhere."""
        self.start()
        silent = False
        try:
            while not self.stop.is_set() and not silent:
                ended = self.process.poll() is not None
                if self.vita:
                    self.follow_emulator()
                if not (self.fault and self.round):     # the round that ran when the emulator spoke, not one that began since
                    for line in self.new_lines():
                        self.feed(line)
                if ended or self.fault:
                    break
                silent = time.monotonic() - self.heard > (self.silent_seconds if self.round or self.settled else BOOT_SECONDS)
                self.stop.wait(0.2)
        finally:
            playthrough.stop(self.process)
        if not self.stop.is_set() and (self.round or self.rounds):
            if self.round:
                self.lines += self.new_lines()
                if self.side.name == "port":
                    self.keep_fault(self.waiting[min(self.waiting)])
                self.end_round("crash")
                self.rounds[-1]["note"] = self.fault or ("no answer for %d s" % self.silent_seconds if silent else "exit code %s" % self.process.returncode)
            self.close(min(self.waiting))      # after a hang or a crash, its other answers are not played: the end is what counts
        elif self.fault:
            print("%s: outside of a procedure: %s" % (self.side.name, self.fault), file=sys.stderr, flush=True)
        self.side.give_back(list(self.waiting.values()))
        return self.settled > 0


def own_root(options, folder):
    """PCSX2 writes beside its program, so each session has a tree of its own, of hard links where the disk allows them."""
    root = folder / "pcsx2"
    if not root.exists():
        root.mkdir(parents=True)
        source = Path(options.pcsx2).resolve()
        if subprocess.run(["cp", "-al", source / "app", root], stderr=subprocess.DEVNULL).returncode != 0:
            shutil.rmtree(root / "app", ignore_errors=True)
            subprocess.run(["cp", "-a", source / "app", root], check=True)
        (root / "portable").symlink_to(source / "portable")
    return root


def make_state(options, book):
    """The savestate that the original's sessions of this story start from: the save, loaded."""
    state = options.out / ("start-%s.p2s" % book)
    if state.exists():
        return
    folder = options.out / ".original-0"
    out = folder / "start"
    env = dict(os.environ, ROUTE_PARAMS="BOOK=%s" % book[0], P3VITA_PCSX2_ROOT=str(own_root(options, folder)), P3VITA_DISPLAY=":%d" % (options.display + 40))
    out.mkdir(parents=True, exist_ok=True)
    with open(out / "log", "w") as log:
        subprocess.run([sys.executable, HERE / "pcsx2/play.py", ROUTES / "sweep-start.route", out, "--card", options.cards[book], "--scripts"],
                       env=env, stdout=log, stderr=subprocess.STDOUT, timeout=300)
    if not (out / "start.p2s").exists():
        raise SystemExit("the original did not load the save: %s" % (out / "log"))
    shutil.move(out / "start.p2s", state)


def work(sweep, side, index, stop):
    idle = 0
    while not stop.is_set() and (batch := side.take()):
        if shutil.disk_usage(side.options.out).free < FREE_BYTES:
            print("less than 1 GB free, stopping", file=sys.stderr)
            stop.set()
            return
        session = Session(sweep, side, index, batch, stop)
        idle = 0 if session.play() else idle + 1
        if idle == 3 and not stop.is_set():
            print("three sessions reached no procedure, giving up: %s" % session.folder, file=sys.stderr)
            stop.set()


def play(options):
    sweep = tool("sweep-scripts")
    options.out.mkdir(parents=True, exist_ok=True)
    lock = open(options.out / ".lock", "w")
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        raise SystemExit("another run writes to %s" % options.out)
    game = sweep.sweep_list.Game(os.environ["P3VITA_ISO"])
    units, out = sweep.make_units(game.scripts, sweep.bathing_events(game))
    (options.out / "left-out.tsv").write_text("".join("%s\t%s\n" % row for row in out))
    if options.only:
        wanted = options.only.split(",")
        by_id = {u.id: u for u in units}
        if unknown := [i for i in wanted if i not in by_id]:
            raise SystemExit("not in the list, or left out: " + ", ".join(unknown))
        units = [by_id[i] for i in wanted]
    units = sorted((u for u in units if options.cards[u.book]), key=lambda u: (u.book, u.last))
    if options.count:
        units = units[:options.count]
    again = {row[0] for row in compared(options.out)[0] if row[1] not in ("same", "one side")} if options.again else None
    if options.again:
        options.batch = 1
    stop = threading.Event()
    for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, lambda *_: stop.set())
    threads = []
    for name, sessions in (("port", options.port_sessions if options.game or options.vpk else 0), ("original", options.original_sessions if options.pcsx2 else 0)):
        if not sessions:
            continue
        side = Side(name, units, options, again)
        print("%s: %d procedures to play in %d sessions" % (name, side.total, sessions), flush=True)
        if name == "original":
            for book in sorted({u.book for u in side.pending}):
                make_state(options, book)
            side.began = time.monotonic()
        threads += [threading.Thread(target=work, args=(sweep, side, i, stop)) for i in range(sessions)]
    for thread in threads:
        thread.start()
    for thread in threads:
        while thread.is_alive():
            thread.join(1)
    return int(stop.is_set())


# ---- compare

PC_NAMES = {0: "unused", 1: "unused", 2: "Yukari", 3: "Aigis", 4: "Mitsuru", 5: "Junpei", 6: "Fuuka", 7: "Akihiko", 8: "Ken", 9: "Shinjiro or Metis", 10: "Koromaru", 11: "member 11"}
GAME, GLOBAL, MORE, PC_SIZE = 0x833948, 0x836200, 0x83679C, 0x364
LINK, PLAY_TIME = 0x836274, 47
EQUIPMENT = ((0, 2, "id"), (2, 2, None), (4, 4, "type"), (8, 1, "rank"), (9, 1, "effect"), (10, 2, "attack"), (12, 2, "accuracy"), (14, 2, "defence"), (16, 2, "evasion"), (18, 2, None))
UNIT = ((0, 2, "flags"), (2, 2, "id"), (4, 2, "second id"), (6, 1, "level"), (7, 1, None), (8, 2, "HP"), (10, 2, "SP"), (12, 4, "ailment"), (16, 1, "tactic"), (17, 3, None),
        (20, 4, "buffs"), (24, 4, "buffs to clear"), (28, 13, "buff levels"), (41, 15, "buff turns"), (56, 2, "last passive skill"), (58, 2, None))
STATS = ((0, 2, "Academics"), (2, 2, "Charm"), (4, 2, "Courage"))
HEALTH = ((0, 2, "condition"), (2, 2, "fatigue"), (4, 2, "fatigue before Tartarus"), (6, 2, None))
LINKS = ((0x2, 1, "rank"), (0x20, 4, "points"), (0x98, 1, "progress"), (0xb6, 2, "day last met"), (0xf2, 2, "days to reverse"), (0x12e, 2, "date"), (0x16a, 2, "counter"),
         (0x1a6, 2, "status"), (0x4c0, 1, "month last met"), (0x4de, 1, "day of the month last met"))


def table():
    """[(first address, bytes of one, count, name with %d, first number)] of the state, the narrow ones first. No name: bytes that nothing uses."""
    rows = []
    add = lambda at, size, name, count=1, first=0, step=None: rows.append((at, size, count, name, first, step or size))
    group = lambda at, parts, name: [add(at + o, s, n and "%s: %s" % (name, n)) for o, s, n in parts]
    for pc in range(2, 12):
        at, who = GAME + PC_SIZE * pc, PC_NAMES[pc]
        add(at, 4, "%s: first word" % who)
        group(at + 4, UNIT, who)
        group(at + 0x40, STATS, who)
        group(at + 0x4c, HEALTH, who)
        for slot, kind in enumerate(("weapon", "armour", "footwear", "accessory")):
            add(at + 0x54 + 2 * slot, 2, "%s: index of the %s" % (who, kind))
            group(at + 0x5c + 0x14 * slot, EQUIPMENT, "%s: %s" % (who, kind))
            group(at + 0x130 + 0x14 * slot, EQUIPMENT, "%s: saved %s" % (who, kind))
        add(at + 0xac, 4, "%s: carried item %%d (number and count)" % who, 12)
        add(at + 0xdc, 0x34, "%s: Persona" % who)
        add(at + 0x110, 4, "%s: equipment flags %%d" % who, 8)
        add(at + 0x180, 0x14, "%s: other equipment %%d" % who, 20)
        add(at + 0x310, 4, "%s: gear count %%d (number and count)" % who, 20)
        add(at + 0x360, 4, "%s: level of the preset gear" % who)
    add(0x833BB0, 0x70, "name")
    add(0x833C20, 0x258, "names given")
    add(0x833E78, 0x14, "shared gear %d", 20)
    add(GLOBAL, 0x24, "hero: name")
    group(GLOBAL + 0x24, UNIT, "hero")
    group(GLOBAL + 0x60, STATS, "hero")
    add(GLOBAL + 0x68, 4, "hero: experience")
    group(GLOBAL + 0x6c, HEALTH, "hero")
    add(LINK, 2, "active social link")
    for offset, size, name in LINKS:
        add(LINK + offset, size, "social link %%d: %s" % name, 30)
    add(LINK + 0x1e4, 0x38, "pending link event")
    add(LINK + 0x21c, 6, "last romance")
    add(LINK + 0x224, 0x24, "links to pick from")
    add(LINK + 0x248, 0x38, "second link event")
    add(LINK + 0x280, 4, "event of the day %d", 128)
    add(LINK + 0x480, 1, "price of the day's event %d", 64)
    add(LINK + 0x4ff, 1, "event counter %d", 8)
    add(LINK + 0x508, 0x10, "hero: unknown words")
    add(GLOBAL + 0x58c, 2, "hero: index of equipment %d", 4)
    add(MORE, 2, "days since 4/5")
    add(MORE + 2, 1, "time of day")
    add(MORE + 4, 8, "days to skip")
    add(MORE + 0xc, 4, "social link date %d", 256)
    add(0x836BA8, 2, "Persona equipped")
    add(0x836BAC, 0x34, "Persona in place %d", 12)
    add(0x836E1C, 0x34, "compendium %d", 256)
    add(0x83A4DC, 4, "counter %d", 128)
    add(0x83A6DC, 4, "money")
    add(0x83A6E0, 2, "companion %d", 4)
    add(0x83A6E8, 4, "battles")
    add(0x83A6EC, 12, "saved place")
    add(0x83A6F8, 4, "story index")
    add(0x83A6FC, 0x1c, "antique delivery")
    add(0x83A718, 4, "request %d (number and progress)", 4)
    add(0x83A728, 1, "farewell %d", 8)
    add(0x83A730, 4, "pair count")
    add(0x83A734, 8, "pair %d", 32)
    add(0x83A834, 8, "shop stock %d", 18)
    add(0x83A8C4, 0x2c, "characters met")
    add(0x83A8F0, 0x1a8, "known weaknesses")
    add(0x83AA98, 4, "new game cycles")
    return rows


TABLE = table()
STATS_OF_GEAR = ((1000, ("attack", "accuracy")), (2000, ("defence",)), (3000, ("evasion",)), (4000, ()))     # the ids below a number: weapons, armour, footwear, accessories
HIDE_DATE = "flag 5127"
FLAG_WORDS = 0x83A21C, 0x83A4DC


def number(data):
    return str(int.from_bytes(data, "little", signed=len(data) == 4)) if len(data) in (1, 2, 4) else data.hex()


def name_of(part, offset):
    """(name, first offset, bytes) of the field at an offset of a part"""
    if part == "gear":
        slot = offset // 0x14
        o, size, name = next(e for e in EQUIPMENT if e[0] <= offset % 0x14 < e[0] + e[1])
        return name and "hero: gear %d: %s" % (slot, name), slot * 0x14 + o, size
    if part == "items":
        return "item %d: count" % (4000 + offset // 2), offset & ~1, 2
    if part == "vars":
        return "script variable %s%d (no save keeps it)" % ("i" if offset < 0x400 else "f", offset % 0x400 // 4), offset & ~3, 4
    base = GAME if part == "game" else MORE
    at = base + offset
    for first, size, count, name, start, step in TABLE:
        if first <= at < first + step * count and (at - first) % step < size:
            index = (at - first) // step
            return name and (name % (start + index) if "%d" in name else name), first + index * step - base, size
    return None, offset, 1


def unset_stat(name, port, original):
    """True for a number of the hero's gear that gear of this kind does not have: datCreateEquipmentRolled leaves it as its caller's stack had it."""
    if not (found := re.fullmatch(r"hero: gear (\d+): (attack|accuracy|defence|evasion)", name)):
        return False
    at = int(found[1]) * 0x14
    mine, other = (int.from_bytes(data[at:at + 2], "little") for data in (port, original))
    return mine == other and found[2] not in next((stats for end, stats in STATS_OF_GEAR if mine < end), (found[2],))


def ignored(name):
    if name is None:
        return "no save keeps these bytes, or nothing uses them"
    if name == "counter %d" % PLAY_TIME:
        return "the play time counts frames, and each side takes its own number of them"
    return None


def kept_bytes(path):
    parts = collections.defaultdict(bytearray)
    if path.exists():
        for line in path.read_text().splitlines():
            _, part, offset, data = line.split()
            parts[part][int(offset, 16):] = bytes.fromhex(data)
    return parts


def image(kept, state):
    parts = {part: bytearray(data) for part, data in kept.items()}
    for part, offset, data in state:
        new = bytes.fromhex(data)
        parts[part][offset:offset + len(new)] = new
    return parts


def differences(port, original):
    """({name: "port value, original value"}, {name: reason}) of two images of the state"""
    found, skipped = {}, {}
    for part in port:
        mine, other = port[part], original.get(part, b"")
        if mine == other:
            continue
        done = -1
        for i in range(min(len(mine), len(other))):
            if mine[i] == other[i] or i < done:
                continue
            at = (GAME if part == "game" else MORE) + i
            if part == "more" and FLAG_WORDS[0] <= at < FLAG_WORDS[1]:
                for bit in range(8):
                    if (mine[i] ^ other[i]) >> bit & 1:
                        found["flag %d" % ((at - FLAG_WORDS[0]) * 8 + bit)] = "port %d, original %d" % (mine[i] >> bit & 1, other[i] >> bit & 1)
                continue
            name, first, size = name_of(part, i)
            done = first + size
            reason = ignored(name)
            if name and part == "gear" and unset_stat(name, mine, other):
                name, reason = "hero: gear: a stat that its kind does not have", "the game stores what its stack held (datCreateEquipmentRolled), and nothing shows it"
            if reason:
                skipped[name or "%s+%x" % (part, first)] = reason
            else:
                found[name] = "port %s, original %s" % (number(mine[first:done]), number(other[first:done]))
    return found, skipped


def plain(command):
    """A command without its result, and without places in memory."""
    words = command.split(" = ")[0].split(" ")
    return " ".join("place" if re.fullmatch(r"\d+", w) and int(w) in ADDRESSES else w for w in words)


def by_script(ran):
    """{the script's number of instructions: its commands}: two scripts that run at once mix by frames"""
    lists = collections.defaultdict(list)
    for command in ran:
        text = plain(command)
        if text not in lists[text.split(":")[0]]:
            lists[text.split(":")[0]].append(text)
    return lists


def command_difference(port, original):
    mine, other = by_script(port), by_script(original)
    for script in sorted(set(mine) | set(other)):
        a, b = mine.get(script, []), other.get(script, [])
        if a != b:
            at = next((i for i, pair in enumerate(zip(a, b)) if pair[0] != pair[1]), min(len(a), len(b)))
            return "command %d of script %s: port %s, original %s" % (at + 1, script, a[at] if at < len(a) else "ends", b[at] if at < len(b) else "ends")
    return None


def read_results(path):
    found = {}
    if path.exists():
        for line in path.read_text().splitlines():
            try:
                row = json.loads(line)
            except ValueError:      # the run was stopped in the middle of a line
                continue
            found[row["id"]] = row
    return found


def compared(out):
    """([(id, result, rounds that differ, fields)], {name: [reason, how often]})"""
    sides = {side: read_results(out / (side + ".jsonl")) for side in SIDES}
    kept = {(side, book): kept_bytes(out / ("kept-%s-%s.txt" % (side, book))) for side in SIDES for book in ("journey", "answer")}
    rows, skipped = [], {}
    for unit in sorted(set(sides["port"]) | set(sides["original"])):
        pair = [sides[side].get(unit) for side in SIDES]
        if None in pair:
            rows.append((unit, "one side", "-", "only the %s has it" % SIDES[pair.index(None) ^ 1]))
            continue
        result, notes = "same", []
        for port, original in zip(pair[0]["rounds"], pair[1]["rounds"]):
            pick = "answer %d: " % port["pick"] if len(pair[0]["rounds"]) > 1 else ""
            if "trap" in port:
                notes.append(pick + "the port reached a function it does not have: " + port["trap"])
                result = "end"
            if port["end"] != original["end"]:
                result = "end"
                notes.append("%sport %s, original %s" % (pick, port["end"], original["end"]))
                continue
            if port["end"] in ("crash", "away"):
                continue
            book = pair[0]["book"]
            found, left = differences(image(kept["port", book], port["state"]), image(kept["original", book], original["state"]))
            if port["end"] == "hang" and HIDE_DATE in found:
                del found[HIDE_DATE]
                left[HIDE_DATE] = "in a menu at the time limit: the menu sets it when it opens and clears it when it closes, and Circle closes it again and again"
            for name, reason in left.items():
                skipped.setdefault(name, [reason, 0])[1] += 1
            notes += ["%s%s: %s" % (pick, name, values) for name, values in found.items()]
            if found and result == "same" or found and result == "commands":
                result = "state"
            # how far a hang got by the time limit depends on the speed of the loads
            order = command_difference(port["ran"], original["ran"]) if port["end"] != "hang" else None
            if order:
                notes.append(pick + order)
                result = "commands" if result == "same" else result
        if len(pair[0]["rounds"]) != len(pair[1]["rounds"]) and result == "same":
            result = "end"
            notes.append("port played %d answers, original %d" % tuple(len(p["rounds"]) for p in pair))
        ends = " ".join(sorted({r["end"] for r in pair[0]["rounds"]}))
        rows.append((unit, result, ends or "-", "; ".join(notes) or "-"))
    return rows, skipped


def compare(options):
    rows, skipped = compared(options.out)
    (options.out / "compared.tsv").write_text("id\tresult\tport_ends\tdifferences\n" + "".join("\t".join(row) + "\n" for row in rows))
    (options.out / "ignored.tsv").write_text("field\treason\tprocedures\n" + "".join("%s\t%s\t%d\n" % (n, r, c) for n, (r, c) in sorted(skipped.items())))
    for book in ("journey", "answer"):
        port, original = (kept_bytes(options.out / ("kept-%s-%s.txt" % (side, book))) for side in SIDES)
        if port and original:
            for name, values in differences(port, original)[0].items():
                print("before any procedure, %s: %s: %s" % (book, name, values))
    for row in rows:
        if row[1] != "same" and (row[1] != "one side" or options.all):
            print("%s\t%s\t%s" % (row[0], row[1], row[3][:options.width]))
    print("; ".join("%s: %d" % pair for pair in collections.Counter(row[1] for row in rows).most_common()))
    return 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("out", type=Path)
    p.add_argument("what", choices=("play", "compare"))
    builds = p.add_mutually_exclusive_group()
    builds.add_argument("--game", type=Path, help="the p3pc of a Linux build. Without it or --vpk the port does not play")
    builds.add_argument("--vpk", type=Path, help="the port's side is this Vita build, in Vita3K")
    p.add_argument("--pcsx2", type=Path, help="app and portable of PCSX2. Without it the original does not play")
    p.add_argument("--card", type=Path, help="a save of The Journey (a directory with mc0)")
    p.add_argument("--answer-card", type=Path, help="a save of The Answer")
    p.add_argument("--only", help="these procedures, with commas")
    p.add_argument("--count", type=int, default=0, help="only the first of the list")
    p.add_argument("--again", action="store_true", help="play what `compare` finds different once more, alone")
    p.add_argument("--flags", choices=("save", "set", "clear"), default="save", help="the flags a procedure reads: as in the save, all set, all cleared. An OUT for each")
    p.add_argument("--batch", type=int, default=25, help="procedures in one session (%(default)s)")
    p.add_argument("--port-sessions", type=int, default=4, help="%(default)s")
    p.add_argument("--original-sessions", type=int, default=6, help="%(default)s")
    p.add_argument("--flips", type=int, default=3000, help="of one answer before Circle is tried (%(default)s)")
    p.add_argument("--display", type=int, default=800, help="the first X display to use; the original's start 40 later (%(default)s)")
    p.add_argument("--spoil", metavar="ADDRESS=VALUE", help="write this value after each procedure, to see that `compare` reports it")
    p.add_argument("--all", action="store_true", help="compare: print also what only one side has")
    p.add_argument("--width", type=int, default=300, help=argparse.SUPPRESS)
    options = p.parse_args()
    options.out = options.out.resolve()
    options.cards = {"journey": options.card, "answer": options.answer_card}
    return play(options) if options.what == "play" else compare(options)


if __name__ == "__main__":
    sys.exit(main())
