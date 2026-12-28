#!/usr/bin/env python3
"""Plays the skills and personas of the picture sweep on the PS2 original (PCSX2) and on the port (Vita3K), takes the same pictures and ranks them.

    sweep-list.py --kind skill --kind persona > units.tsv
    sweep-skills.py OUT --units units.tsv --vpk P3.vpk --journey SAVE (--all | s001 s0da p005 ...) [--original N] [--port N]

A unit is a line of sweep-list.py: s0da is skill 0xda, p005 is persona 5, which the hero changes to before he casts --with. --all takes the first unit of
each group. All casts are the hero's, on the same three foes. OUT gets the folders of sweep-fights.py, with the pictures cast-00 to cast-07, and up to
cast-15 for a long effect. A run that stopped goes on where it was: start it again. --redo plays the batches of the named units again.

--batch casts are one fight and one emulator run. The random numbers of a cast depend on its turn (`rngkeep`), so a batch keeps its casts and their order for
good: its table is OUT/batches.json, and new units go into new batches. A cast that failed twice becomes a plain one in the next run of its batch, so that
those after it keep their turns.

The VPK must know p<id> in P4PC_TEST_SKILLS for personas. The environment is that of sweep-fights.py.
"""
import argparse, importlib.util, json, os, queue, re, shutil, subprocess, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("sweep_fights", os.path.join(HERE, "sweep-fights.py"))
fights = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fights)

ENCOUNTER = 0x2CE  # three giants
PLACE = "STEP=floor AT=3 SEED=1"
FILLER = "0x1"
SIDES = ("original", "port")
fights.REASONS[12] = "the cast did not start"
BEFORE_CASTS = (3, 10)
EXITS = {"nofloor": 3, "nofight": 10, "nowheel": 11, "nohit": 12, "over": 14}


def read_units(path):
    """The groups of the skills and personas, each with its units in the order of the table."""
    groups = {}
    for line in open(path):
        cells = line.rstrip("\n").split("\t")
        if cells[0] in ("skill", "persona"):
            groups.setdefault((cells[0], cells[4]), []).append(cells[1])
    return groups


class Casts(fights.Sweep):
    def is_failed(self, unit, side):
        return self.is_done(unit, side) and self.result(unit, side)["code"] != 0

    def write_route(self, batch, side, path, start):
        """The route of a batch, and its list of casts."""
        lib, casts = os.path.join(fights.ROUTES, "lib"), []
        lines = [f"include {lib}/sweep_start_{start}.route", f"include {lib}/sweep_casts_enter.route {PLACE} FOES={self.foes} HP={fights.FOES_HP}"]
        for unit in batch:
            name, persona = unit["id"], unit["id"][0] == "p"
            number = hex(int(name[1:], 16))
            if self.is_failed(unit, side):
                casts += [FILLER]
                lines.append(f"include {lib}/sweep_cast.route NAME={name} EVERY={self.a.every}")
            else:
                casts += ["p" + number, self.a.persona_skill] if persona else [number]
                lines.append(f"include {lib}/sweep_{'persona' if persona else 'cast'}.route NAME={name} EVERY={self.a.every}")
        lines.append("exit 0")
        for label, code in EXITS.items():
            lines += [f"label {label}", f"exit {code}"]
        with open(path, "w") as f:
            f.write("\n".join(lines) + "\n")
        return ",".join(casts)

    def play_batch(self, batch, side, env):
        root = env.get("P3VITA_VITA3K") or env["P3VITA_PCSX2_ROOT"]
        shots, log, route = (os.path.join(root, name) for name in ("taken", "log.txt", "casts.route"))
        shutil.rmtree(shots, ignore_errors=True)
        os.makedirs(shots)
        casts = self.write_route(batch, side, route, "state" if side == "original" else "j")
        started = time.time()
        if side == "original":
            state = self.start_state(env, "j")
            code = 3 if state is None else self.play_original(env, route, "", shots, log, "j", self.a.limit, "--no-states", "--state", state,
                                                              "--encounter", str(ENCOUNTER), "--casts", casts)
        else:
            code = self.play_port(env, route, "", "j", shots, log, f"P4PC_TEST_ENCOUNTER={ENCOUNTER}", f"P4PC_TEST_SKILLS={casts}")
        self.keep(batch, side, code, shots, log, time.time() - started)

    def keep(self, batch, side, code, shots, log, seconds):
        """Files the pictures of each cast. The first cast that did not end is the one that failed: the run says nothing about those after it."""
        text = open(log, errors="replace").read() if os.path.exists(log) else ""
        arena = re.search(r"field=f(2\d\d_\d+) [^\n]* btl=1", text)
        lines = [line for line in text.splitlines() if not line.startswith("[state") and " rng " not in line]
        before_casts = code in BEFORE_CASTS or code != 12 and not any(f.startswith("shot_") for f in os.listdir(shots))
        for unit in batch:
            if self.is_done(unit, side):
                continue
            pictures = sorted(f for f in os.listdir(shots) if re.fullmatch(rf"shot_{unit['id']}-\d+\.png", f))
            whole = f"cast {unit['id']} ended" in text
            folder = self.unit_dir(unit, side)
            shutil.rmtree(folder, ignore_errors=True)
            os.makedirs(folder)
            if pictures:
                subprocess.run(["magick", "mogrify", "-path", folder, "-format", "jpg", "-resize", fights.PICTURE, *fights.FORM,
                                *(os.path.join(shots, p) for p in pictures)], check=True)
                for p in os.listdir(folder):
                    os.rename(os.path.join(folder, p), os.path.join(folder, p.replace(unit["id"], "cast")))
            result = 0 if whole else code or 12
            with open(self.unit_dir(unit, side + ".log"), "w") as f:
                f.write("\n".join(lines) + "\n")
            r = {"code": result, "reason": fights.REASONS.get(result, f"code {result}"), "tries": self.result(unit, side)["tries"] + 1,
                 "pictures": len(pictures), "seconds": round(seconds), "arena": arena.group(1) if arena else None, "place": PLACE,
                 "traps": len(re.findall(r"^TRAP|\bTRAP:", text, re.M))}
            with open(self.unit_dir(unit, side + ".json"), "w") as f:
                json.dump(r, f)
            print(f"{unit['id']} {side}: {r['reason']}, {r['pictures']} pictures, arena {r['arena']}", flush=True)
            if not whole and not before_casts:
                break
        print(f"batch of {len(batch)} {side}: {seconds:.0f} s, exit {code}", flush=True)

    def is_done(self, unit, side):
        r = self.result(unit, side)
        return r["code"] is not None and (r["code"] == 0 or r["tries"] >= fights.TRIES)

    def worker(self, side, n, work):
        env = None
        try:
            while True:
                batch = work.get_nowait()
                env = env or getattr(self, f"make_{side}_root")(n)
                while not all(self.is_done(u, side) for u in batch):
                    self.play_batch(batch, side, env)
        except (queue.Empty, InterruptedError):
            pass

    def go(self):
        """self.units are the batches: every batch with a cast to play, each on its side's workers."""
        threads = []
        for side, count in zip(SIDES, (self.a.original, self.a.port)):
            work = queue.Queue()
            for batch in (b for b in self.units if not all(self.is_done(u, side) for u in b)):
                work.put(batch)
            threads += [threading.Thread(target=self.worker, args=(side, n, work)) for n in range(min(count, work.qsize()))]
        return self.wait(threads)


