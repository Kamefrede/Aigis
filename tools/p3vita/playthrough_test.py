#!/usr/bin/env python3
"""Checks tools/p3vita/playthrough.py without the game: a stub stands in for run-linux.sh and writes the log lines of the case.

    python3 tools/p3vita/playthrough_test.py [ORPHEUS.LOG]

With the log of a real run of save-lounge-4-18.route, it also checks that the watch reads that log (needs P3VITA_ISO).
"""
import contextlib
import io
import os
import struct
import sys
import tempfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import playthrough  # noqa: E402
from playthrough_chapters import Chapter  # noqa: E402

STUB = r"""#!/bin/bash
while getopts 'b:o:r:s:t:d:' opt; do [[ $opt == o ]] && out=$OPTARG; done
log() { printf '%s\n' "$1" >>"$out/orpheus.log"; }
state() { log "[state flip=$1 field=f007_002 mgr=1 control=1 (x) date=$2(day $3) time=6]"; }
mkdir -p "$out/save/mc0/S"
case "$ROUTE_PARAMS" in
    good*) state 1 4/7 2; log "## EXEC EVENT = 0 ##"; log "[input_script] debug foehp 1: 2 units at flip=5"; state 9 4/18 13; echo "$ROUTE_PARAMS" >"$out/save/mc0/S/a" ;;
    late) state 1 4/21 16; echo late >"$out/save/mc0/S/a" ;;
    trap) state 1 4/18 13; log "p4pc: TRAP f (PS2 0x1) called from 0"; sleep 60 ;;
    crash) state 1 4/18 13; kill -SEGV $$ ;;
    hang) state 1 4/18 13; sleep 60 ;;
    lost) state 1 4/18 13; log "[input_script] line 3 ok flip=4 waited=0: LOST"; log "[input_script] exit 7 at flip=4"; exit 7 ;;
    left) state 1 4/18 13; log "[input_script] exit 5 at flip=4"; exit 5 ;;
    bad) log "## EXEC EVENT = 2 ##"; sleep 60 ;;
    stuck) state 1 4/18 13; for i in 1 2 3; do log "p4diag: perf t=1s area=x n=50000 avg=1"; done; sleep 60 ;;
    black) for i in 800 1600 2400; do cp "$BLACK_PNG" "$out/shots/shot_$i.png"; log "p4gl: captured frame $i (4x4) to $out/shots/shot_$i.png"; done; sleep 60 ;;
    nosave) state 1 4/18 13 ;;
esac
log "[input_script] exit 0 at flip=100"
"""
Row = playthrough.calendar.Row
ROWS = [Row(0, 4, 7, 0, "first", True, 0, (), (4, 7)), Row(1, 4, 20, 3, "second", True, 0, (), (4, 20)),
        Row(2, 12, 31, 6, "bad", False, playthrough.calendar.BAD_ENDING, (), (3, 3))]
FAILS = []


def check(name, value, wanted):
    if value != wanted:
        FAILS.append(name)
        print("FAIL %s: %r, not %r" % (name, value, wanted))


def png(path, level):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    # one row of each filter: every pixel is `level`
    pixel = bytes((level, level, level, 255))
    rows = b"\0" + pixel * 4 + b"\1" + pixel + bytes(12) + b"\2" + bytes(16) + b"\4" + bytes(16)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 4, 4, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def run(work, name, *params):
    """Plays one chapter per params with the stub. Returns (exit code or failure kind, the playthrough)."""
    chapters = tuple(Chapter("c%d" % i, "save-lounge-4-18", "4/18", p if isinstance(p, tuple) else (p,)) for i, p in enumerate(params))
    options = playthrough.parse(["--game", str(work / "game"), "--out", str(work / name), "--runner", str(work / "stub"), "--hang", "3", "--black", "3"])
    game = playthrough.Playthrough(options, ROWS, chapters)
    with contextlib.redirect_stdout(io.StringIO()):
        try:
            return game.run(), game
        except playthrough.Failure as failure:
            return failure.kind, game


def main():
    work = Path(tempfile.mkdtemp(prefix="playthrough_test."))
    (work / "stub").write_text(STUB)
    (work / "stub").chmod(0o755)
    png(work / "black.png", 3)
    png(work / "light.png", 200)
    os.environ["BLACK_PNG"] = str(work / "black.png")
    check("light", playthrough.brightest(work / "light.png"), 200)
    for kind, wanted in (("trap", "trap"), ("crash", "crash"), ("hang", "hang"), ("lost", "lost"), ("left", "story"), ("bad", "story"), ("stuck", "stuck"),
                         ("black", "black"), ("nosave", "save")):
        result, game = run(work, kind, kind)
        check(kind, result, wanted)
        check(kind + " keeps no save", game.state["save"], None)

    result, game = run(work, "chain", "good 1", ("lost", "good 2"))
    check("a lost fight is played again", (result, game.state["count"]), (0, 2))
    check("helps", len((work / "chain/helps.tsv").read_text().splitlines()), 3)
    result, game = run(work, "resume", "good 1", "trap")
    check("stop", (result, game.state["count"]), ("trap", 1))
    result, game = run(work, "resume", "crash", "good 2")      # the first chapter would crash if it were played again
    check("resume", (result, game.state["count"]), (0, 2))
    result, game = run(work, "missed", "good 1", "late")
    check("missed row", (result, game.state["missed"]), (1, [1]))

    if len(sys.argv) > 1:
        rows = playthrough.calendar.read_rows(os.environ["P3VITA_ISO"])
        watch = playthrough.Watch(90_000, 8, lambda *a: None)
        for line in Path(sys.argv[1]).read_text(errors="replace").splitlines():
            watch.feed(line)
        number = playthrough.calendar.day_number
        forced = {r.number for r in rows if r.forced and (number(r.month, r.day), r.time) < (watch.day, watch.time)}
        check("real log", (watch.exit, watch.place), (0, ("4/18", 6, "f007_002")))
        check("real log: forced rows that never played", forced - set(watch.events), set())
        print("the real log: %d flips, %d calendar rows played, %d of them forced" % (watch.flip, len(watch.events), len(forced)))
    print("playthrough_test: %s" % ("FAIL" if FAILS else "ok"))
    return bool(FAILS)


if __name__ == "__main__":
    sys.exit(main())
