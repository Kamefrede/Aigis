#!/usr/bin/env python3
"""List which script commands, procedures and questions of the game have run, from logs of the port.

    P3VITA_ISO=GAME.iso python3 tools/p3vita/script-coverage.py [--missing] LOG... > coverage.tsv

LOG is an orpheus.log of a run with P4PC_SCRIPT_LOG=1 (src/platform/p3_script_run.c), or a folder that holds such logs. Without that switch a log names only
the procedures the game started itself: they count as `started`, by name alone, and nothing is known of commands and answers.
One line a unit: kind, id, state, note. State: ran, begun (a command that never finished), started, or missing. An answer is SCRIPT:QUESTION with the entries taken.
--missing leaves out what has run. The totals go to stderr.
"""
import argparse
import collections
import importlib.util
import os
import re
import sys
from pathlib import Path

LINE = re.compile(r"\[script\] (enter|command|choice) (\S+) ?(.*)|procedure start <([^>]*)>")


def sweep_list():
    spec = importlib.util.spec_from_file_location("sweep_list", Path(__file__).with_name("sweep-list.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Coverage:
    def __init__(self):
        self.entered, self.started, self.begun, self.done = set(), set(), set(), set()
        self.answers = collections.defaultdict(set)     # (script, question): entries

    def read(self, lines):
        for line in lines:
            found = LINE.search(line)
            if not found:
                continue
            kind, first, rest, name = found.groups()
            rest = (rest or "").split()
            if name is not None:
                self.started.add(name)
            elif kind == "enter" and rest and rest[0].isdigit():
                self.entered.add((first, int(rest[0])))
            elif kind == "command" and first.isdigit():
                (self.done if rest == ["done"] else self.begun).add(int(first))
            elif kind == "choice" and len(rest) == 2:
                self.answers[first.rsplit(":", 1)[0], int(rest[0])].add(int(rest[1]))
        return self


def log_files(paths):
    for path in map(Path, paths):
        yield from sorted(path.rglob("*.log")) if path.is_dir() else [path]


def rows(scripts, seen):
    for command, calls in sorted(collections.Counter(c.command for s in scripts for c in s.calls).items(), key=lambda c: (c[1], c[0])):
        yield "command", "c%03d" % command, "ran" if command in seen.done else "begun" if command in seen.begun else "missing", "%d calls" % calls
    for script in scripts:
        for index, name in enumerate(script.procedures):
            state = "ran" if (script.id, index) in seen.entered else "started" if name in seen.started else "missing"
            yield "procedure", "%s:%s" % (script.name, name), state, script.id
        for question in sorted({c.args[0] for c in script.calls if c.command == 3 and c.args[0] is not None}):
            entries = seen.answers.get((script.id, question))
            yield "question", "%s:%d" % (script.name, question), "ran" if entries else "missing", "entries %s" % ",".join(map(str, sorted(entries))) if entries else script.id


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--missing", action="store_true", help="only what has not run")
    a = ap.parse_args()
    seen = Coverage()
    for path in log_files(a.logs):
        with open(path, errors="replace") as f:
            seen.read(f)
    totals = collections.Counter()
    print("kind\tid\tstate\tnote")
    for row in rows(sweep_list().Game(os.environ["P3VITA_ISO"]).scripts, seen):
        totals[row[0], row[2]] += 1
        if not (a.missing and row[2] == "ran"):
            print("\t".join(row))
    print("; ".join("%s %s: %d" % (*key, n) for key, n in sorted(totals.items())), file=sys.stderr)


if __name__ == "__main__":
    main()
