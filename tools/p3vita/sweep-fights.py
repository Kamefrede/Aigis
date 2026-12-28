#!/usr/bin/env python3
"""Plays fights of the picture sweep on the PS2 original (PCSX2) and on the port (Vita3K), takes the same pictures and ranks them by difference.

    sweep-list.py --kind encounter > units.tsv
    sweep-fights.py OUT --units units.tsv --vpk P3.vpk --journey SAVE --answer SAVE (--cover | j1 a431 ...) [--original N] [--port N]

A unit is a line of sweep-list.py: j416 is encounter 416 of the Journey, a431 one of the Answer. OUT keeps, for each unit, the pictures of both sides
as small JPEGs, a log and a result file. A run that stopped goes on where it was: start it again. --redo plays the named units again.
Then sweep-rank.py OUT ranks them (this script starts it at the end).

The routes: tools/p3/routes/sweep-start.route and sweep-fight.route. The original starts each fight from a savestate of the loaded save, made once for
each story. The port cannot load states and loads the save each time. One fight is one emulator run, as the port reads the number of the fight only once.
The VPK must know the script step `floor`.

Environment: P3VITA_ISO, P3VITA_PCSX2_ROOT (app/squashfs-root and portable/bios: copied, one copy for each run at a time), and what vita3k-headless.sh
reads (P3VITA_VITA3K_SEED, VITA3K_APPRUN). Emulator copies are in OUT/roots (200 MB for the original, 360 MB for the port, each) and go at the end.
"""
import argparse, fcntl, json, os, queue, re, shutil, signal, subprocess, sys, threading, time, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "../.."))
ROUTES = os.path.join(REPO, "tools/p3/routes")
VITA_DATA = "ux0:data/Orpheus/Persona3FES"
PICTURE = "480x272!"
FORM = ("-quality", "96", "-sampling-factor", "1x1")   # that of sweep-scenes.py: colour for each pixel
FOE_TABLE, FOES, FOE_SIZE, FOE_HP = 0x7ce410, 336, 62, 4  # gBtlEnemyDataTable: the pointer, its rows and the place of the maximum HP in a row
FOES_HP = 20000              # the most an enemy of the game has, and twice the most that one blow takes
REASONS = {0: "all pictures", 3: "place not reached", 4: "a step failed or the game hung", 10: "no Shadow in reach", 11: "no command wheel",
           12: "the hero could not strike", 13: "no one else acted", 14: "the fight ended early",
           15: "the enemy fled", 16: "the enemy beat the party", -1: "time limit",
           -2: "the emulator ended"}
AGAIN = (-1, -2, 3, 4)  # reasons of the emulator, not of the fight
TRIES = 2
LOCKS = []

# The step that enters a place with Shadows whose fights have this arena.
PLACES = {
    "j": {"221_001": "floor 3", "222_001": "floor 18", "223_001": "floor 66", "224_001": "floor 116", "225_001": "floor 166", "226_001": "floor 216",
          "227_001": "floor 291", "251_001": "floor 400"},
    "a": {"241_001": "floor 3", "242_001": "floor 22", "243_001": "floor 11", "244_001": "floor 31", "245_001": "floor 110"},
}
DEFAULT_ARENA = {"j": "221_001", "a": "243_001"}


def read_units(path):
    units = {}
    for line in open(path):
        cells = line.rstrip("\n").split("\t")
        if cells[0] == "encounter":
            note = cells[-1]
            marks = re.search(r"cover=([\d_,]+)", note)
            arenas = re.search(r"; arena ([\d_ ]+)", "; " + note)
            units[cells[1]] = {"id": cells[1], "cover": marks.group(1).split(",") if marks else [], "arenas": arenas.group(1).split() if arenas else []}
    return units


def choose_place(unit):
    """The step that enters the place of a fight: of the arena it covers, else of another arena the game gives it. A fight with its own arena takes any place."""
    places = PLACES[unit["id"][0]]
    arena = next((a for a in unit["cover"] + unit["arenas"] if a in places), DEFAULT_ARENA[unit["id"][0]])
    return places[arena]


def write_foes(path):
    """The part of a route that gives every enemy FOES_HP as its maximum. An enemy with more HP than its maximum gets a health bar across the whole screen."""
    with open(path, "w") as f:
        f.writelines(f"poke {FOE_TABLE:x}>{foe * FOE_SIZE + FOE_HP:x} {FOES_HP}\n" for foe in range(FOES))


def title_id(vpk):
    with zipfile.ZipFile(vpk) as archive:
        return re.search(rb"[A-Z][A-Z0-9]{3}\d{5}", archive.read("sce_sys/param.sfo")).group().decode()


def whole(png):
    """Whether the emulator had written the picture to its end when it was closed."""
    with open(png, "rb") as f:
        return b"IEND" in f.read()[-12:]


