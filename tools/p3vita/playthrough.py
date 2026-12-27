#!/usr/bin/env python3
"""Plays a story of Persona 3 FES from New Game to its ending on one continuing save, without a person, and stops at the first thing that breaks.

    P3VITA_ISO=GAME.iso tools/p3vita/playthrough.py --game P3PC --out DIR              the Linux build
    P3VITA_ISO=GAME.iso tools/p3vita/playthrough.py --game P3PC.vpk --out DIR          the VPK in Vita3K (run-vita3k.sh)
    P3VITA_ISO=GAME.iso tools/p3vita/playthrough.py --story answer --game P3PC --out DIR
    P3VITA_ISO=GAME.iso tools/p3vita/playthrough.py --story newgameplus --save CLEAR --game P3PC --out DIR
    tools/p3vita/playthrough.py --story answer --list

--story is `journey` (the default), `answer` (The Answer) or `newgameplus`: the Journey again from its clear save, the last folder in saves/ of a finished
Journey. Each playthrough has an --out of its own.

A chapter (playthrough_chapters.py) is one route of tools/p3/routes from a save to the next save. Run the same command again to go on from the last good
save. To play a part alone, name its chapters and bring a save: `--from operation-7-7 --to operation-7-7 --save CARD`, with CARD a folder that holds
mc0/, and an --out of its own.

DIR gets
    state.json          the story, the chapters done, the calendar rows that have played, and where the story stands
    saves/NN-CHAPTER/   the memory card after each chapter
    runs/NN-CHAPTER/    the last run of each chapter: orpheus.log, route.flat, rc
    pictures/           a few pictures of each day, DATE-TIME-FLIP.png
    report.tsv          one line a run: dates, flips, seconds, helps, result
    helps.tsv           each help in a fight (foehp, partyhp): chapter, flip, date, what

It stops, prints why and exits 1 at: a TRAP line, a crash (the game ends without the route's `exit`), a hang (no new flips for --hang seconds), a story that
stands still (--stuck flips on one date, time and room), --black black pictures in a row, a failed step of the route, a chapter that made no save or
ended before its date, and the calendar's branch to the bad ending. A forced calendar row that never played is reported as MISSED, and the run goes on: the
exit code is then 1 at the end. In The Answer, whose date goes to and fro, a chapter must play exactly its steps of EVENT/AEGIS_SEQ.BIN, in their order.

Environment: P3VITA_ISO (required), and that of run-linux.sh or run-vita3k.sh.
"""
import argparse
import collections
import hashlib
import importlib.util
import json
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

from playthrough_chapters import STORIES

HERE = Path(__file__).resolve().parent
ROUTES = HERE.parent / "p3" / "routes"
PICTURE_STEP = 800          # flips between two pictures, about three a day
PICTURE_LAST = 240_000      # the longest chapter, in flips
PICTURES_A_DAY = 4
DARK = 12                   # the brightest channel of a picture that counts as black
CHOICE_DAY = (12, 31)
STORY_LEFT_LOOP = 5         # the exit code of playthrough-days.route

spec = importlib.util.spec_from_file_location("calendar_list", HERE / "calendar-list.py")
calendar = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = calendar
spec.loader.exec_module(calendar)


class Failure(Exception):
    def __init__(self, kind, text):
        super().__init__("%s: %s" % (kind, text))
        self.kind = kind


def day_number(date):
    return calendar.day_number(*map(int, date.split("/")))


