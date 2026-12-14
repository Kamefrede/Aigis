"""orpheus-mods play FOLDER: the game with a mod folder, through the mods gate's own admission (docs/MODS.md "One switch for all mods").

What it does, in order:
  1. `p3pc --orpheus-mods check --mods FOLDER`: the game's verdict and which files replace a game file. REFUSED stops here; WARN (no file of the
     folder replaces a game file) stops too unless --anyway: the game would play exactly as without mods.
  2. a developer's start of the game (no mods arguments: the dev profile is refused for a mod manager's start, modgate.c p3gate_classify) with
     P4PC_MODS_DIR = FOLDER, P4PC_MODS_PROFILE = dev, P4PC_SAVE_DIR = a save folder of its own (never your memory card: the gate refuses a dev start
     on the ordinary card) and P4PC_MODS_STATE_DIR = the run folder, so the launch plan, the admission receipt and the boot record of this run are
     kept apart from your normal starts. The game decides everything (plan, admission, refusal); this only starts it.
  3. after the game ends: the admission receipt (admission.txt: armed or refused, profile, the plan's hashes, the mount) and what changed: the
     files the plan replaced and the ones the game actually read (orpheus.log `mods: replaces` / `mods: the game reads` lines).
A DATA mod (a folder with mod.toml: data/*.toml, text/*.toml) is played the same way through the data publisher (lane o2-publish): the tool
lowers it as `check` does and writes the data RECIPE the game arms (`orpheus-data-recipe 1`, then only the `schema`, `source data`, `patch` and
`choice` lines of the lowered plan input: the game reads the pristine values from the disc itself) into the run folder, and starts the game
with P4PC_MODS_DATA = that file and P4PC_MODS_DATA_SHA256 = its sha256 (both are gate selectors: safe mode clears them). The data members are
available for the dev and proof profiles only, which is the profile `play` starts.
Nothing is installed, no setting is changed, and nothing of the mod folder is written."""
import hashlib
import os
import signal
import subprocess
import sys
import time


def find_game(arg):
    cands = []
    if arg:
        cands.append(arg)
    if os.environ.get("ORPHEUS_GAME"):
        cands.append(os.environ["ORPHEUS_GAME"])
    here = os.path.dirname(os.path.abspath(sys.executable if getattr(sys, "frozen", False) else sys.argv[0]))
    names = ["p3pc.exe", "p3pc"] if os.name == "nt" else ["p3pc", "p3pc.exe"]
    cands += [os.path.join(here, n) for n in names]
    for d in os.environ.get("PATH", "").split(os.pathsep):
        cands += [os.path.join(d, n) for n in names]
    for c in cands:
        if c and os.path.isfile(c):
            return os.path.abspath(c)
    return None


def run_dir(folder, given):
    if given:
        return os.path.abspath(given)
    base = os.environ.get("LOCALAPPDATA") or os.environ.get("XDG_STATE_HOME") or os.path.join(os.path.expanduser("~"), ".local", "state")
    name = "".join(ch if ch.isalnum() or ch in "-_." else "_" for ch in os.path.basename(os.path.normpath(os.path.abspath(folder)))) or "mod"
    return os.path.join(base, "orpheus-mods", "play", name)


def settings_dir():
    """where the game keeps orpheus.ini and orpheus.log (docs/MODS.md "One-time setup" step 3)"""
    if os.environ.get("P4PC_CONFIG"):
        return os.path.dirname(os.path.abspath(os.environ["P4PC_CONFIG"]))
    if os.name == "nt":
        return os.path.join(os.environ.get("APPDATA", ""), "Orpheus", "Persona3FES")
    return os.path.join(os.environ.get("XDG_DATA_HOME") or os.path.join(os.path.expanduser("~"), ".local", "share"), "Orpheus", "Persona3FES")