class Runner:
    """Starts programs in their own process groups, notes them in OUT/running, and ends only those."""

    def __init__(self, out):
        self.dir = os.path.join(out, "running")
        os.makedirs(self.dir, exist_ok=True)
        self.lock, self.live, self.stopping = threading.Lock(), {}, False
        for name in os.listdir(self.dir):  # of a sweep that was killed
            path = os.path.join(self.dir, name)
            if open(path).read() == self.started(int(name)):
                self.end_group(int(name))
            os.unlink(path)

    @staticmethod
    def started(pid):
        try:
            return open(f"/proc/{pid}/stat").read().rsplit(")", 1)[1].split()[19]
        except OSError:
            return "gone"

    @staticmethod
    def end_group(group):
        for sent, wait in ((signal.SIGINT, 12), (signal.SIGTERM, 5), (signal.SIGKILL, 2)):
            try:
                os.killpg(group, sent)
                for _ in range(wait * 10):
                    time.sleep(0.1)
                    os.killpg(group, 0)
            except ProcessLookupError:
                return

    def run(self, command, env, log, limit):
        """The exit code, or -1 after `limit` seconds."""
        with self.lock:
            if self.stopping:
                raise InterruptedError
            with open(log, "wb") as f:
                p = subprocess.Popen(command, env=env, cwd=REPO, stdin=subprocess.DEVNULL, stdout=f, stderr=subprocess.STDOUT, start_new_session=True)
            self.live[p.pid] = p
            with open(os.path.join(self.dir, str(p.pid)), "w") as f:
                f.write(self.started(p.pid))
        threading.Thread(target=p.wait, daemon=True).start()
        end = time.time() + limit
        while p.poll() is None and time.time() < end and not self.stopping:
            time.sleep(0.3)
        code = p.poll()
        self.end_group(p.pid)
        with self.lock:
            del self.live[p.pid]
            os.unlink(os.path.join(self.dir, str(p.pid)))
        if self.stopping:
            raise InterruptedError
        return -1 if code is None else code