def brightest(path, enough=255):
    """The highest colour value of an 8-bit RGBA PNG. It stops at the first row that has `enough`."""
    data = Path(path).read_bytes()
    at, packed, width, height = 8, b"", 0, 0
    while at < len(data):
        size, kind = struct.unpack_from(">I4s", data, at)
        if kind == b"IHDR":
            width, height, depth, colour = struct.unpack_from(">IIBB", data, at + 8)
            if (depth, colour) != (8, 6):
                raise ValueError("%s is no 8-bit RGBA PNG" % path)
        elif kind == b"IDAT":
            packed += data[at + 8:at + 8 + size]
        at += 12 + size
    raw = zlib.decompress(packed)
    stride = width * 4
    above, top = bytearray(stride), 0
    for y in range(height):
        start = y * (stride + 1)
        row = bytearray(raw[start + 1:start + 1 + stride])
        method = raw[start]
        if method:
            for x in range(stride):
                left, up, corner = row[x - 4] if x >= 4 else 0, above[x], above[x - 4] if x >= 4 else 0
                guess = left + up - corner
                near = min((left, up, corner), key=lambda v: abs(guess - v))
                row[x] = row[x] + (0, left, up, (left + up) // 2, near)[method] & 255
        top = max(top, max(row[0::4]), max(row[1::4]), max(row[2::4]))
        if top >= enough:
            break
        above = row
    return top


class Watch:
    """Reads the game's log as it grows. feed() raises Failure at a line that ends the run."""
    STATE = re.compile(r"\[state flip=(\d+) field=(\S+) .* date=(\d+/\d+)\(day (-?\d+)\) time=(\d+)")
    PERF = re.compile(r"p4diag: perf .* n=(\d+) ")
    STEP = re.compile(r"procedure start <(phase_\w+)>")
    EVENT = re.compile(r"## EXEC EVENT = (\d+) ##")
    PICTURE = re.compile(r"p4gl: captured frame (\d+) .* to (\S+)")
    HELP = re.compile(r"\[input_script\] debug (\w+ -?\d+): .* at flip=(\d+)")
    EXIT = re.compile(r"\[input_script\] exit (\d+) at flip=(\d+)")

    def __init__(self, stuck, black, picture, bad_rows=(), now=time.monotonic):
        self.stuck, self.black, self.picture, self.bad_rows, self.now = stuck, black, picture, bad_rows, now
        self.flips = self.moved_at = self.flip = self.dark = 0
        self.place = None               # (date, time, room)
        self.first = None               # the first (day, time) with control
        self.day = self.time = 0
        self.events, self.steps, self.helps, self.notes = [], [], [], []
        self.exit = None
        self.lost = False
        self.last_flip = now()

    def feed(self, line):
        if "p4pc: TRAP " in line:
            raise Failure("trap", line.strip())
        if "Alignment fault at PC" in line:
            raise Failure("crash", line.strip())
        if "INPUT_SCRIPT FAIL" in line:
            raise Failure("route", "%s at %s" % (line.strip(), self.where()))
        if m := self.STATE.search(line):
            self.flip = int(m[1])
            place = (m[3], int(m[5]), m[2])
            if place != self.place:
                self.place, self.moved_at = place, self.flips
            self.day, self.time = int(m[4]), int(m[5])
            if self.first is None and " control=1 " in line:
                self.first = (self.day, self.time)
        elif m := self.PERF.search(line):
            self.flips += int(m[1])
            self.last_flip = self.now()
            if self.flips - self.moved_at > self.stuck:
                raise Failure("stuck", "%d flips at %s" % (self.flips - self.moved_at, self.where()))
        elif m := self.STEP.search(line):
            self.steps.append(m[1])         # a step of The Answer. One that changes neither date nor room is progress too
            self.moved_at = self.flips
        elif m := self.EVENT.search(line):
            self.events.append(int(m[1]))
            if int(m[1]) in self.bad_rows:
                raise Failure("story", "row %s starts the bad ending" % m[1])
        elif m := self.PICTURE.search(line):
            self.look(int(m[1]), Path(m[2]).name)
        elif m := self.HELP.search(line):
            self.helps.append((int(m[2]), self.place[0] if self.place else "", m[1]))
        elif m := self.EXIT.search(line):
            self.exit, self.flip = int(m[1]), int(m[2])
        elif line.startswith("[input_script] line "):
            text = line.strip().rsplit(": ", 1)[-1]
            self.lost |= text.split("@")[0] in ("LOST", "GIVEUP")  # flatten.py numbers the labels
            if text.startswith("W4 "):
                self.notes.append(text)

    def where(self):
        place = "%s t%d in %s" % self.place if self.place else "the boot"
        return "%s, %s" % (self.steps[-1], place) if self.steps else place

    def look(self, flip, name):
        light = self.picture(flip, name, self.place)
        if light is None:
            return
        self.dark = self.dark + 1 if light <= DARK else 0
        if self.dark >= self.black:
            raise Failure("black", "%d black pictures in a row, the last at flip %d, %s" % (self.dark, flip, self.where()))


def session_processes(session):
    """The living processes of one session: only those this script started."""
    found = []
    for entry in Path("/proc").iterdir():
        if entry.name.isdigit():
            try:
                fields = (entry / "stat").read_text().rsplit(")", 1)[1].split()
            except OSError:
                continue
            if int(fields[3]) == session and fields[0] != "Z":
                found.append(int(entry.name))
    return found


def stop(process):
    for sig, patience in ((signal.SIGTERM, 20), (signal.SIGKILL, 5)):
        for pid in session_processes(process.pid):
            try:
                os.kill(pid, sig)
            except ProcessLookupError:
                pass
        until = time.monotonic() + patience
        while time.monotonic() < until and session_processes(process.pid):
            process.poll()
            time.sleep(0.2)
    process.wait()


def save_digest(card):
    digest = hashlib.sha1()
    for path in sorted((card / "mc0").rglob("*")):
        if path.is_file():
            digest.update(str(path.relative_to(card)).encode() + path.read_bytes())
    return digest.hexdigest()


class Playthrough:
    """Of the two, `rows` is the calendar of the Journey and `steps` the sequence of The Answer: the other one is empty."""
    def __init__(self, options, rows, steps=(), chapters=None):
        self.options, self.rows, self.steps, self.chapters = options, rows, list(steps), chapters or STORIES[options.story]
        self.out = options.out.resolve()
        self.state_file = self.out / "state.json"
        self.state = {"story": options.story, "chapter": None, "part": 0, "save": None, "events": [], "missed": [], "base": None, "at": None, "count": 0}
        if self.state_file.is_file():
            self.state.update({"story": "journey"}, **json.loads(self.state_file.read_text()))
        self.runner = options.runner or HERE / ("run-vita3k.sh" if options.game.suffix == ".vpk" else "run-linux.sh")
        self.seen = collections.Counter()
        self.bad_rows = {row.number for row in rows if row.ending == calendar.BAD_ENDING and (row.month, row.day) == CHOICE_DAY}

    def write_state(self):
        fresh = self.state_file.with_suffix(".new")
        fresh.write_text(json.dumps(self.state, indent=1))
        fresh.replace(self.state_file)

    def add_line(self, name, header, *values):
        with (self.out / name).open("a") as f:
            if not f.tell():
                f.write("\t".join(header) + "\n")
            f.write("\t".join(map(str, values)) + "\n")

    def keep_picture(self, folder, flip, name, place):
        source = folder / "shots" / name
        if not source.is_file():
            return None
        light = brightest(source)
        date, moment, _ = place or ("boot", 0, "")
        label = date.replace("/", "-")
        kept, most = ((label, "black"), 1) if light <= DARK else (label, PICTURES_A_DAY)
        if self.seen[kept] < most:
            self.seen[kept] += 1
            shutil.copy(source, self.out / "pictures" / ("%s-t%d-%06d.png" % (label, moment, flip)))
        source.unlink()
        return light

    def command(self, chapter, folder):
        command = [self.runner, "-b", self.options.game.resolve(), "-o", folder, "-r", ROUTES / (chapter.route + ".route"), "-t", self.options.limit]
        if self.options.display:
            command += ["-d", self.options.display]
        if self.state["save"]:
            command += ["-s", self.state["save"]]
        frames = ",".join(map(str, range(PICTURE_STEP, PICTURE_LAST, PICTURE_STEP)))
        # P4PC_TURBO=2 draws only the flips just before a listed frame: a `shot` of a route is black
        return list(map(str, command + ["P4PC_TURBO=2", "P4PC_CAPTURE_FRAMES=" + frames, "P4PC_CAPTURE_PNG=%s/shots/shot_%%d.png" % folder]))

    def follow(self, process, folder, watch):
        """Feeds the log to the watch until the game has ended."""
        log, rest = None, b""
        try:
            while True:
                ended = process.poll() is not None
                if log is None and (folder / "orpheus.log").is_file():
                    log = (folder / "orpheus.log").open("rb")
                if log:
                    lines = (rest + log.read()).split(b"\n")
                    rest = lines.pop()
                    for line in lines:
                        watch.feed(line.decode("latin-1"))
                if ended:
                    return
                if time.monotonic() - watch.last_flip > self.options.hang:
                    raise Failure("hang", "no new flip for %d s, the last near %d at %s" % (self.options.hang, watch.flip, watch.where()))
                time.sleep(0.5)
        finally:
            if log:
                log.close()

    def play(self, chapter, params, folder, watch):
        """Runs one route to its end."""
        if folder.exists():
            shutil.rmtree(folder)
        (folder / "shots").mkdir(parents=True)
        with (folder / "runner.log").open("w") as output:
            process = subprocess.Popen(self.command(chapter, folder), stdout=output, stderr=subprocess.STDOUT, start_new_session=True,
                                       env=dict(os.environ, ROUTE_PARAMS=params))
        try:
            self.follow(process, folder, watch)
        finally:
            stop(process)
        code = process.returncode
        if code == 0 and watch.exit == 0:
            return
        if watch.exit == STORY_LEFT_LOOP:
            raise Failure("story", "the story took control at %s: no chapter plays it" % watch.where())
        if watch.lost:
            raise Failure("lost", "a fight was lost at %s" % watch.where())
        if code == 124:
            raise Failure("limit", "the run took more than %d s" % self.options.limit)
        if watch.exit is None and not watch.place:
            raise Failure("start", "the game did not start, see %s" % (folder / "runner.log"))
        if watch.exit in (None, 0):
            raise Failure("crash", "the game ended with %d, the route's exit was %s, at %s" % (code, watch.exit, watch.where()))
        raise Failure("route", "exit %d of the route at %s, %s" % (watch.exit, watch.where(), " / ".join(watch.notes[-2:]) or "see the end of its log"))

    def check_steps(self, chapter, watch):
        """A chapter of The Answer plays the steps after the previous chapter's, up to its own."""
        at = self.chapters.index(chapter)
        start = self.steps.index(self.chapters[at - 1].until) + 1 if at else 0
        wanted = self.steps[start:self.steps.index(chapter.until) + 1]
        if watch.steps != wanted:
            raise Failure("story", "the steps %s played, not %s, at %s" % (" ".join(watch.steps) or "(none)", " ".join(wanted), watch.where()))

    def check_dates(self, chapter, watch):
        if not chapter.days and watch.day < day_number(chapter.until):
            raise Failure("story", "the save is of %s, before %s" % (watch.where(), chapter.until))
        if chapter.days and self.state["at"] and watch.day <= self.state["at"][0]:
            raise Failure("story", "the day loop saved at %s and passed no day" % watch.where())

    def check_end(self, chapter, watch, folder):
        if chapter.needs and chapter.needs not in (folder / "orpheus.log").read_text(errors="replace"):
            raise Failure("story", "the log has no line %r" % chapter.needs)
        card, parent = folder / "save", self.state["save"]
        if chapter.saves and (not any((card / "mc0").glob("*/*")) or parent and save_digest(card) == save_digest(Path(parent))):
            raise Failure("save", "the route ended without a new save, at %s" % watch.where())
        if self.steps:
            self.check_steps(chapter, watch)
        elif not chapter.needs:             # the clear save sets the date back
            self.check_dates(chapter, watch)

    def missed(self, watch):
        """The forced rows between the start of the playthrough and this save that never played, each once."""
        base, end = tuple(self.state["base"]), (watch.day, watch.time)
        known = {*self.state["events"], *self.state["missed"]}
        return [row for row in self.rows if row.forced and row.number not in known and base < (calendar.day_number(row.month, row.day), row.time) < end]

    def play_chapter(self, chapter):
        part = self.state["part"] + 1 if self.state["chapter"] == chapter.name else 1
        name = "%02d-%s%s" % (self.state["count"] + 1, chapter.name, "-%d" % part if chapter.days else "")
        folder = self.out / "runs" / name
        for number, params in enumerate(chapter.params, 1):
            started = time.monotonic()
            print("%s: %s %s" % (name, chapter.route, params), flush=True)
            watch = Watch(self.options.stuck, self.options.black, lambda *a: self.keep_picture(folder, *a), self.bad_rows)
            result = "interrupted"
            try:
                self.play(chapter, params, folder, watch)
                self.check_end(chapter, watch, folder)
                result = "ok"
                break
            except Failure as failure:
                result = str(failure)
                if failure.kind != "lost" or number == len(chapter.params):
                    raise
                print("  %s, the next try" % failure, flush=True)
            finally:
                self.add_line("report.tsv", ("chapter", "to", "flips", "seconds", "helps", "result"), name, watch.where(), watch.flip,
                              "%d" % (time.monotonic() - started), len(watch.helps), result)
                for flip, date, text in watch.helps:
                    self.add_line("helps.tsv", ("chapter", "flip", "date", "help"), name, flip, date, text)
        self.finish(chapter, part, name, folder, watch)

    def finish(self, chapter, part, name, folder, watch):
        state = self.state
        if chapter.saves:
            card = self.out / "saves" / name
            if card.exists():
                shutil.rmtree(card)
            shutil.copytree(folder / "save", card)
            state["save"] = str(card)
        state["base"] = state["base"] or list(watch.first)
        state["events"] += watch.events
        for row in self.missed(watch):
            print("  MISSED: %d/%d t%d %s (row %d) never played" % (row.month, row.day, row.time, row.name, row.number), flush=True)
            state["missed"].append(row.number)
        state.update(chapter=chapter.name, part=part, count=state["count"] + 1, at=[watch.day, watch.time])
        self.write_state()
        print("  ok: %s, %d flips, %d helps, the save is %s" % (watch.where(), watch.flip, len(watch.helps), state["save"]), flush=True)

    def done(self, chapter):
        """Whether its last run finished this chapter: a day loop goes on until its date."""
        return not chapter.days or self.state["at"][0] >= day_number(chapter.until)

    def run(self):
        names = [c.name for c in self.chapters]
        if self.state["chapter"]:
            first = names.index(self.state["chapter"])
            first += self.done(self.chapters[first])
        else:
            first = names.index(self.options.first) if self.options.first else 0
            if self.options.save:
                self.state["save"] = str(self.options.save.resolve())
            if not first:
                self.state["base"] = [-1, 0]        # New Game: every row counts
        last = names.index(self.options.to) if self.options.to else len(names) - 1
        for folder in ("saves", "runs", "pictures"):
            (self.out / folder).mkdir(parents=True, exist_ok=True)
        for chapter in self.chapters[first:last + 1]:
            self.play_chapter(chapter)
            while not self.done(chapter):
                self.play_chapter(chapter)
        print("%d runs to the end of %s, %d forced rows missed" % (self.state["count"], names[last], len(self.state["missed"])))
        return 1 if self.state["missed"] else 0


def parse(arguments=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--story", choices=STORIES, default="journey", help="what to play (%(default)s)")
    parser.add_argument("--list", action="store_true", help="the chapters of the story, and what is not proven about each")
    parser.add_argument("--game", type=Path, help="the p3pc program, or a .vpk")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--from", dest="first", metavar="CHAPTER", help="start here, with --save, instead of at New Game")
    parser.add_argument("--save", type=Path, metavar="CARD", help="the memory card to start from")
    parser.add_argument("--to", metavar="CHAPTER", help="the last chapter to play")
    parser.add_argument("--display", help="the X display of the run")
    parser.add_argument("--limit", type=int, default=7200, help="seconds for one run (%(default)s)")
    parser.add_argument("--hang", type=int, default=120, help="seconds without a new flip (%(default)s)")
    parser.add_argument("--stuck", type=int, default=90_000, help="flips on one date, time and room (%(default)s)")
    parser.add_argument("--black", type=int, default=8, help="black pictures in a row, one each %d flips (%%(default)s)" % PICTURE_STEP)
    parser.add_argument("--runner", type=Path, help="the script that runs one route, with the arguments of run-linux.sh")
    options = parser.parse_args(arguments)
    if options.list:
        return options
    if not options.game or not options.out:
        parser.error("--game and --out are required")
    names = [c.name for c in STORIES[options.story]]
    for name in (options.first, options.to):
        if name and name not in names:
            parser.error("no chapter %s in the story %s: see --list" % (name, options.story))
    state_file = options.out / "state.json"
    if state_file.is_file():
        played = json.loads(state_file.read_text()).get("story", "journey")
        if played != options.story:
            parser.error("%s holds a playthrough of the story %s" % (options.out, played))
        if options.first:
            parser.error("%s holds a playthrough: give --from an --out of its own" % options.out)
    elif options.story == "newgameplus":
        if not options.save:
            parser.error("--story newgameplus starts from a clear save: give --save")
    elif bool(options.first) != bool(options.save):
        parser.error("--from and --save go together")
    return options


def main():
    options = parse()
    if options.list:
        for c in STORIES[options.story]:
            print("%-18s to %-18s %-28s %s" % (c.name, c.until, c.route, c.note))
        return 0
    try:
        iso = os.environ["P3VITA_ISO"]
        answer = options.story == "answer"
        return Playthrough(options, [] if answer else calendar.read_rows(iso), calendar.read_answer_steps(iso) if answer else ()).run()
    except Failure as failure:
        print("\nSTOPPED: %s\nThe last good save and the failed run are in %s. The same command plays the chapter again." % (failure, options.out), file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