def stop(proc):
    """ask the game to quit, then wait; a forced kill only as the last step (a killed GPU process can leak driver memory on Windows)"""
    try:
        if os.name == "nt":
            proc.send_signal(signal.CTRL_BREAK_EVENT)
        else:
            proc.terminate()
        proc.wait(timeout=15)
    except Exception:
        try:
            proc.kill()
            proc.wait(timeout=10)
        except Exception:
            pass


def changes(log_text):
    replaced, read, summary = [], [], []
    for line in log_text.splitlines():
        if "mods: replaces " in line:
            replaced.append(line.split("mods: replaces ", 1)[1].split(" (", 1)[0])
        elif "mods: the game reads " in line:
            read.append(line.split("mods: the game reads ", 1)[1].split(" from ", 1)[0])
        elif "mods: data" in line or "data publisher" in line or "data recipe" in line:
            summary.append(line.split("mods: ", 1)[-1])
        elif "files replace disc files" in line or "holds edits inside the disc archive" in line or "not on the disc" in line:
            summary.append(line.split("mods: ", 1)[-1])
    return replaced, read, summary


RECIPE_KINDS = ("schema", "source", "patch", "choice")


def recipe_text(plan_input):
    """the game's data recipe from the tool's lowered plan input: header, then schema/source data/patch/choice lines only"""
    lines = ["orpheus-data-recipe 1"]
    for ln in plan_input.split("\n"):
        t = ln.split(" ", 1)[0]
        if t in RECIPE_KINDS and not (t == "source" and not ln.startswith("source data ")):
            lines.append(ln)
    return "\n".join(lines) + "\n"


def data_recipe(a, folder, rdir, out):
    """(recipe path, sha256) for a data mod, or None after printing why it cannot be played"""
    import cli
    env = cli.Env(argparse_like(profile="dev", disc=getattr(a, "disc", None)))
    lines = []
    rc = cli.run_check(env, [folder], cli.read_choices(os.path.join(rdir, "orpheus-mods.choices")), lines)
    mods = cli.load_mods(env, [folder])
    if rc == 1 or any(d.severity == "error" for m in mods for d in m.diags):
        out.extend(lines)
        out.append("Not started: the mod has errors (above).")
        return None
    text = recipe_text(cli.build_input(env, mods, []))
    if not any(ln.startswith("patch ") for ln in text.split("\n")):
        out.append("Not started: %s has no data patch to play (only data/*.toml and text/*.toml change the game today)." % a.folder)
        return None
    path = os.path.join(rdir, "data-recipe.txt")
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(text)
    sha = hashlib.sha256(text.encode("utf-8")).hexdigest()
    out.append("data recipe %s (sha256 %s): %d patch line(s)" % (path, sha[:16], sum(1 for ln in text.split("\n") if ln.startswith("patch "))))
    return path, sha


class argparse_like:
    def __init__(self, **kw):
        self.__dict__.update(kw)