class Sweep:
    picture = PICTURE

    def __init__(self, a, units):
        self.a, self.units, self.runner = a, units, Runner(a.out)
        self.saves = {"j": a.journey, "a": a.answer}
        self.starts = {book: threading.Lock() for book in PLACES}
        self.roots = os.path.join(a.out, "roots")
        shutil.rmtree(self.roots, ignore_errors=True)
        os.makedirs(self.roots)
        self.foes = os.path.join(a.out, "foes.route")
        write_foes(self.foes)

    def place(self, unit):
        return choose_place(unit)

    def unit_dir(self, unit, *more):
        return os.path.join(self.a.out, "units", unit["id"], *more)

    def result(self, unit, side):
        try:
            return json.load(open(self.unit_dir(unit, side + ".json")))
        except (OSError, ValueError):
            return {"tries": 0, "code": None}

    def is_done(self, unit, side):
        r = self.result(unit, side)
        return r["code"] is not None and (r["code"] not in AGAIN or r["tries"] >= TRIES)

    # The original

    def make_original_root(self, n):
        root, source = os.path.join(self.roots, f"original-{n}"), os.environ["P3VITA_PCSX2_ROOT"]
        for part in ("app", "portable"):
            shutil.copytree(os.path.join(source, part), os.path.join(root, part), symlinks=True)
        return dict(os.environ, P3VITA_PCSX2_ROOT=root, P3VITA_DISPLAY=f":{self.a.display + n}")

    def play_original(self, env, route, params, out, log, book, limit, *options):
        command = [sys.executable, os.path.join(HERE, "pcsx2/play.py"), os.path.join(ROUTES, route), out, "--card", self.saves[book], "--wide", *options]
        code = self.runner.run(command, dict(env, ROUTE_PARAMS=params, P4PC_INPUT_STATE_LOG="1"), log, limit)
        return -2 if code in (1, 134, 139, -6, -11) else code

    def start_state(self, env, book):
        with self.starts[book]:
            out = os.path.join(self.a.out, "start", book)
            state = os.path.join(out, "start.p2s")
            for _ in range(TRIES):
                if os.path.exists(state):
                    return state
                os.makedirs(out, exist_ok=True)
                part = os.path.join(out, "part")
                code = self.play_original(env, "sweep-start.route", f"BOOK={book}", part, os.path.join(out, "log.txt"), book, self.a.limit)
                if code == 0:
                    for name in ("shot_start.png", "start.p2s"):
                        os.replace(os.path.join(part, name), os.path.join(out, name))
                shutil.rmtree(part, ignore_errors=True)
            return state if os.path.exists(state) else None

    def original(self, unit, env, shots, log):
        book = unit["id"][0]
        state = self.start_state(env, book)
        if state is None:
            return 3
        step, at = choose_place(unit).split()
        return self.play_original(env, "sweep-fight.route", f"FROM=state STEP={step} AT={at} FOES={self.foes} HP={FOES_HP}", shots, log, book, self.a.limit, "--no-states", "--state", state,
                                  "--encounter", unit["id"][1:])

    # The port

    def make_port_root(self, n):
        root = os.path.join(self.roots, f"port-{n}")
        env = dict(os.environ, P3VITA_VITA3K=root, P3VITA_TITLE_ID=title_id(self.a.vpk), P3VITA_DISPLAY=f":{self.a.display + 50 + n}")
        code = self.runner.run([os.path.join(HERE, "vita3k-headless.sh"), "install", self.a.vpk], env, os.path.join(self.roots, f"port-{n}.txt"), 120)
        if code != 0:
            raise SystemExit(f"sweep-fights.py: the VPK was not installed: {self.roots}/port-{n}.txt")
        os.makedirs(f"{root}/pref/ur0/data", exist_ok=True)
        shutil.copy(os.path.join(os.environ["P3VITA_VITA3K_SEED"], "pref/ur0/data/libshacccg.suprx"), f"{root}/pref/ur0/data/")
        data = f"{root}/pref/{VITA_DATA.replace(':', '/')}"
        os.makedirs(data, exist_ok=True)
        os.symlink(os.path.abspath(os.environ["P3VITA_ISO"]), f"{data}/p3fes.iso")
        with open(f"{data}/orpheus.ini", "w") as f:
            f.write(f"[game]\niso = {VITA_DATA}/p3fes.iso\n")
        return env

    def play_port(self, env, route, params, book, shots, log, *options):
        data = f"{env['P3VITA_VITA3K']}/pref/{VITA_DATA.replace(':', '/')}"
        for part in ("save", "shots"):
            shutil.rmtree(f"{data}/{part}", ignore_errors=True)
        if os.path.exists(f"{data}/orpheus.log"):
            os.unlink(f"{data}/orpheus.log")
        shutil.rmtree(f"{env['P3VITA_VITA3K']}/session", ignore_errors=True)
        if self.saves[book] is not None:     # a route without a memory card has none
            shutil.copytree(self.saves[book], f"{data}/save")
        os.makedirs(f"{data}/shots")
        subprocess.run([sys.executable, os.path.join(ROUTES, "flatten.py"), os.path.join(ROUTES, route), f"{data}/route.flat"],
                       env=dict(env, ROUTE_PARAMS=params), check=True)
        with open(f"{data}/env.txt", "w") as f:
            f.write("\n".join([f"P4PC_INPUT_SCRIPT={VITA_DATA}/route.flat", f"P4PC_SAVE_DIR={VITA_DATA}/save", "P4PC_TURBO=2", "P4PC_ASPECT=16:9",
                               "P4PC_TRAP_CONTINUE=1", "P4PC_INPUT_STATE_LOG=1", *options, f"P4PC_CAPTURE_PNG={VITA_DATA}/shots/shot_%d.png", ""]))
        code = self.runner.run([os.path.join(HERE, "vita3k-headless.sh"), "exit", "-t", str(self.a.limit)], env, log + ".vita3k", self.a.limit + 30)
        text = open(f"{data}/orpheus.log", errors="replace").read() if os.path.exists(f"{data}/orpheus.log") else ""
        with open(log, "w") as f:
            f.write(text)
        os.unlink(log + ".vita3k")
        for name in os.listdir(f"{data}/shots"):
            shutil.move(f"{data}/shots/{name}", shots)
        left = re.findall(r"\[input_script\] exit (\d+)", text)
        return int(left[-1]) if left else 4 if "INPUT_SCRIPT FAIL" in text else -1 if code in (0, -1) else -2

    def port(self, unit, env, shots, log):
        book = unit["id"][0]
        step, at = choose_place(unit).split()
        return self.play_port(env, "sweep-fight.route", f"FROM={book} STEP={step} AT={at} FOES={self.foes} HP={FOES_HP}", book, shots, log, f"P4PC_TEST_ENCOUNTER={unit['id'][1:]}")

    # Both

    def play(self, unit, side, env):
        shots, log = os.path.join(env.get("P3VITA_VITA3K") or env["P3VITA_PCSX2_ROOT"], "taken"), self.unit_dir(unit, side + ".log")
        shutil.rmtree(shots, ignore_errors=True)
        os.makedirs(shots)
        os.makedirs(self.unit_dir(unit), exist_ok=True)
        started = time.time()
        code = getattr(self, side)(unit, env, shots, log)
        pictures = sorted(f for f in os.listdir(shots) if f.startswith("shot_") and f.endswith(".png") and whole(os.path.join(shots, f)))
        folder = self.unit_dir(unit, side)
        shutil.rmtree(folder, ignore_errors=True)
        os.makedirs(folder)
        if pictures:
            subprocess.run(["magick", "mogrify", "-path", folder, "-format", "jpg", "-resize", self.picture, *FORM, *(os.path.join(shots, p) for p in pictures)], check=True)
        text = open(log, errors="replace").read() if os.path.exists(log) else ""
        with open(log, "w") as f:  # the state lines say where the fight was: the first is enough
            f.writelines(line + "\n" for line in text.splitlines() if not line.startswith("[state") and " rng " not in line)
        arena = re.search(r"field=f(2\d\d_\d+) [^\n]* btl=1", text)
        r = {"code": code, "reason": REASONS.get(code, f"code {code}"), "tries": self.result(unit, side)["tries"] + 1, "pictures": len(pictures),
             "seconds": round(time.time() - started), "arena": arena.group(1) if arena else None, "place": self.place(unit),
             "traps": len(re.findall(r"^TRAP|\bTRAP:", text, re.M))}
        with open(self.unit_dir(unit, side + ".json.new"), "w") as f:
            json.dump(r, f)
        os.replace(self.unit_dir(unit, side + ".json.new"), self.unit_dir(unit, side + ".json"))
        print(f"{unit['id']} {side}: {r['reason']}, {r['pictures']} pictures, {r['seconds']} s, arena {r['arena']}", flush=True)

    def worker(self, side, n, work):
        env = None
        try:
            while True:
                unit = work.get_nowait()
                env = env or getattr(self, f"make_{side}_root")(n)
                while not self.is_done(unit, side):
                    self.play(unit, side, env)
        except (queue.Empty, InterruptedError):
            pass

    def go(self):
        threads = []
        for side, count in (("original", self.a.original), ("port", self.a.port)):
            work = queue.Queue()
            for unit in (u for u in self.units if not self.is_done(u, side)):
                work.put(unit)
            threads += [threading.Thread(target=self.worker, args=(side, n, work)) for n in range(min(count, work.qsize()))]
        return self.wait(threads)

    def wait(self, threads):
        """Runs the workers. True when the user stopped them."""
        for t in threads:
            t.start()
        try:
            while any(t.is_alive() for t in threads):
                time.sleep(0.5)
        except KeyboardInterrupt:
            print("sweep-fights.py: stopping", file=sys.stderr)
            self.runner.stopping = True
        for t in threads:
            t.join()
        shutil.rmtree(self.roots, ignore_errors=True)
        return self.runner.stopping