def plan_batches(path, names, size):
    """The batches with these units. OUT/batches.json holds those of earlier runs, which never change."""
    batches = json.load(open(path)) if os.path.exists(path) else []
    known = {name for b in batches for name in b}
    new = [n for n in dict.fromkeys(names) if n not in known]
    batches += [new[i:i + size] for i in range(0, len(new), size)]
    with open(path + ".new", "w") as f:
        json.dump(batches, f)
    os.replace(path + ".new", path)
    return [[{"id": n} for n in b] for b in batches if set(b) & set(names)]


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("out")
    p.add_argument("unit", nargs="*")
    p.add_argument("--units", required=True, help="the table of sweep-list.py")
    p.add_argument("--all", action="store_true", help="the first unit of each group of skills, and of each group of personas the hero summons")
    p.add_argument("--vpk", required=True)
    p.add_argument("--journey", required=True, help="a save of the Journey with a strong party")
    p.add_argument("--batch", type=int, default=10, help="casts in one fight")
    p.add_argument("--every", type=int, default=12, help="flips between two pictures, at least 4")
    p.add_argument("--persona-skill", default="0x1", help="what a persona casts")
    p.add_argument("--original", type=int, default=1, help="runs of the original at once (0: none)")
    p.add_argument("--port", type=int, default=1, help="runs of the port at once (0: none)")
    p.add_argument("--limit", type=int, default=600, help="seconds for one run")
    p.add_argument("--display", type=int, default=600, help="the first of 100 X displays")
    p.add_argument("--redo", action="store_true")
    a = p.parse_args()
    a.out, a.vpk, a.journey = os.path.abspath(a.out), os.path.abspath(a.vpk), os.path.abspath(a.journey)
    a.answer = a.journey  # the fights are the Journey's
    groups = read_units(a.units)
    table = {name for names in groups.values() for name in names}
    names = a.unit + ([g[0] for (kind, group), g in groups.items() if kind == "skill" or group.endswith("summon by hero")] if a.all else [])
    unknown = [n for n in names if n not in table]
    if unknown or not names:
        p.error(f"no such unit: {' '.join(unknown)}" if unknown else "name units, or --all")
    os.makedirs(a.out, exist_ok=True)
    fights.hold(a.out, p)
    batches = plan_batches(os.path.join(a.out, "batches.json"), names, a.batch)
    if a.redo:
        for unit in (u for b in batches for u in b):
            shutil.rmtree(os.path.join(a.out, "units", unit["id"]), ignore_errors=True)
    fights.finish(Casts(a, batches))


if __name__ == "__main__":
    main()
