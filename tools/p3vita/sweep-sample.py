#!/usr/bin/env python3
"""Plays the sample of fights, skills, personas and menus on the PS2 original (PCSX2) and on the port (Vita3K) and compares them closely.

    sweep-sample.py OUT --vpk P3.vpk --saves DIR [--sample sample.tsv] [--kind fight ...] [--only UNIT ...] [--original N] [--port N] [--thin SCORE]

sample.tsv has a line for each unit: kind, unit, save, encounter, limit and the reason it is in. Fights, skills and personas are units of sweep-list.py, played
by sweep-fights.py and sweep-skills.py. A menu is a route of tools/p3/routes, with the save in DIR that its first lines ask for (- for no card), the
encounter of its Shadows, and its own limit in seconds. The kinds go one after the other, and so do the units, menus with a long limit last.

OUT/fights, OUT/skills, OUT/personas and OUT/menus keep the pictures of both sides as JPEGs in full colour. After each kind closeups.py compares them, and
OUT/close/close-NN.jpg show the small faults. --thin 1.5 then deletes the neighbouring pictures of moments without a fault.
A run that stopped goes on where it was: start it again. A kind whose units are all done costs a few seconds.

The environment is that of sweep-fights.py.
"""
import argparse, csv, importlib.util, os, signal, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("sweep_fights", os.path.join(HERE, "sweep-fights.py"))
fights = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fights)

KINDS = ("fight", "skill", "persona", "menu")
JOURNEY, ANSWER = "gf-15756-Save0-1-31", "gf-18286-SaveG0-3-31"
MENU = "800x448!"            # the size at which closeups.py compares menus: the letters need it
LIMIT = 265
BATCH = {"skill": 6, "persona": 5}


class Menus(fights.Sweep):
    """The units are lines of sample.tsv."""
    picture = MENU

    def place(self, unit):
        return unit["save"]

    def play_original(self, env, route, params, out, log, save, limit, *options):
        if self.saves[save]:
            return super().play_original(env, route, params, out, log, save, limit, *options)
        command = [sys.executable, os.path.join(HERE, "pcsx2/play.py"), os.path.join(fights.ROUTES, route), out, "--wide", *options]
        return self.runner.run(command, dict(env, ROUTE_PARAMS=params, P4PC_INPUT_STATE_LOG="1"), log, limit)

    def original(self, unit, env, shots, log):
        options = ["--encounter", unit["encounter"]] if unit["encounter"] != "-" else []
        return self.play_original(env, unit["id"] + ".route", "", shots, log, unit["save"], int(unit["limit"]), "--no-states", *options)

    def port(self, unit, env, shots, log):
        options = [f"P4PC_TEST_ENCOUNTER={unit['encounter']}"] if unit["encounter"] != "-" else []
        if not self.saves[unit["save"]]:
            options.append("P4PC_MC_NO_CARD=1")
        self.a.limit = int(unit["limit"])
        return self.play_port(env, unit["id"] + ".route", "", unit["save"], shots, log, *options)


def call(*command):
    """Runs a script to its end. When the user stops this one, the script is told so once, and ends its emulators by itself."""
    child = subprocess.Popen([sys.executable, *map(str, command)], cwd=fights.REPO, start_new_session=True)
    try:
        return child.wait()
    except KeyboardInterrupt:
        child.send_signal(signal.SIGINT)
        child.wait()
        sys.exit(130)


def play_menus(a, rows):
    out = os.path.join(a.out, "menus")
    os.makedirs(out, exist_ok=True)
    fights.hold(out, a.parser)
    options = argparse.Namespace(out=out, vpk=a.vpk, journey=None, answer=None, original=a.original, port=a.port, display=a.display, limit=LIMIT)
    sweep = Menus(options, rows)
    sweep.saves = {row["save"]: None if row["save"] == "-" else os.path.join(a.saves, row["save"]) for row in rows}
    if sweep.go():
        sys.exit(130)


def play_units(a, kind, rows):
    table = os.path.join(a.out, "units.tsv")
    if not os.path.exists(table):
        with open(table + ".new", "w") as f:
            subprocess.run([sys.executable, os.path.join(HERE, "sweep-list.py"), "--kind", "encounter", "--kind", "skill", "--kind", "persona"], stdout=f, check=True)
        os.replace(table + ".new", table)
    script = "sweep-fights.py" if kind == "fight" else "sweep-skills.py"
    more = ["--answer", os.path.join(a.saves, ANSWER)] if kind == "fight" else ["--batch", BATCH[kind]]
    call(os.path.join(HERE, script), os.path.join(a.out, kind + "s"), *(row["id"] for row in rows), "--units", table, "--vpk", a.vpk,
         "--journey", os.path.join(a.saves, JOURNEY), "--original", a.original, "--port", a.port, "--limit", LIMIT, "--display", a.display, *more)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("out")
    p.add_argument("--sample", default=os.path.join(HERE, "sample.tsv"))
    p.add_argument("--vpk", required=True)
    p.add_argument("--saves", required=True, help="the folder of the saves that sample.tsv names")
    p.add_argument("--kind", nargs="*", choices=KINDS, default=KINDS)
    p.add_argument("--only", nargs="*", help="only these units")
    p.add_argument("--original", type=int, default=1, help="runs of the original at once (0: none)")
    p.add_argument("--port", type=int, default=1, help="runs of the port at once (0: none)")
    p.add_argument("--thin", type=float, default=0, metavar="SCORE", help="keep one picture a side of a moment without a place of this score")
    p.add_argument("--jobs", type=int, default=2, help="of closeups.py")
    p.add_argument("--display", type=int, default=600, help="the first of 100 X displays")
    a = p.parse_args()
    signal.signal(signal.SIGINT, signal.default_int_handler)  # a background shell hands down an ignored SIGINT
    signal.signal(signal.SIGTERM, lambda *_: signal.raise_signal(signal.SIGINT))
    a.parser, a.out, a.vpk, a.saves = p, os.path.abspath(a.out), os.path.abspath(a.vpk), os.path.abspath(a.saves)
    with open(a.sample, newline="") as f:
        rows = [dict(row, id=row["unit"]) for row in csv.DictReader(f, delimiter="\t") if row["kind"] in a.kind and (not a.only or row["unit"] in a.only)]
    if missing := set(a.only or ()) - {row["id"] for row in rows}:
        p.error(f"not in the sample: {' '.join(sorted(missing))}")
    os.makedirs(a.out, exist_ok=True)
    close, closeups = os.path.join(a.out, "close"), os.path.join(HERE, "closeups.py")
    for kind in KINDS:
        units = [row for row in rows if row["kind"] == kind]
        if units:
            started = time.time()
            play_menus(a, units) if kind == "menu" else play_units(a, kind, units)
            call(closeups, "scan", close, os.path.join(a.out, kind + "s"), "--jobs", a.jobs, "--thin", a.thin)
            print(f"{kind}: {len(units)} units, {time.time() - started:.0f} s", flush=True)
    sys.exit(call(closeups, "show", close, "--least", "2"))


if __name__ == "__main__":
    main()