def hold(out, parser):
    """One sweep at a time in OUT, and one that Ctrl-C or a kill ends cleanly."""
    lock = open(os.path.join(out, "lock"), "w")
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        parser.error(f"another sweep runs in {out}")
    LOCKS.append(lock)  # held until this process ends
    signal.signal(signal.SIGINT, signal.default_int_handler)  # a background shell hands down an ignored SIGINT, and play.py stops by it
    signal.signal(signal.SIGTERM, lambda *_: signal.raise_signal(signal.SIGINT))


def finish(sweep):
    if sweep.go():
        sys.exit(130)
    sys.exit(subprocess.run([sys.executable, os.path.join(HERE, "sweep-rank.py"), sweep.a.out]).returncode)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("out")
    p.add_argument("unit", nargs="*")
    p.add_argument("--units", required=True, help="the table of sweep-list.py")
    p.add_argument("--cover", action="store_true", help="every fight of the small set that shows all enemies and arenas")
    p.add_argument("--vpk", required=True)
    p.add_argument("--journey", required=True, help="a save of the Journey with a strong party")
    p.add_argument("--answer", required=True, help="a save of the Answer with a strong party")
    p.add_argument("--original", type=int, default=2, help="runs of the original at once (0: none)")
    p.add_argument("--port", type=int, default=2, help="runs of the port at once (0: none)")
    p.add_argument("--limit", type=int, default=400, help="seconds for one run")
    p.add_argument("--display", type=int, default=600, help="the first of 100 X displays")
    p.add_argument("--redo", action="store_true")
    a = p.parse_args()
    a.out, a.vpk = os.path.abspath(a.out), os.path.abspath(a.vpk)
    a.journey, a.answer = os.path.abspath(a.journey), os.path.abspath(a.answer)
    table = read_units(a.units)
    names = a.unit + ([u for u in table if table[u]["cover"]] if a.cover else [])
    unknown = [n for n in names if n not in table]
    if unknown or not names:
        p.error(f"no such unit: {' '.join(unknown)}" if unknown else "name units, or --cover")
    units = [table[n] for n in dict.fromkeys(names)]
    os.makedirs(a.out, exist_ok=True)
    hold(a.out, p)
    if a.redo:
        for u in units:
            shutil.rmtree(os.path.join(a.out, "units", u["id"]), ignore_errors=True)
    finish(Sweep(a, units))


if __name__ == "__main__":
    main()
