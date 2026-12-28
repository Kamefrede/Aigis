#!/usr/bin/env python3
"""Checks tools/p3vita/sweep-scripts.py and script-coverage.py without the game and the disc: a stub stands in for run-linux.sh, reads the route it is
given and writes the log lines of each procedure by its name.

    python3 tools/p3vita/script_sweep_test.py
"""
import contextlib
import importlib.util
import io
import os
import struct
import subprocess
import sys
import tempfile
import threading
from pathlib import Path
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from playthrough_test import png  # noqa: E402

spec = importlib.util.spec_from_file_location("sweep_scripts", HERE / "sweep-scripts.py")
sweep = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = sweep
spec.loader.exec_module(sweep)
Call = sweep.sweep_list.Call

# A procedure's name says what happens in it. `fragile` crashes unless it is the first of its run.
STUB = r'''#!/usr/bin/env python3
import os, re, shutil, signal, sys, time
from pathlib import Path
options = dict(zip(sys.argv[1::2], sys.argv[2::2]))
out = Path(options["-o"])
route = Path(options["-r"]).read_text().splitlines()
assert "P4PC_SCRIPT_LOG=1" in sys.argv
with open(os.environ["STUB_STARTS"], "a") as f:
    f.write(options["-s"].rsplit("/", 1)[-1] + "\n")
log = open(out / "orpheus.log", "a", buffering=1)
say = lambda text: log.write(text + "\n")
step = lambda text: say("[input_script] log: flip=9 " + text)
flags, first, number = [], None, None
for line in route:
    word = line.split()
    if line.startswith("log unit") and line.endswith("begins"):
        number, flags = word[2], []
        step(line[4:])
    elif word[0] == "flag":
        flags.append(word[2])
    elif word[0] == "script":
        name = word[2]
        first = first or name
        if name == "refused":
            say("[input_script] line 7 the area is not at rest -> else u0_refused: area")
            step("unit %s did not start" % number)
            say("[input_script] exit 5 at flip=9"); sys.exit(5)
        if name != "other_version":
            say("[script] enter aa/1 %d %s" % (int(os.environ["STUB_NAMES"].split(",").index(name)), name))
    elif line.startswith("log unit") and "round" in line:
        step(line[4:])
        pick = int(word[4])
        if name in ("crash", "npc_crash") or name == "fragile" and first != name:
            say("p4pc: CRASH signal 11 code 1, fault address (nil)"); say("p4pc:   instruction 0: game() [0x8311618]"); say("p4pc:   frame 17: game() [0x1]")
            os.kill(os.getpid(), signal.SIGSEGV)
        if name == "trap":
            say("p4pc: TRAP f (PS2 0x1) called from 0")
        if name == "frozen":
            time.sleep(60)
        if name == "endless":
            step("unit %s left with Circle" % number)
            say("[input_script] line 9 timeout -> else u0_stuck: event_over")
            step("unit %s hang" % number)
            sys.exit(5)
        if name == "asks":
            say("[script] command 3 done"); say("[script] command 7 done")
            say("[script] choice aa/1:5 4 %d" % min(pick, 1))
            if "1" in flags:
                say("[script] choice aa/1:9 5 %d" % min(pick, 1))
        if name == "rare":
            say("[script] command 217 aa/1:3"); say("[script] command 217 done")
    elif word[0] == "shot":
        shutil.copy(os.environ["STUB_BLACK" if name == "black" else "STUB_LIGHT"], out / ("shot_%s.png" % word[1]))
    elif line.startswith("log unit") and line.endswith("done"):
        step(line[4:])
say("[input_script] exit 0 at flip=100")
'''
compare = sweep.tool("compare-scripts")
NAMES = ("plain", "asks", "rare", "trap", "crash", "npc_crash", "frozen", "endless", "black", "refused", "other_version", "fragile")
FAILS = []


def check(name, value, wanted):
    if value != wanted:
        FAILS.append(name)
        print("FAIL %s: %r, not %r" % (name, value, wanted))


def script(name, procedures, calls=(), files=("F007_002.PAC",), jumps=None, answers=None, journey=True, markers=None):
    return SimpleNamespace(name=name, id="aa/1", procedures=list(procedures), calls=list(calls), files=set(files), jumps=jumps or {}, answers=answers or {}, markers=markers or {},
                           journey=journey, answer=not journey)


def call(command, procedure, *args):
    return Call(command, args, procedure, False)


def the_script():
    at = NAMES.index
    return script("F007.BF", NAMES, [call(3, at("asks"), 4), call(3, at("asks"), 5), call(7, at("asks"), 1234), call(217, at("rare")), call(3, at("plain"), None), call(7, at("plain"), None)],
                  answers={4: 2, 5: 2})


def play(work, name, only=(), *arguments):
    """{procedure: its last line} after a sweep with the stub"""
    units, out = sweep.make_units([the_script()], set())
    arguments = [str(work / name), "--game", str(work / "game"), "--card", str(work / "card"), "--runner", str(work / "stub"), "--hang", "2", *arguments]
    arguments += ["--only", ",".join("F007.BF:" + n for n in only)] if only else []
    with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
        sweep.sweep_all(units, out, sweep.parse(arguments))
    rows = [dict(zip(sweep.COLUMNS, line.split("\t"))) for line in (work / name / "results.tsv").read_text().splitlines()[1:]]
    return {row["id"].split(":")[1]: row for row in rows}