def run(a, out):
    folder = os.path.abspath(a.folder)
    if not os.path.isdir(folder):
        out.append("orpheus-mods play: %s is not a folder" % a.folder)
        return 2
    data_mod = os.path.isfile(os.path.join(folder, "mod.toml"))
    game = find_game(a.game)
    if game is None:
        out.append("orpheus-mods play: the game (p3pc) was not found: give it with --game PATH/TO/p3pc (or set ORPHEUS_GAME)")
        return 2
    rdir = run_dir(folder, a.dir)
    saves = os.path.join(rdir, "saves")
    os.makedirs(saves, exist_ok=True)
    env = dict(os.environ)
    for k in ("P4PC_RELOADED", "P4PC_TEXTURE_PACK", "P4PC_TEXTURE_REPLACE", "P4PC_MODS_PACKAGE", "P4PC_MODS_SHA256", "P4PC_MODS_PROOF", "P4PC_SAFE_MODE"):
        env.pop(k, None)
    for k in ("P4PC_MODS_DATA", "P4PC_MODS_DATA_SHA256", "P4PC_MODS_DIR"):
        env.pop(k, None)
    env.update({"P4PC_MODS_PROFILE": "dev", "P4PC_SAVE_DIR": saves, "P4PC_MODS_STATE_DIR": rdir})
    if data_mod:
        rec = data_recipe(a, folder, rdir, out)
        if rec is None:
            return 1
        env.update({"P4PC_MODS_DATA": rec[0], "P4PC_MODS_DATA_SHA256": rec[1]})
        sys.stdout.write("\n".join(out) + "\n")
        del out[:]
    else:
        env["P4PC_MODS_DIR"] = folder

    def show(lines):
        out.extend(lines)
        sys.stdout.write("\n".join(lines) + "\n")
        sys.stdout.flush()
        del out[:]

    chk = subprocess.run([game, "--orpheus-mods", "check"], env=env, capture_output=True, text=True, errors="replace")
    show(["$ p3pc --orpheus-mods check   (%s=%s, dev profile)" % ("P4PC_MODS_DATA" if data_mod else "P4PC_MODS_DIR", env.get("P4PC_MODS_DATA", a.folder))]
         + chk.stdout.rstrip("\n").splitlines())
    first = (chk.stdout.splitlines() or [""])[0]
    if first.startswith("REFUSED") or chk.returncode == 1:
        show(["", "Not started: the game refuses this folder (above). Fix it and run play again."])
        return 1
    if first.startswith("OFF") and data_mod:
        show(["", "Not started: this Orpheus does not arm data mods (it has no data publisher yet: P4PC_MODS_DATA was not taken)."])
        return 3
    if first.startswith("WARN") and not a.anyway:
        show(["", "Not started: no file of the folder replaces a game file, so the game would play exactly as without mods.",
              "`p3pc --orpheus-mods plan --explain --mods %s` names each file and what to do (or add --anyway)." % a.folder])
        return 3
    log_path = os.path.join(settings_dir(), "orpheus.log")
    started = time.time()
    show(["", "Starting the game with %s (dev profile; saves in %s; Ctrl+C here or quitting the game ends it)..." % (a.folder, saves)])
    kw = {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP} if os.name == "nt" else {}
    errpath = os.path.join(rdir, "p3pc.stderr.txt")
    with open(errpath, "w", encoding="utf-8", errors="replace") as err:
        proc = subprocess.Popen([game], env=env, stdout=err, stderr=subprocess.STDOUT, **kw)
        try:
            proc.wait(timeout=a.seconds) if a.seconds else proc.wait()
        except subprocess.TimeoutExpired:
            stop(proc)
        except KeyboardInterrupt:
            stop(proc)
    lines = ["", "The game ended (exit %s after %.0f s)." % (proc.returncode, time.time() - started)]
    receipt = os.path.join(rdir, "admission.txt")
    if os.path.isfile(receipt):
        lines += ["", "Admission receipt (%s):" % receipt] + ["  " + ln for ln in open(receipt, encoding="utf-8", errors="replace").read().splitlines()]
    else:
        lines += ["", "No admission receipt was written (the game stopped before it planned the mods: see the log)."]
    text = ""
    for p in (errpath, log_path):
        if os.path.isfile(p) and os.path.getmtime(p) >= started - 1:
            text += open(p, encoding="utf-8", errors="replace").read()
    replaced, read, summary = changes(text)
    lines += ["", "What changed:"]
    lines += ["  " + s for s in summary] or ["  (the log has no mods summary)"]
    lines.append("  the plan replaced %d file%s; the game read %d of them this run%s" % (
        len(replaced), "" if len(replaced) == 1 else "s", len(read), ":" if read else " (it reads a file when a scene needs it)"))
    lines += ["    " + r for r in read[:60]]
    if len(read) > 60:
        lines.append("    ... and %d more" % (len(read) - 60))
    lines.append("  log: %s" % (log_path if os.path.isfile(log_path) else errpath))
    show(lines)
    return 0 if proc.returncode in (0, None) else 1
