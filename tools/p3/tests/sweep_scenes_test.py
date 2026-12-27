#!/usr/bin/env python3
"""Host test for tools/p3vita/sweep-scenes.py: its choice of units and moments, and how it follows a run. Needs no disc and no emulator.

Run: python3 tools/p3/tests/sweep_scenes_test.py
"""
import importlib.util
import subprocess
import sys
import tempfile
import threading
import types
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("sweep_scenes", ROOT / "tools" / "p3vita" / "sweep-scenes.py")
ss = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ss)
FAILS = []


def check(got, want, what):
    if got != want:
        FAILS.append(what)
        print("FAIL: %s: got %r, want %r" % (what, got, want))


def row(kind, unit, reach, differs, group="g", note=""):
    return dict(kind=kind, id=unit, reach=reach, differs=differs, group=group, note=note)


def area(unit, differs="always; light=001", **more):
    return row("area", unit, "%d,%d,1" % (int(unit[1:4]), int(unit[5:8])), differs, **more)


def event(unit, differs="date not fixed", place="6,2,0", frames=1000, note="", **more):
    return row("event", unit, "%d,%d" % (int(unit[1:4]), int(unit[5:8])), differs, note="area %s; %d frames; %s" % (place, frames, note), **more)


def test_choice():
    rows = [area("F006_001", "t0; default light, no file"), area("F006_002", "t5; light=102"), area("F014_005", group="h"), area("F021_001", "piece 1", group="i"),
            area("F004_003", "after the story flag; light=303", group="j")]
    check(ss.first_of_groups(rows[:2]), {"F006_002"}, "a unit with a light of its own leads its group")
    check([bool(ss.left_out(r)) for r in rows], [False, False, False, True, True], "units left out")
    check(ss.left_out(event("E302_002", place="14,5,2")) is not None, True, "an event of a bathing room is left out")


def test_moments():
    for differs, major, want in (("t1-4 4/27-9/22; light=501", 6, ("6/10", 4)), ("t0,t5,t8 and t1-4 4/27-9/22; none", 14, ("5/11", 5)),
                                 ("always; light=0", 21, ("5/11", 8)), ("always; light=3", 34, ("5/11", 6))):
        check(ss.area_moment(area("F006_001", differs), major), want, "moment of an area: " + differs)
    for differs, major, answer, want in (("7/23 t6; light", 10, False, ("7/23", 6)), ("Answer 4/2 t6; light", 42, True, ("3/31", 6)),
                                         ("date not fixed; light", 7, False, ("5/11", 6)), ("date not fixed; light", 4, True, ("3/31", 5))):
        check(ss.event_moment(event("E001_001", differs), major, answer), want, "moment of an event: " + differs)
    for length in (2, 33, 121, 1000, 9000):
        frames = ss.event_frames(length)
        check((len(frames) <= 8, frames[-1] < length), (True, True), "frames of an event of %d" % length)


def movie(unit, number, frames):
    return row("movie", unit, number, "0:08.7", note="SFD/%s.SFD; 1 bytes; %d frames; from the title" % (unit.upper(), frames))


def test_movies():
    """Each picture is asked for one frame ahead, and the status keeps the frame that it shows."""
    check(bool(ss.left_out(movie("sound/p3ct003", "-", 749))), True, "a movie without a number is left out")
    unit = ss.make_unit(movie("p3ct002_00", "28", 260))
    asked = unit.steps.index("shot p3ct002_00.p10_f0026-0")
    check(unit.steps[asked - 2].startswith("wait movie_frame=25 "), True, "a picture is asked for one frame ahead")
    line = "[input_script] log: flip=%d %s\n"
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        side = ss.Side("original", [unit], types.SimpleNamespace(out=folder / "out", batch=9, retry_failed=False))
        subprocess.run(["magick", "-size", "8x8", "xc:gray", folder / "shot_p3ct002_00.p10_f0026-0.png"], check=True)
        game = FakeGame(folder, [line % (1, "unit p3ct002_00 begins") + line % (40, "picture p3ct002_00.p10_f0026-0 shows movie frame 26")
                                 + line % (300, "movie 28 over: frames 0 to 259") + line % (301, "unit p3ct002_00 done")])
        ss.Run(side, game, side.take(), threading.Event()).play()
        status = (folder / "out/p3ct002_00/original/status").read_text().rstrip("\n").split("\t")
        check((status[0], status[4]), ("done", "p10_f0026 shows frame 26; frames 0 to 259"), "status of a movie")