def check_runs(work):
    starts = work / "starts"
    results = play(work, "all")
    check("results", {name: row["result"] for name, row in results.items()}, {
        "plain": "done", "asks": "done", "rare": "done", "trap": "trap", "crash": "crash", "npc_crash": "out of place", "frozen": "hang", "endless": "hang",
        "black": "black", "refused": "did not start", "other_version": "did not start", "fragile": "done"})
    check("the rarest command is first", (work / "all/results.tsv").read_text().splitlines()[1].split("\t")[0], "F007.BF:rare")
    check("a refusal has its reason", "the area is not at rest" in results["refused"]["note"], True)
    check("out of place has what happened", ("the person talked to" in results["npc_crash"]["needs"], "crash:" in results["npc_crash"]["note"]), (True, True))
    check("a crash has its address", results["crash"]["note"].split("; ")[-1], "CRASH signal 11 instruction 0: game() [0x8311618]")
    check("answers", (results["asks"]["answers"], results["asks"]["not_taken"], results["asks"]["next"]), ("4:0,1 5:0,1", "-", "-"))
    check("the second time has the flags set", results["asks"]["note"], "flags set")
    check("a fault keeps its picture", (work / "all/faults/F007.BF_black").is_dir() and len(list((work / "all/faults/F007.BF_black").glob("shot_*.png"))), 1)

    before = len(starts.read_text().splitlines())
    play(work, "all")
    check("nothing is played twice", len(starts.read_text().splitlines()), before)
    play(work, "all", ("trap",), "--retry")
    check("--retry", len(starts.read_text().splitlines()), before + 1)

    play(work, "batch", ("plain", "asks", "rare"))
    check("one run plays several", len(starts.read_text().splitlines()), before + 3)      # the second one is for the flags of `asks`
    check("--count", len(play(work, "count", (), "--count", "1")), 1)

    log = work / "all/script.log"
    play(work, "covered", (), "--covered", str(log), "--count", "1")
    left_out = [line.split("\t")[0] for line in (work / "covered/left-out.tsv").read_text().splitlines()]
    check("--covered", ("F007.BF:plain" in left_out, "F007.BF:refused" in left_out), (True, False))


def check_list():
    calls = [call(118, 1, 216, 1, 0), call(33, 2, 14, 5, 0, 0), call(217, 4), call(148, 5)]
    units, out = sweep.make_units([
        script("F006.BF", ("f006_003_hit001", "to_event", "to_bath", "caller", "called", "fight", "called"), calls, ("F006_001.PAC", "F006_003.PAC"), {3: {4}}),
        script("F006.BF", ("f006_001_init",), files=("F006_001.FPC",)), script("NS033_001.BF", ("a",), files=("F033_001.PAC",)),
        script("AICALC.TBL", ("AI",), files=("BATTLE/AICALC.TBL",)), script("LMAP.BF", ("init_lmap",), files=("FIELD/SCRIPT/LMAP.BF",)),
        script("YUKARI.BF", ("report",), files=("FIELD/SCRIPT/YUKARI.BF",)), script("E601.BF", ("e601",), files=("SCRIPT/EVENT/E601.BF",), journey=False)], {(216, 1)})
    by_id = {u.id: u for u in units}
    check("left out", [i for i, _ in out], ["F006.BF:to_event", "F006.BF:to_bath", "F006.BF:called", "NS033_001.BF:a", "AICALC.TBL:AI"])
    check("the room is in the name", by_id["F006.BF:f006_003_hit001"].room, (6, 3))
    check("two scripts of one name", "F006.BF~2:f006_001_init" in by_id, True)
    check("the commands of what it calls", by_id["F006.BF:caller"].commands, {217})
    check("a fight is the last of its run", (by_id["F006.BF:fight"].last, by_id["F006.BF:fight"].needs), (True, ("a fight played to its end",)))
    check("a file of the disc", by_id["LMAP.BF:init_lmap"].file, "field/script/lmap.bf")
    check("a member's script", by_id["YUKARI.BF:report"].needs, ("a party member's task",))
    check("The Answer", (by_id["E601.BF:e601"].book, by_id["E601.BF:e601"].date), ("answer", "3/31"))
    for name, wanted in (("SCR0407_YUKARI_01", "4/7"), ("SCR01004_YUKARI_25", "10/4"), ("SCR09005_YUKARI_25", "9/5"), ("SCR_12B_NPC001_01", "12/22"),
                         ("SCR_2N_NPC007_01", "11/18"), ("f006_001_init", "5/11")):
        check("the date of " + name, sweep.moment(name, (6, 1), False)[0], wanted)


def check_coverage():
    coverage = sweep.coverage
    one = script("F007.BF", ("a", "b", "c"), [call(3, 0, 4), call(3, 0, 5), call(12, 1), call(13, 1), call(13, 2), call(14, 2)], answers={4: 2, 5: 2})
    seen = coverage.Coverage().read(["x [script] enter aa/1 0 a", "procedure start <b>", "[script] enter bb/1 2 c", "[script] command 3 aa/1:2", "[script] command 3 done",
                                     "[script] command 12 aa/1:7", "[script] choice aa/1:2 4 1", "[script] choice aa/1:2 4 0", "[script] choice", "noise"])
    rows = {(kind, name): (state, note) for kind, name, state, note in coverage.rows([one], seen)}
    check("commands", {name: rows["command", name][0] for name in ("c003", "c012", "c013", "c014")}, {"c003": "ran", "c012": "begun", "c013": "missing", "c014": "missing"})
    check("the rarest command is first", next(coverage.rows([one], seen))[1], "c012")
    check("procedures", [rows["procedure", "F007.BF:" + n][0] for n in "abc"], ["ran", "started", "missing"])
    check("questions", (rows["question", "F007.BF:4"], rows["question", "F007.BF:5"][0]), (("ran", "entries 0,1"), "missing"))


def check_places():
    calls = [call(312, 0, None, 17), call(312, 1, None, 99)]
    units, _ = sweep.make_units([script("F006.BF", ("toilet", "nowhere", "plain"), calls, ("F006_001.PAC", "F006_002.PAC"), markers={(6, 1): {5}, (6, 2): {5, 17}})], set())
    check("a room with the markers that the script puts people on", [u.room for u in units], [(6, 2), (6, 1), (6, 1)])
    head = struct.pack("<6I16x", 0x45678901, 0x10000, 1, 0x20, 2, 0x14)
    check("the markers of a room", sweep.sweep_list.markers(head + bytes(0x20) + struct.pack("<H18x", 0x3811) + struct.pack("<H18x", 5)), {17, 5})


def check_comparison():
    """What the game leaves to chance is no difference, and the same field of other gear is one."""
    def gear(evasion, item):
        return {"gear": bytearray(struct.pack("<2Hi2B5H", item, 0, 0, 2, 0, 100, 100, 0, evasion, 0))}

    for item, wanted in ((0, 0), (130, 0), (1130, 0), (2130, 1), (3130, 0)):
        found, skipped = compare.differences(gear(0, item), gear(48960, item))
        check("evasion of gear %d" % item, (len(found), len(skipped)), (wanted, 1 - wanted))
    check("other gear on each side", len(compare.differences(gear(0, 130), gear(48960, 131))[0]), 2)


def check_vita_fault(work):
    """Vita3K logs a bad access and goes on: the round that ran is a crash, the rest of the batch goes back."""
    fault = "Invalid read at 0x4 by thread 1 (pc 0x811e73b6)"

    class Fake(compare.Session):
        def start(self):
            self.log = self.folder / "orpheus.log"
            (self.folder / "vita3k/session").mkdir(parents=True)
            (self.folder / "batch.route").touch()
            self.log.write_text("[input_script] log: flip=10 round 0.0 begins\n")
            self.process = subprocess.Popen(["sleep", "60"], start_new_session=True)

        def new_lines(self):
            lines = super().new_lines()
            if lines:
                (self.folder / "vita3k/session/vita3k.log").write_text("Unhandled SIGSEGV at rip 0x1\n[invalid_access]: %s\n" % fault)
                with open(self.log, "a") as f:
                    f.write("[input_script] log: flip=20 round 0.0 done\n[input_script] log: flip=30 round 1.0 begins\n")
            return lines

    out = work / "vita"
    out.mkdir()
    units = [SimpleNamespace(id="F007.BF:" + name, book="journey", last=False) for name in ("first", "second")]
    side = compare.Side("port", units, SimpleNamespace(out=out, batch=2, vpk=work / "game", flags="save"), None)
    with contextlib.redirect_stdout(io.StringIO()):
        Fake(None, side, 0, side.take(), threading.Event()).play()
    rows = compare.read_results(out / "port.jsonl")
    check("a bad access in Vita3K", {i: [(r["end"], r["note"]) for r in row["rounds"]] for i, row in rows.items()}, {"F007.BF:first": [("crash", fault)]})
    check("the rest is still to play", [u.id for u in side.pending], ["F007.BF:second"])
    check("Vita3K's log is kept", fault in (out / "faults/F007.BF_first/vita3k.log").read_text(), True)


def main():
    work = Path(tempfile.mkdtemp(prefix="script_sweep_test."))
    (work / "stub").write_text(STUB)
    (work / "stub").chmod(0o755)
    (work / "card").mkdir()
    (work / "game").touch()
    (work / "starts").touch()
    png(work / "black.png", 3)
    png(work / "light.png", 200)
    os.environ.update(STUB_BLACK=str(work / "black.png"), STUB_LIGHT=str(work / "light.png"), STUB_STARTS=str(work / "starts"), STUB_NAMES=",".join(NAMES))
    check_list()
    check_coverage()
    check_places()
    check_comparison()
    check_vita_fault(work)
    check_runs(work)
    print("script_sweep_test: %s" % ("FAIL" if FAILS else "ok"))
    return bool(FAILS)


if __name__ == "__main__":
    sys.exit(main())