def test_routes():
    """The route parses in flatten.py, and a run holds no more `rng` lines than the script player keeps."""
    units = [ss.make_unit(r) for r in [event("E501_020", note="from link 1 rank"), area("F008_001")] * (ss.MOST_UNITS_A_RUN // 2)]
    check("link=1 " in units[0].steps[2], True, "the link of a link's event")
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "a.route"
        ss.write_route(path, units)
        flat = subprocess.run([sys.executable, ss.ROUTES / "flatten.py", path], capture_output=True, text=True, check=True).stdout
    check(sum(l.startswith("rng ") for l in flat.splitlines()) <= 512, True, "rng lines in the longest run")


class FakeGame:
    """Writes the log of a run at once and has ended."""

    def __init__(self, folder, texts):
        self.log, self.shots, self.texts = folder / "log", folder, list(texts)
        self.process = types.SimpleNamespace(poll=lambda: 5)

    def start(self, units):
        self.log.write_text(self.texts.pop(0))

    def kill(self):
        pass


def test_run():
    def said(flip, text):
        return "[input_script] log: flip=%d unit %s\n" % (flip, text)

    units = [ss.make_unit(area("F006_00%d" % n)) for n in (1, 2, 3)]
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        side = ss.Side("port", units, types.SimpleNamespace(out=folder / "out", batch=9, retry_failed=False))
        late = "[input_script] line 9 TIMEOUT: no start -> else F006_002_dead: area f006_002\n"
        subprocess.run(["magick", "-size", "8x8", "xc:gray", folder / "shot_F006_001.stand-0.png"], check=True)
        game = FakeGame(folder, [said(10, "F006_001 begins") + said(90, "F006_001 done") + said(91, "F006_002 begins") + late + said(99, "F006_002 failed"),
                                 said(5, "F006_003 begins"), said(5, "F006_002 begins") + late + said(9, "F006_002 failed")])
        plays = []
        while batch := side.take():
            plays.append([u.id for u in batch])
            ss.Run(side, game, batch, threading.Event()).play()
        check(plays, [["F006_001", "F006_002", "F006_003"], ["F006_003"], ["F006_002"]], "a failure in a batch is tried again alone")
        status = {u.id: (folder / "out" / u.id / "port/status").read_text().split("\t") for u in units}
        check([status[u][0] for u in sorted(status)], ["done", "failed", "failed"], "results")
        check(status["F006_001"][2], "80", "frames")
        check("no start" in status["F006_002"][4] and "the game ended" in status["F006_003"][4], True, "reasons")
        check(len(ss.Side("port", units, side.options).pending), 0, "nothing is played twice")


def test_bathing_rooms():
    """They are played without people and without their own scene, never in one run with other units."""
    units = [ss.make_unit(area(name)) for name in ("F006_001", "F014_005", "F006_002")]
    with tempfile.TemporaryDirectory() as folder:
        side = ss.Side("port", units, types.SimpleNamespace(out=Path(folder), batch=9, retry_failed=False))
        batches = [side.take(), side.take()]
        check([[u.id for u in batch] for batch in batches], [["F006_001", "F006_002"], ["F014_005"]], "runs")
        texts = []
        for batch in batches:
            ss.write_route(Path(folder) / "a.route", batch)
            texts.append((Path(folder) / "a.route").read_text())
    check(["people off" in t for t in texts], [False, True], "people")
    check("area f014_005 silent" in texts[1] and "F014_005.busy" not in texts[1], True, "no scene and no picture of one")


def test_order():
    """Both sides play the kinds in turn, the bathing rooms at the end, without what failed on both sides before."""
    rows = [area("F006_001", group="a"), area("F006_002", group="b"), area("F014_005", group="c"), area("F008_001", group="d"), event("E001_001", group="e")]
    check([r["id"] for r in ss.varied(rows)], ["F006_001", "F008_001", "E001_001", "F006_002", "F014_005"], "the kinds in turn")
    with tempfile.TemporaryDirectory() as folder:
        table = Path(folder) / "rank.tsv"
        table.write_text("unit\tscore\treason\nE1\t\tfailed on original and port: x\nE2\t\tfailed on original and port: x\nE2\t4.0\ttile\nE3\t\tfailed on port: x\n")
        check(ss.failed_everywhere([table]), {"E1"}, "what cannot start on either side")


def test_checks():
    """A unit is compared once both sides are done with it, and a moment without a fault keeps one picture a side."""
    for thin, want in ((2, [1, 2]), (1000, [1, 1])):
        checked_sweep(thin, want)


def checked_sweep(thin, want):
    unit = ss.make_unit(area("F006_001"))
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        options = types.SimpleNamespace(out=folder / "out", check=folder / "check", thin=thin, check_jobs=1, batch=9, retry_failed=False)
        checks = ss.Checks(options)
        for name in ss.SIDES:
            shots = folder / name
            shots.mkdir()
            for moment in ("stand-0", "stand-1", "left-0", "left-1"):
                fault = ["-fill", "red", "-draw", "rectangle 300,170 330,200"] if (name, moment[:4]) == ("port", "left") else []
                subprocess.run(["magick", "-size", ss.SIZE, "gradient:navy-gray", *fault, shots / ("shot_F006_001.%s.png" % moment)], check=True)
            side = ss.Side(name, [unit], options, checks.unit_settled)
            ss.Run(side, FakeGame(shots, ["[input_script] log: flip=1 unit F006_001 begins\n[input_script] log: flip=9 unit F006_001 done\n"]), side.take(), threading.Event()).play()
        checks.finish()
        kept = [len(list((folder / "out/F006_001/port").glob(moment + "*"))) for moment in ("stand", "left")]
        check(kept, want, "pictures kept")
        check((folder / "check/close-01.jpg").exists(), True, "a sheet")
        named = [r[side] for r in ss.read_list(folder / "check/tiles.tsv") for side in ss.SIDES if r.get(side)]
        check(bool(named) and all(Path(path).exists() for path in named), True, "the pictures that the table names")


def test_colours():
    """A picture keeps its colours: a palette of its own for each side turned a small orange envelope yellow on one of them."""
    unit = ss.make_unit(area("F006_001"))
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        shot, kept = folder / "shot_F006_001.stand-0.png", folder / "out/F006_001/original/stand-0.jpg"
        subprocess.run(["magick", "-size", ss.SIZE, "gradient:navy-red", "-fill", "rgb(190,128,61)", "-draw", "rectangle 300,170 304,172", "PNG24:%s" % shot], check=True)
        side = ss.Side("original", [unit], types.SimpleNamespace(out=folder / "out", batch=9, retry_failed=False))
        game = FakeGame(folder, ["[input_script] log: flip=1 unit F006_001 begins\n[input_script] log: flip=9 unit F006_001 done\n"])
        ss.Run(side, game, side.take(), threading.Event()).play()
        colour = subprocess.run(["magick", kept, "-crop", "3x1+301+171", "-scale", "1x1!", "-depth", "8", "rgb:-"], capture_output=True, check=True).stdout
        check(max(abs(a - b) for a, b in zip(colour, (190, 128, 61))) < 12, True, "colours of a picture")


def test_spoiled_run():
    """An event that leaves the picture changed ends the run: what the log says after the check does not count."""
    def said(text):
        return "[input_script] log: flip=9 unit %s\n" % text

    units = [ss.make_unit(event("E001_00%d" % n)) for n in (1, 2)]
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        side = ss.Side("original", units, types.SimpleNamespace(out=folder / "out", batch=9, retry_failed=False))
        first = side.take()
        for name, colour in (("start", "gray"), ("E001_001", "red")):
            subprocess.run(["magick", "-size", "8x8", "xc:" + colour, folder / ("shot_check.%s.png" % name)], check=True)
        game = FakeGame(folder, [said("start checked") + said("E001_001 begins") + said("E001_001 done") + said("E001_001 checked") + said("E001_002 begins")])
        ss.Run(side, game, first, threading.Event()).play()
        check([u.id for u in side.take()], ["E001_002"], "the unit after a spoiled picture waits for a new run")


for test in (test_choice, test_moments, test_movies, test_routes, test_run, test_bathing_rooms, test_order, test_checks, test_colours, test_spoiled_run):
    test()
print("sweep_scenes_test: %s" % ("FAILED" if FAILS else "ok"))
sys.exit(bool(FAILS))
