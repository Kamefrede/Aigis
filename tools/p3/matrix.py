#!/usr/bin/env python3
"""matrix.py: the proof matrix of Orpheus: one commit (and a control) built for Linux i386, win32, win64 and Linux x86-64 on the remote hosts, a set of routes run on every target,
one table of what happened, and the comparisons that every change used to be proved with by hand (docs/p3/REMOTE.md "Proof matrix").

    python tools/p3/matrix.py [--commit REV] [--control REV|none] [--set smoke|story|pictures|all|NAME,..] [--routes name,name] [--targets lx,w32,w64,l64]
                              [--out DIR] [--jobs N] [--routes-from each|new] [--no-cache] [--clean-homes] [--strict] [--dry-run]
                              [--image IMG] [--control-image IMG]
    tools/p3/matrix.sh  ...      the same (a bash wrapper: Git Bash on the PC)

What it does (every build and every game run is remote: tools/p3/remote/rbuild.sh --any-host, rrun.sh; nothing is built or run on the local machine):
 1. builds REV for Linux i386, win32, win64 and Linux x86-64 (`l64`: -DP3_LINUX64=ON, the 64-bit model with the system's x86_64 libraries) (`rbuild.sh --head --rev`, the first free of <build-host> / <shared-host>, retried while the hosts are busy) unless the binary of that git tree is
    in the cache (<cache>/bins/<tree>/<target>: a no-op commit has the tree of its parent and shares its binaries); the control (default origin/main, `none` for no control) the same way;
 2. runs the routes of the set (tools/p3/matrix-routes.tsv; the route texts are those of each commit, `git archive`d) on every target with `P4PC_TURBO=2 P4PC_INPUT_STATE_LOG=1`
    and an audio dump hashed on the host, `rrun.sh --no-pictures` (run hosts <shared-host> / <build-host>; Wine for the Windows exes), at most --jobs runs at once (the hosts' own slots and
    the busy gate are rrun.sh's);
 3. writes <evidence dir>/summary.txt (the PASS / FAIL line first, then the table), matrix.md / matrix.tsv / matrix.json, runs/<role>/<route>-<target>.out.gz, compare/*.txt.
    Per route and target: ends?, the game's exit code, steps, final flip, TRAP lines, audio sha256. Across targets (Linux as the reference): tools/p3/routes/compare.py (the largest flip
    difference must be 0), the state-log lines and the audio hash must be identical. Against the control: identical, or a per-route summary of what differs.
 4. removes this run's files from <shots> and each run's directory and wine prefix on its host the moment the files are copied, keeps the evidence, tidies the matrix's build home on the hosts (build
    directories unused for a day, whatever is over MATRIX_HOME_MAX_GB; --clean-homes removes it whole, --no-clean-homes leaves it) and caps the local cache (MATRIX_CACHE_MAX_GB). The audio is hashed as a stream by
    the game (rrun.sh --no-wav: no dump is written: Izanagi's 30 GB rule for ~/orpheus on every host, docs/p3/REMOTE.md "Disk limits").

Verdict (exit code): PASS 0 (every route ends as the manifest says on every target, 0 TRAP lines, cross-target identical; with --strict also identical to the control); FAIL 1;
INCOMPLETE 2 (a build or a run did not happen: no host, killed, ...). A route that passes on the control and fails on the commit is called a REGRESSION and heads the summary.
"""
import argparse
import concurrent.futures as cf
import datetime
import gzip
import hashlib
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tarfile
import threading
import time
from io import BytesIO
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = Path(os.environ["MATRIX_REPO"]) if os.environ.get("MATRIX_REPO") else HERE.parent.parent   # a tools copy (no checkout on the PC) reads commits from MATRIX_REPO
REMOTE = HERE / "remote"
ROUTES_REL = "tools/p3/routes"
MANIFEST = HERE / "matrix-routes.tsv"
BASH = shutil.which("bash") or "C:/Program Files/Git/bin/bash.exe"

WORK = os.environ.get("ORPHEUS_WORK", os.path.expanduser("~/orpheus-work"))   # the local work area (docs/p3/REMOTE.md "Configuration")
PREFIXED_HOSTS = os.environ.get("ORPHEUS_PREFIXED_HOSTS", "").split()   # hosts whose build homes live under ~/orpheus/ (a host shared with another project)
WORK = os.environ.get("ORPHEUS_WORK", os.path.expanduser("~/orpheus-work"))   # the local work area (docs/p3/REMOTE.md "Configuration")
PREFIXED_HOSTS = os.environ.get("ORPHEUS_PREFIXED_HOSTS", "").split()   # hosts whose build homes live under ~/orpheus/ (a host shared with another project)
EVIDENCE_ROOT = Path(os.environ.get("MATRIX_EVIDENCE", os.path.join(WORK, "orpheus-evidence", "matrix")))
CACHE = Path(os.environ.get("MATRIX_CACHE", str(EVIDENCE_ROOT / "cache")))
SHOTS = Path(os.environ.get("ORPHEUS_SHOTS", os.path.join(WORK, "orpheus-shots")))
SAVES = Path(os.environ.get("ORPHEUS_SAVES", os.path.join(WORK, "orpheus-saves")))
MATRIX_HOME = os.environ.get("MATRIX_HOME", "orpheus-matrix")   # the build home on the hosts (~/orpheus-matrix, <shared-host> ~/orpheus/orpheus-matrix): the matrix's own, not a worktree's

W32_CMAKE = "-DCMAKE_TOOLCHAIN_FILE=/orpheus/src/cmake/toolchain-win32.cmake -DP4_WIN32_PREFIX=/opt/p4win32 -DCMAKE_C_COMPILER=/opt/llvm-mingw/bin/i686-w64-mingw32-clang"
W64_CMAKE = "-DCMAKE_TOOLCHAIN_FILE=/orpheus/src/cmake/toolchain-win64.cmake -DP4_WIN64_PREFIX=/opt/p4win64 -DCMAKE_C_COMPILER=/opt/llvm-mingw/bin/x86_64-w64-mingw32-clang"
L64_CMAKE = "-DP3_LINUX64=ON -DP3_UB_GUARD=fail"   # (the image's clang is the compiler config/uninit_expected.txt is reviewed against: a new finding fails the build, as on win64)
TARGETS = {
    "lx": dict(label="Linux i386", cmake="", exe=False, rrun=[]),
    "w32": dict(label="win32 (Wine)", cmake=W32_CMAKE, exe=True, rrun=["--win32"]),
    "w64": dict(label="win64 (Wine)", cmake=W64_CMAKE, exe=True, rrun=["--win64"]),
    "l64": dict(label="Linux x86-64", cmake=L64_CMAKE, exe=False, rrun=[]),
}
NATIVE_LINUX = ("lx", "l64")   # the Linux targets run natively in the container (no Wine): the time limit of the manifest applies as it is
BUILD_HOSTS = os.environ.get("ORPHEUS_BUILD_HOSTS", os.environ.get("ORPHEUS_BUILD_HOST", "")).split()   # where the matrix builds (and so where its homes are)
HOME_MAX_GB = float(os.environ.get("MATRIX_HOME_MAX_GB", "6"))        # the cap of the matrix's build home on a host: the oldest build directories go first (Izanagi's 30 GB rule for ~/orpheus, docs/p3/REMOTE.md "Disk limits")
HOME_DAYS = float(os.environ.get("MATRIX_HOME_DAYS", "1"))            # a build directory of the matrix's home that no build has used for this long is removed at the end of every run
CACHE_MAX_GB = float(os.environ.get("MATRIX_CACHE_MAX_GB", "3"))      # the cap of the local cache (bins/ and runs/): the oldest entries go first
DISK_LIMIT_GB = 25                                                  # what rrun-remote.sh / rbuild-remote.sh refuse to start above (diskguard)
WINE_FACTOR = 2          # the limit of a Wine run is twice the Linux one (Wine is 1.5-3 times slower; the prefix is made first)

STEP = re.compile(r"^\[input_script\] line \d+ ok flip=(\d+) waited=(\d+): (.*)$")
END = re.compile(r"^\[input_script\] (exit \d+|DONE)|^p4pc: INPUT_SCRIPT FAIL (.*)")
EXITAT = re.compile(r"^\[input_script\] exit \d+ at flip=(\d+)")
STATE = re.compile(r"^\[state flip=(\d+) ")

# run on a build host (stdin of `bash -s`): the default cleaning of tidy_homes. %(rhome)s = the matrix's home relative to $HOME, %(minutes)d = how long a build home may stay unused, %(capmb)d = the matrix home's size cap in MB,
# %(dry)d = 1: only say what would go.
TIDY_SH = r"""
set -u
DRY=%(dry)d
[ -f "$HOME/orpheus/storage.conf" ] && export CONTAINERS_STORAGE_CONF=$HOME/orpheus/storage.conf
if [ $DRY = 0 ]; then mkdir -p "$HOME/orpheus" && exec 9>"$HOME/orpheus/.build.lock" && flock -n 9 || { echo "busy (another build holds ~/orpheus/.build.lock): not tidied"; exit 0; }; fi
rm_() { if [ $DRY = 1 ]; then echo "would remove $2"; else rm -rf "$1"; echo "removed $2"; fi; }
mb() { du -sxm "$1" 2> /dev/null | cut -f1; }
H=$HOME/%(rhome)s
# 1. the matrix's own home (the incremental builds of the next night): never aged out, but capped: the oldest build directory (by its .ninja_log) goes first
if [ -d "$H" ] && [ $DRY = 0 ]; then
  while [ "$(mb "$H")" -gt %(capmb)d ]; do
    old=$(for b in "$H"/mx-*/; do [ -d "$b" ] || continue; f="${b}.ninja_log"; [ -e "$f" ] || f=${b%%/}; echo "$(stat -c %%Y "$f") $b"; done | sort -n | head -1 | cut -d" " -f2-)
    [ -n "$old" ] || break
    rm_ "$old" "${old#$H/} (the matrix home was over %(capmb)d MB)"
  done
fi
[ -d "$H" ] && echo "matrix home $(mb "$H") MB (cap %(capmb)d)"
# 2. every other build home (a directory with bin/rbuild-remote.sh, which each rbuild.sh rewrites: that is when the home was last used) that no build has used for %(minutes)d minutes; we hold the build lock, so no build is running
for h in "$HOME"/orpheus-*/ "$HOME"/orpheus/orpheus-*/; do
  [ -d "$h" ] || continue; h=${h%%/}
  [ "$h" = "$H" ] && continue
  case ${h##*/} in orpheus-matrix*) continue ;; esac
  m="$h/bin/rbuild-remote.sh"; [ -e "$m" ] || continue
  [ -z "$(find "$m" -maxdepth 0 -mmin -%(minutes)d)" ] || continue
  rm_ "$h" "the build home ${h#$HOME/} ($(mb "$h") MB, last build $(( ($(date +%%s) - $(stat -c %%Y "$m")) / 3600 )) h ago)"
done
# 3. leftovers of killed runs, older than 3 hours with no container of that name: the matrix's own run directories (tags mx*), their owner marks, and any wine prefix (the run removes its own at the end)
for r in "$HOME"/orpheus/run/mx*/ "$HOME"/orpheus/wine/*/; do
  [ -d "$r" ] || continue; r=${r%%/}
  t=${r##*/}
  [ -z "$(find "$r" -maxdepth 0 -mmin -180)" ] || continue
  podman ps --format '{{.Names}}' 2> /dev/null | awk -v n="orpheus-run-$t" '$0 == n { f = 1 } END { exit !f }' && continue
  rm_ "$r" "the leftover ${r#$HOME/} ($(mb "$r") MB)"; [ $DRY = 1 ] || rm -f "$HOME/orpheus/run-owner/$t"
done
echo "~/orpheus $(mb "$HOME/orpheus") MB"
"""


_log_lock = threading.Lock()
_logf = None


def log(msg):
    line = "%s %s" % (time.strftime("%H:%M:%S"), msg)
    with _log_lock:
        print(line, file=sys.stderr, flush=True)
        if _logf:
            _logf.write(line + "\n")
            _logf.flush()


def git(*a, check=True):
    r = subprocess.run(["git", "-C", str(REPO), *a], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if check and r.returncode:
        raise SystemExit("git %s: %s" % (" ".join(a), r.stderr.strip()))
    return r.stdout.strip()


def sha256_file(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def tgt_names(spec):
    names = [t.strip() for t in spec.split(",") if t.strip()]
    for t in names:
        if t not in TARGETS:
            raise SystemExit("matrix: unknown target %r (lx, w32, w64, l64)" % t)
    return names


# ---------------------------------------------------------------------------------------------------------------------------------------------------------- manifest
class Route:
    def __init__(self, f):
        self.name, self.sets, self.route, self.fixture, self.secs, self.end, self.wrap, self.params, self.targets, self.note = f[:10]
        self.sets = self.sets.split(",")
        self.secs = int(self.secs)
        self.targets = list(TARGETS) if self.targets == "-" else tgt_names(self.targets)
        self.params = "" if self.params == "-" else self.params
        self.fixture = "" if self.fixture == "-" else self.fixture
        self.wrap = self.wrap == "exit"
        # column 11 (optional): `TARGET=why` entries separated by ` ; `: a failure of that target that is known and not counted by the verdict (listed as KNOWN; a known target that passes is listed as FIXED)
        self.known = {}
        if len(f) > 10 and f[10].strip() not in ("", "-"):
            for part in f[10].split(" ; "):
                k, _, why = part.partition("=")
                if k.strip() in TARGETS:
                    self.known[k.strip()] = why.strip()
        # column 12 (optional): `VAR=VAL VAR=VAL`: environment variables of the game for this route's runs (the commit's and the control's alike; `@RUN@` = the run's own directory in the container,
        # /orpheus/run/<tag>): the routes of the cfg, fps and wide sets need P4PC_SETTINGS_TEST / P4PC_FRAMERATE / P4PC_ASPECT, which are not the game's defaults
        self.env = {}
        if len(f) > 11 and f[11].strip() not in ("", "-"):
            for part in f[11].split():
                k, _, v = part.partition("=")
                self.env[k] = v


def read_manifest():
    rows = []
    for ln in MANIFEST.read_text(encoding="utf-8").splitlines():
        if not ln.strip() or ln.startswith("#"):
            continue
        f = ln.split("\t")
        if f[0] == "name":
            continue
        if len(f) < 10:
            raise SystemExit("matrix: %s: bad row %r" % (MANIFEST.name, ln[:60]))
        rows.append(Route(f))
    return rows


def select_routes(rows, setspec, names):
    if names:
        want = [n.strip() for n in names.split(",") if n.strip()]
        by = {r.name: r for r in rows}
        for n in want:
            if n not in by:
                raise SystemExit("matrix: no route %r in %s" % (n, MANIFEST.name))
        return [by[n] for n in want]
    sets = {s.strip() for s in setspec.split(",")}
    if "all" in sets:
        return list(rows)
    out = [r for r in rows if sets & set(r.sets)]
    if not out:
        raise SystemExit("matrix: no route in set %s" % setspec)
    return out


# ---------------------------------------------------------------------------------------------------------------------------------------------------------- commits and routes
class Rev:
    """one side of the comparison: the commit under test ('new') or the control ('ctl')"""

    def __init__(self, role, spec):
        self.role = role
        self.spec = spec
        self.sha = git("rev-parse", "--verify", spec + "^{commit}")
        self.tree = git("rev-parse", self.sha + "^{tree}")
        self.short = self.sha[:7]
        self.subject = git("log", "-1", "--format=%s", self.sha)[:80]
        self.routes_dir = None      # staged tools/p3/routes of the commit
        self.bins = {}              # target -> Path of the binary (cache)
        self.prebuilt = {}          # target -> a binary somebody else built (--bin / --control-bin): used as it is, not built, not cached
        self.image = None           # --image / --control-image: the container image this side is built and run in (None: the hosts' default, localhost/p4pc-ci)

    def has_target(self, tgt):
        """does this commit's tree build the target? Only l64 (-DP3_LINUX64=ON) has a start: a commit from before it would silently build the i386 executable under that name"""
        if tgt != "l64":
            return True
        r = subprocess.run(["git", "-C", str(REPO), "show", "%s:cmake/p3/010-project.cmake" % self.sha], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        return "P3_LINUX64" in r.stdout

    def stage_routes(self, dest):
        """`git archive REV tools/p3/routes` into DEST/tools/p3/routes (the route texts and flatten.py of this commit)"""
        data = subprocess.run(["git", "-C", str(REPO), "archive", "--format=tar", self.sha, ROUTES_REL], stdout=subprocess.PIPE, check=True).stdout
        dest.mkdir(parents=True, exist_ok=True)
        with tarfile.open(fileobj=BytesIO(data)) as t:
            t.extractall(dest, filter="data")
        self.routes_dir = dest / ROUTES_REL


# ---------------------------------------------------------------------------------------------------------------------------------------------------------- run parsing
MASK_READOUTS = False     # --mask-readouts: the input script's battle-menu readout is dropped from the state lines (docs/p3/bug-classes.md class 22 "Noise the harness must mask", class 26)
_READOUT_MENU = re.compile(r"menu=\S+ wheel=\S+ skill=\S+ item=\S+ pers=\S+")
_READOUT_TURN = re.compile(r"turn=\S+ tgt=\S+ ready=")


def read_out(path):
    """-> dict(steps, end, flip, traps, states, step_lines) of a run's stdout"""
    opener = gzip.open if str(path).endswith(".gz") else open
    steps, end, last, traps, exit_flip = [], "no end", 0, 0, None
    states = []
    with opener(path, "rt", encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            m = STEP.match(line)
            if m:
                steps.append((int(m.group(1)), m.group(3)))
                continue
            m = END.match(line)
            if m and end == "no end":
                end = m.group(1) or ("FAIL " + m.group(2)[:80])
                m2 = EXITAT.match(line)
                if m2:
                    exit_flip = int(m2.group(1))
                continue
            if line.startswith("p4pc: TRAP"):
                traps += 1
            elif line.startswith("[state flip="):
                if MASK_READOUTS:
                    line = _READOUT_TURN.sub("turn=T ready=", _READOUT_MENU.sub("menu=M", line))
                states.append(line)
    flip = exit_flip if exit_flip is not None else (steps[-1][0] if steps else 0)
    return dict(steps=steps, end=end, flip=flip, traps=traps, states=states)


def run_record(role, route, target):
    return dict(role=role, route=route.name, target=target, status="pending")


# ---------------------------------------------------------------------------------------------------------------------------------------------------------- the matrix
class Matrix:
    def __init__(self, a):
        self.a = a
        self.t0 = time.time()
        self.routes = select_routes(read_manifest(), a.set, a.routes)
        self.targets = tgt_names(a.targets)
        self.new = Rev("new", a.commit)
        ctl = a.control
        if ctl == "default":
            ctl = "origin/main"
            if git("rev-parse", "--verify", "--quiet", "origin/main^{commit}", check=False) == self.new.sha:
                ctl = "none"           # the commit is origin/main: nothing to compare with
        self.ctl = None if ctl == "none" else Rev("ctl", ctl)
        self.new.image = a.image or None
        if self.ctl:
            self.ctl.image = a.control_image or None
        elif a.control_image:
            raise SystemExit("matrix: --control-image without a control")
        for rev, specs in ((self.new, a.bin), (self.ctl, a.control_bin)):
            for spec in specs or []:
                t, _, f = spec.partition("=")
                if t not in TARGETS or not f:
                    raise SystemExit("matrix: --bin / --control-bin want TARGET=FILE (lx, w32, w64, l64), got %r" % spec)
                if rev is None:
                    raise SystemExit("matrix: --control-bin without a control")
                rev.prebuilt[t] = f
        stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
        self.runid = "%s-%s" % (stamp, self.new.short)
        self.ev = Path(a.out) if a.out else EVIDENCE_ROOT / ("%s%s" % (self.runid, "-vs-" + self.ctl.short if self.ctl else ""))
        self.tagbase = "mx%s" % hashlib.sha1(("%s%s" % (self.runid, os.getpid())).encode()).hexdigest()[:5]
        self.lock = threading.Lock()
        self.runs = {}              # (role, route, target) -> record
        self.errors = []            # infrastructure problems (INCOMPLETE)
        self.hosts_used = set()
        self.notes = []
        self.ctl_routes_same = {}

    # -- env for the children
    def env(self, rev=None):
        e = {k: v for k, v in os.environ.items() if not k.startswith("P4PC_") and k != "ROUTE_PARAMS" and k != "ORPHEUS_IMAGE"}
        if rev is not None and rev.image:
            e["ORPHEUS_IMAGE"] = rev.image   # rbuild.sh / rrun.sh: built and run in this image, on the hosts that have it
        e["ORPHEUS_REPO"] = str(REPO).replace("\\", "/")
        e["ORPHEUS_HOME_DIR"] = MATRIX_HOME
        e["ORPHEUS_REMOTE_OUT"] = str(self.ev / "build").replace("\\", "/")
        e["ORPHEUS_SHOTS"] = str(SHOTS).replace("\\", "/")
        return e

    # -- builds ---------------------------------------------------------------------------------------------------------------------------------------------
    def bin_path(self, rev, tgt):
        # (a binary built in another image than the default is cached apart: the image's SDL3 / FFmpeg headers and import libraries are part of what it was built from)
        sub = tgt if not rev.image else "%s@%s" % (tgt, re.sub(r"[^A-Za-z0-9._-]+", "_", rev.image))
        return CACHE / "bins" / rev.tree[:16] / sub / ("p3pc.exe" if TARGETS[tgt]["exe"] else "p3pc")

    def build(self, rev, tgt):
        """the binary of REV for TGT: the cache, else rbuild.sh on the first free host (retried while every host is busy)"""
        dst = self.bin_path(rev, tgt)
        key = (rev.role, tgt)
        if tgt in rev.prebuilt:
            pb = Path(rev.prebuilt[tgt])
            if not pb.is_file():
                self.errors.append("--%s %s=%s: no such file" % ("bin" if rev.role == "new" else "control-bin", tgt, pb))
                return False
            rev.bins[tgt] = pb
            self.builds[key] = dict(cached=False, prebuilt=str(pb), sha256=sha256_file(pb))
            log("build %s %s: prebuilt %s (sha256 %s)" % (rev.role, tgt, pb, self.builds[key]["sha256"][:12]))
            return True
        if dst.exists() and not self.a.no_cache:
            rev.bins[tgt] = dst
            log("build %s %s: cached (tree %s) %s" % (rev.role, tgt, rev.tree[:10], dst.parent.relative_to(CACHE)))
            self.builds[key] = dict(cached=True, sha256=sha256_file(dst))
            return True
        name = "mx-%s-%s" % (rev.role, tgt)
        if rev.image:   # its own build directory per image (the configured paths of one image's libraries are not another's)
            name += "-" + hashlib.sha1(rev.image.encode()).hexdigest()[:6]
        out = self.ev / "build"
        out.mkdir(parents=True, exist_ok=True)
        cmd = [BASH, str(REMOTE / "rbuild.sh"), "--head", "--rev", rev.sha, "--any-host", "--build", name]
        if TARGETS[tgt]["cmake"]:
            cmd += ["--cmake", TARGETS[tgt]["cmake"]]
        logf = out / ("rbuild-%s.out" % name)
        deadline = time.time() + self.a.build_wait
        n = 0
        t0 = time.time()
        while True:
            n += 1
            log("build %s %s: rbuild.sh --head --rev %s --any-host (try %d)" % (rev.role, tgt, rev.short, n))
            with open(logf, "a", encoding="utf-8") as lf:
                lf.write("== try %d %s\n" % (n, time.strftime("%H:%M:%S")))
                lf.flush()
                rc = subprocess.run(cmd, env=self.env(rev), stdout=lf, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL).returncode
            if rc not in (3, 4) or time.time() > deadline:
                break
            time.sleep(30)
        text = logf.read_text(encoding="utf-8", errors="replace")
        m = re.findall(r"rbuild\.sh: (?:commit \w+|working tree.*?) on (\S+) ->", text)
        host = m[-1] if m else "?"
        if rc != 0:
            self.errors.append("build %s %s failed (rbuild.sh rc=%d after %d tries): see %s" % (rev.role, tgt, rc, n, logf.name))
            log("build %s %s: FAILED rc=%d" % (rev.role, tgt, rc))
            return False
        self.hosts_used.add(host)
        prod = out / ("p3pc-%s%s" % (name, ".exe" if TARGETS[tgt]["exe"] else ""))
        if not prod.exists():
            self.errors.append("build %s %s: rbuild.sh said ok but %s is missing" % (rev.role, tgt, prod))
            return False
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(prod, dst.with_name(dst.name + ".part"))
        os.replace(dst.with_name(dst.name + ".part"), dst)
        info = out / (prod.name + ".info")
        sha = sha256_file(dst)
        (dst.parent / "build.json").write_text(json.dumps(dict(commit=rev.sha, tree=rev.tree, target=tgt, sha256=sha, host=host, built=time.strftime("%Y-%m-%d %H:%M:%S"), image=rev.image or "default",
                                                               info=info.read_text(errors="replace").strip() if info.exists() else ""), indent=1))
        rev.bins[tgt] = dst
        self.builds[key] = dict(cached=False, sha256=sha, host=host, secs=round(time.time() - t0))
        log("build %s %s: done on %s in %ds, sha256 %s" % (rev.role, tgt, host, time.time() - t0, sha[:12]))
        return True

    def pipeline(self):
        """builds (two at a time: two build hosts, one build each) and runs: the runs of a (commit, target) start as soon as its binary is there, not when every build is"""
        self.builds = {}
        self.flat = {}
        for rev in [r for r in (self.new, self.ctl) if r]:
            for route in self.routes:
                self.flat[(rev.role, route.name)] = self.flat_script(rev, route)
        run_ex = cf.ThreadPoolExecutor(max_workers=self.a.jobs)
        run_futs = []
        lock = threading.Lock()

        def build_then_run(rev, tgt):
            if not rev.has_target(tgt):
                log("build %s %s: %s has no such target (before the Linux x86-64 build): not built, not run" % (rev.role, tgt, rev.short))
                self.notes.append("the control %s predates the Linux x86-64 target: l64 is not compared with it" % rev.short)
                return True
            ok = self.build(rev, tgt)
            recs = self.make_jobs(rev, tgt)
            order = sorted(recs, key=lambda r: (not r["pictures"], -next(x for x in self.routes if x.name == r["route"]).secs))
            with lock:
                for r in order:
                    run_futs.append(run_ex.submit(self.guard, self.run_one, r))
            return ok

        with cf.ThreadPoolExecutor(max_workers=self.a.build_jobs) as bex:
            bfuts = [bex.submit(build_then_run, rev, t) for rev in [r for r in (self.new, self.ctl) if r] for t in self.targets]
            oks = [f.result() for f in bfuts]
        i = 0
        while True:                 # (the list is complete once the builds are: every future is waited for)
            with lock:
                if i >= len(run_futs):
                    break
                f = run_futs[i]
            f.result()
            i += 1
        run_ex.shutdown()
        return all(oks)

    # -- runs -----------------------------------------------------------------------------------------------------------------------------------------------
    def flat_script(self, rev, route):
        """-> (path of the route to run, sha1 of its flattened text) or (None, why)"""
        rd = rev.routes_dir
        if not (rd / route.route).exists():
            return None, "the route file is not in %s" % rev.short
        path = rd / route.route
        if route.wrap:
            path = rd / ("mx_%s.route" % route.name)
            path.write_text("include %s\nexit 0\n" % route.route, encoding="utf-8", newline="\n")
        env = dict(os.environ)
        env.pop("ROUTE_PARAMS", None)
        if route.params:
            env["ROUTE_PARAMS"] = route.params
        r = subprocess.run([sys.executable, str(rd / "flatten.py"), str(path)], env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if r.returncode:
            return None, "flatten.py failed: " + r.stderr.decode(errors="replace").strip()[-160:]
        return path, hashlib.sha1(r.stdout).hexdigest()

    def run_env_text(self, role):
        """the effective environment a role's runs get beyond the matrix's own (--run-env and the profile it implies): part of the run cache key, so a
        modded run of a binary is never the cached control of the same binary (modproof2: control-cache separation)"""
        if role != "new":
            return ""
        env = {}
        for kv in (self.a.run_env or []):
            k, _, v = kv.partition("=")
            env[k] = v
        if env.get("P4PC_MODS_PACKAGE") and "P4PC_MODS_PROFILE" not in env:
            env["P4PC_MODS_PROFILE"] = "proof"
        return " ".join("%s=%s" % kv for kv in sorted(env.items()))

    def run_key(self, rev, route, tgt, flat_sha):
        fx = ""
        if route.fixture:
            fp = SAVES / ("%s.save.tar" % route.fixture)
            fx = sha256_file(fp)[:16] if fp.exists() else "missing"
        parts = [sha256_file(rev.bins[tgt]), flat_sha, fx, route.params, str(route.secs * (1 if tgt in NATIVE_LINUX else WINE_FACTOR)), route.end, "turbo2", "v2-pcm-hash",
                 "v3-env=" + self.run_env_text(rev.role)]
        if route.env:
            parts.append(" ".join("%s=%s" % kv for kv in sorted(route.env.items())))   # (only a route with an environment: the keys of the cached runs of the others stay)
        if rev.image:
            parts.append("image=" + rev.image)   # (the image's SDL3 / FFmpeg are what the game loads at run time; the default image keeps the keys of the runs cached before this option)
        return hashlib.sha1("|".join(parts).encode()).hexdigest()[:20]

    def make_jobs(self, rev, tgt):
        """the run records of one (commit, target): queued ones are returned, the ones that cannot run are marked `error`"""
        jobs = []
        for route in self.routes:
            if tgt not in route.targets:
                continue
            path, flat = self.flat[(rev.role, route.name)]
            rec = run_record(rev.role, route, tgt)
            self.runs[(rev.role, route.name, tgt)] = rec
            if path is None:
                rec.update(status="error", why=flat if rev.role == "new" else "not in the control: " + flat)
                continue
            if tgt not in rev.bins:
                rec.update(status="error", why="no %s binary of %s" % (tgt, rev.short))
                continue
            if route.fixture and not (SAVES / ("%s.save.tar" % route.fixture)).exists():
                rec.update(status="error", why="fixture %s.save.tar is not in %s" % (route.fixture, SAVES))
                continue
            pictures = "pictures" in route.sets and "story" not in route.sets and "smoke" not in route.sets
            rec.update(status="queued", script=str(path), flat=flat, pictures=pictures, key=None if pictures else self.run_key(rev, route, tgt, flat), rev=rev)
            jobs.append(rec)
        return jobs

    def tag(self, rec):
        return "%s-%s-%s-%s" % (self.tagbase, "n" if rec["role"] == "new" else "c", rec["route"], rec["target"])

    def cache_dir(self, rec):
        return CACHE / "runs" / rec["key"] if rec.get("key") else None

    def save_to_cache(self, rec, outp):
        d = self.cache_dir(rec)
        if d is None or self.run_env_text(rec["role"]):
            return                                   # only a CLEAN run (no --run-env) is ever cached: the cache serves controls only
        d.mkdir(parents=True, exist_ok=True)
        shutil.copy2(outp, d / "out.gz")
        (d / "run.json").write_text(json.dumps({k: v for k, v in rec.items() if k in ("rc", "game_rc", "audio", "audio_line", "host", "ran", "route", "target", "role", "flat")} | dict(commit=rec["rev"].sha, by=self.tagbase, saved=time.strftime("%Y-%m-%d %H:%M:%S"), clean=True, env="", key=rec["key"], out_sha256=sha256_file(outp)), indent=1))

    def run_one(self, rec):
        route = next(r for r in self.routes if r.name == rec["route"])
        rev, tgt, role = rec["rev"], rec["target"], rec["role"]
        rdir = self.ev / "runs" / role
        rdir.mkdir(parents=True, exist_ok=True)
        base = "%s-%s" % (route.name, tgt)
        outp = rdir / (base + ".out.gz")
        # the control may come from the cache (same binary, same script, same fixture: the game is deterministic, the cache says so with the run that made it)
        d = self.cache_dir(rec)
        meta = json.loads((d / "run.json").read_text()) if d is not None and (d / "run.json").exists() else {}
        # (not an entry this very matrix run wrote: a control with the commit's own binary would then be compared with itself; it is run again, which is a determinism check)
        # (only an entry that says it is clean, with no environment, under the very key, whose output is the bytes it recorded: anything else is run again)
        if (role == "ctl" and d is not None and not self.a.no_cache and not self.a.no_run_cache and (d / "out.gz").exists() and meta and meta.get("by") != self.tagbase
                and meta.get("clean") is True and meta.get("env") == "" and meta.get("key") == rec["key"] and meta.get("out_sha256") == sha256_file(d / "out.gz")):
            shutil.copy2(d / "out.gz", outp)
            if meta.get("audio_line"):
                (rdir / (base + ".audio.sha256")).write_text(meta["audio_line"] + "\n")
            rec.update(status="done", cached=meta.get("saved", "?"), cached_by=meta.get("by"), rc=meta.get("rc"), game_rc=meta.get("game_rc"), audio=meta.get("audio"), audio_line=meta.get("audio_line"),
                       host=meta.get("host", "?"), ran=meta.get("ran"))
            log("run  ctl %-9s %-3s: cached (%s)" % (route.name, tgt, rec["cached"]))
            return
        if role == "new" and self.reuse_ok(rec, route, base, rdir):
            return
        tag = self.tag(rec)
        secs = route.secs * (1 if tgt in NATIVE_LINUX else WINE_FACTOR)
        pic = rec["pictures"]
        env = self.env(rev)
        env["P4PC_TURBO"] = "1" if pic else "2"
        env["P4PC_INPUT_STATE_LOG"] = "1"
        env["P4PC_INPUT_SCRIPT"] = rec["script"].replace("\\", "/")
        if not pic:
            env["P4PC_AUDIO_DUMP"] = "a.wav"
        if role == "new":                        # --run-env: a dev switch of the commit's binaries only (the control is the baseline: its runs are cached by binary and route)
            for kv in (self.a.run_env or []):
                k, _, v = kv.partition("=")
                env[k] = v
            # a matrix run that names a rules package is a proof run (docs/p3/MODAPI-CONTRACTS.md 2.1: the game's default profile is player,
            # which refuses the dev/proof-only providers and events); --run-env P4PC_MODS_PROFILE=player makes the negative test
            if env.get("P4PC_MODS_PACKAGE") and "P4PC_MODS_PROFILE" not in env:
                env["P4PC_MODS_PROFILE"] = "proof"
        if route.params:
            env["ROUTE_PARAMS"] = route.params
        for k, v in route.env.items():
            env[k] = v.replace("@RUN@", "/orpheus/run/%s" % tag)
        cmd = [BASH, str(REMOTE / "rrun.sh"), "-t", str(secs), "-n", tag, "--no-wav", "--pictures" if pic else "--no-pictures"] + TARGETS[tgt]["rrun"] + ["--bin", str(rev.bins[tgt]).replace("\\", "/")]
        if route.fixture:
            cmd += ["--save-in", str(SAVES / ("%s.save.tar" % route.fixture)).replace("\\", "/")]
        logp = rdir / (base + ".log")
        t0 = time.time()
        sout = SHOTS / ("remote-%s.out" % tag)
        for attempt in (1, 2, 3):
            log("run  %s %-9s %-3s: start (%s, limit %ds%s)" % (role, route.name, tgt, tag, secs, "" if attempt == 1 else ", attempt %d" % attempt))
            popen_kw = {}
            if os.name != "nt":
                popen_kw["start_new_session"] = True
            with open(logp, "w", encoding="utf-8") as lf:
                p = subprocess.Popen(cmd, env=env, stdout=lf, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, **popen_kw)
                try:
                    rc = p.wait(timeout=secs + self.a.run_wait)
                except subprocess.TimeoutExpired:
                    rc = None
                    if os.name == "nt":
                        subprocess.run(["taskkill", "/F", "/T", "/PID", str(p.pid)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                    else:
                        os.killpg(p.pid, signal.SIGKILL)
                    p.wait()
            text = logp.read_text(encoding="utf-8", errors="replace")
            host = (re.findall(r"rrun\.sh: run host (\S+) ", text) or ["?"])[-1]
            if rc is None or sout.exists():
                break
            # no output at all: the host or the ssh session failed before the game ran (an upload race, a dropped connection): once more, up to three times
            log("run  %s %-9s %-3s: no output (rrun.sh rc=%d: %s)" % (role, route.name, tgt, rc, text.strip().splitlines()[-1][:100] if text.strip() else "empty log"))
            self.sweep(tag, pic, rdir, base, host)
            time.sleep(20)
        game_rc = (re.findall(r"p3pc exit code (\d+)", text) or [None])[-1]
        ran = (re.findall(r"rrun-remote: ran ([0-9.]+)s", text) or [None])[-1]
        if rc in (76, 77):                       # the disk guard (nothing ran) / the run's directory passed its cap (the game was killed): a failure of the harness, said as it is
            why = "disk guard (rrun.sh rc=76): ~/orpheus on %s is over %d GB" % (host, DISK_LIMIT_GB) if rc == 76 else "disk cap (rrun.sh rc=77): the run directory passed its cap and the game was killed"
            line = next((x for x in reversed(text.splitlines()) if "disk" in x.lower()), "")
            rec.update(status="error", why="%s (%s)" % (why, line.strip()[:160]), host=host)
            self.errors.append("run %s %s %s: %s" % (role, route.name, tgt, rec["why"]))
            self.sweep(tag, pic, rdir, base, host)
            return
        if rc is None:
            rec.update(status="error", why="killed after %ds (rrun.sh did not finish: no run host / slot?)" % (time.time() - t0), host=host)
            self.errors.append("run %s %s %s: %s" % (role, route.name, tgt, rec["why"]))
            self.sweep(tag, pic, rdir, base, host)
            return
        if not sout.exists():
            rec.update(status="error", why="no output of the run (rrun.sh rc=%d): %s" % (rc, text.strip().splitlines()[-1][:120] if text.strip() else "empty log"), host=host)
            self.errors.append("run %s %s %s: %s" % (role, route.name, tgt, rec["why"]))
            self.sweep(tag, pic, rdir, base, host)
            return
        with open(sout, "rb") as fi, gzip.open(outp, "wb", compresslevel=6) as fo:
            shutil.copyfileobj(fi, fo)
        audio, aline = None, None
        sa = SHOTS / ("remote-%s.audio.sha256" % tag)
        if sa.exists():
            aline = sa.read_text().strip().splitlines()[0] if sa.read_text().strip() else None
            audio = aline.split()[0] if aline else None
            shutil.copy2(sa, rdir / (base + ".audio.sha256"))
        crash = SHOTS / ("remote-%s.crash.log" % tag)
        if crash.exists() and crash.stat().st_size:
            shutil.copy2(crash, rdir / (base + ".crash.log"))
        rec.update(status="done", rc=rc, game_rc=int(game_rc) if game_rc is not None else None, audio=audio, audio_line=aline, host=host, ran=float(ran) if ran else None, wall=round(time.time() - t0))
        if pic:
            rec["shots"] = {}
            for f in sorted(SHOTS.glob("remote-%s_*.png" % tag)):
                nm = f.name[len("remote-%s_" % tag):-4]
                shutil.copy2(f, rdir / ("%s_%s.png" % (base, nm)))
                rec["shots"][nm] = str(rdir / ("%s_%s.png" % (base, nm)))
        if not pic:
            self.save_to_cache(rec, outp)
        self.sweep(tag, pic, rdir, base, host)
        log("run  %s %-9s %-3s: done on %s in %ds (game %ss, rc=%s, game exit %s)" % (role, route.name, tgt, host, time.time() - t0, ran, rc, game_rc))

    def reuse_ok(self, rec, route, base, rdir):
        """--reuse-new DIR: the commit's run of an earlier matrix run (an evidence directory) when that run was of the very same binary and the same flattened route (a nightly's runs serve a comparison with another control)"""
        if not self.a.reuse_new or rec["pictures"]:
            return False
        src = Path(self.a.reuse_new)
        try:
            old = json.loads((src / "matrix.json").read_text())
            osha = (old.get("builds") or {}).get("new-%s" % rec["target"], {}).get("sha256")
            if osha != sha256_file(rec["rev"].bins[rec["target"]]):
                return False
            f = src / "runs" / "new" / (base + ".out.gz")
            if not f.exists():
                return False
            shutil.copy2(f, rdir / (base + ".out.gz"))
            for ext in (".audio.sha256", ".log"):
                if (src / "runs" / "new" / (base + ext)).exists():
                    shutil.copy2(src / "runs" / "new" / (base + ext), rdir / (base + ext))
            sa = rdir / (base + ".audio.sha256")
            if not sa.exists() or not sa.read_text().split("\n")[0].rstrip().endswith(" pcm"):
                return False                    # an earlier matrix hashed the WAV file (header included): not comparable with the PCM hash of today's runs
            lg = (rdir / (base + ".log")).read_text(encoding="utf-8", errors="replace") if (rdir / (base + ".log")).exists() else ""
            gx = (re.findall(r"p3pc exit code (\d+)", lg) or [None])[-1]
            rec.update(status="done", reused=str(src), audio=sa.read_text().split()[0] if sa.exists() and sa.read_text().strip() else None, game_rc=int(gx) if gx else None,
                       host=(re.findall(r"rrun\.sh: run host (\S+) ", lg) or ["?"])[-1], rc=0)
            log("run  new %-9s %-3s: reused from %s" % (route.name, rec["target"], src.name))
            return True
        except (OSError, ValueError):
            return False

    def sweep(self, tag, pic, rdir, base, host=None):
        """this run's files out of the shots directory (the evidence is in the run's directory now) and its run directory, wine prefix and owner mark on the host (<picture-host> keeps 12 run directories otherwise):
        deleted the moment the results are copied, whatever the run did (Izanagi's 30 GB rule for ~/orpheus on every host)"""
        for f in SHOTS.glob("remote-%s[._]*" % tag):
            try:
                f.unlink()
            except OSError:
                pass
        if host and host != "?" and re.fullmatch(r"mx[0-9a-f]{5}-[nc]-[A-Za-z0-9]+-(lx|w32|w64|l64)", tag):
            subprocess.run(["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=15", host, "rm -rf orpheus/run/%s orpheus/run-owner/%s orpheus/wine/%s" % (tag, tag, tag)],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)

    def guard(self, fn, rec):
        try:
            fn(rec)
        except Exception as e:      # a harness failure is an INCOMPLETE, not a crash of the others
            rec.update(status="error", why="matrix.py: %s: %s" % (type(e).__name__, e))
            self.errors.append("run %s %s %s: %s" % (rec["role"], rec["route"], rec["target"], rec["why"]))
            log("run  %s %s %s: ERROR %s" % (rec["role"], rec["route"], rec["target"], rec["why"]))

    # -- analysis -------------------------------------------------------------------------------------------------------------------------------------------
    def load(self, rec, route):
        if rec["status"] != "done":
            return
        p = self.ev / "runs" / rec["role"] / ("%s-%s.out.gz" % (rec["route"], rec["target"]))
        info = read_out(p)
        rec["info"] = info
        rec["steps_n"] = len(info["steps"])
        rec["ends"] = info["end"] == route.end
        rec["end"] = info["end"]
        rec["flip"] = info["flip"]
        rec["traps"] = info["traps"]

    def compare(self, ra, rb):
        """compare two loaded runs the way compare.py does, plus the state lines and the audio: -> dict(identical, text, flipdiff, same_steps, states_equal, audio_equal)"""
        ia, ib = ra["info"], rb["info"]
        a, b = ia["steps"], ib["steps"]
        n = min(len(a), len(b))
        bad = next((i for i in range(n) if a[i][1] != b[i][1]), None)
        worst = max((abs(a[i][0] - b[i][0]) for i in range(n if bad is None else bad)), default=0)
        first = next((i for i in range(n if bad is None else bad) if a[i][0] != b[i][0]), None)
        sa, sb = ia["states"], ib["states"]
        sdiff = sum(1 for x, y in zip(sa, sb) if x != y) + abs(len(sa) - len(sb))
        sfirst = next((i for i, (x, y) in enumerate(zip(sa, sb)) if x != y), None)
        audio_eq = ra.get("audio") == rb.get("audio") and ra.get("audio") is not None
        out = dict(same_steps=bad is None and len(a) == len(b), order_ok=bad is None, flipdiff=worst, states_equal=sdiff == 0, state_diff=sdiff, audio_equal=audio_eq,
                   end_equal=ia["end"] == ib["end"], traps_equal=ia["traps"] == ib["traps"], final=(a[n - 1][0] - b[n - 1][0]) if n and bad is None else None)
        out["identical"] = (out["same_steps"] and worst == 0 and out["states_equal"] and audio_eq and out["end_equal"] and out["traps_equal"] and ra["flip"] == rb["flip"])
        parts = []
        if bad is not None:
            parts.append("first differing step %d: %r vs %r" % (bad, a[bad][1][:50], b[bad][1][:50]))
        elif len(a) != len(b):
            parts.append("steps %d vs %d" % (len(a), len(b)))
        if worst:
            parts.append("largest flip difference %d%s" % (worst, "" if first is None else " (first at step %d)" % first))
        if ra["flip"] != rb["flip"]:
            parts.append("final flip %d vs %d (%+d)" % (ra["flip"], rb["flip"], ra["flip"] - rb["flip"]))
        if not out["end_equal"]:
            parts.append("end %r vs %r" % (ia["end"], ib["end"]))
        if not out["traps_equal"]:
            parts.append("TRAP %d vs %d" % (ia["traps"], ib["traps"]))
        if sdiff:
            parts.append("%d state line(s) differ%s" % (sdiff, "" if sfirst is None else " (first at flip %s)" % (STATE.match(sa[sfirst]).group(1) if STATE.match(sa[sfirst]) else "?")))
        if not audio_eq:
            parts.append("audio %s vs %s" % ((ra.get("audio") or "-")[:12], (rb.get("audio") or "-")[:12]))
        out["text"] = "; ".join(parts) if parts else "identical"
        return out

    def compare_py(self, route, role, ta, tb):
        """tools/p3/routes/compare.py of the two runs, saved as evidence (its output is what the docs quote)"""
        pa = self.ev / "runs" / role / ("%s-%s.out.gz" % (route.name, ta))
        pb = self.ev / "runs" / role / ("%s-%s.out.gz" % (route.name, tb))
        tmp = self.ev / "tmp"
        tmp.mkdir(exist_ok=True)
        fa, fb = tmp / ("a-%s-%s-%s.out" % (role, route.name, ta)), tmp / ("b-%s-%s-%s.out" % (role, route.name, tb))
        for src, dst in ((pa, fa), (pb, fb)):
            if not dst.exists():
                with gzip.open(src, "rb") as fi, open(dst, "wb") as fo:
                    shutil.copyfileobj(fi, fo)
        r = subprocess.run([sys.executable, str(HERE / "routes" / "compare.py"), str(fa), str(fb)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        cd = self.ev / "compare"
        cd.mkdir(exist_ok=True)
        txt = r.stdout.replace(str(fa), "%s/%s-%s" % (role, route.name, ta)).replace(str(fb), "%s/%s-%s" % (role, route.name, tb))
        (cd / ("%s-%s-%s-vs-%s.txt" % (role, route.name, ta, tb))).write_text(txt, encoding="utf-8")
        return r.returncode, txt

    def analyze(self):
        res = {}
        for route in self.routes:
            row = dict(route=route, targets={}, xt={}, ctl={}, problems=[], regress=False, ctl_ok=None)
            for role in ("new", "ctl"):
                for tgt in route.targets:
                    rec = self.runs.get((role, route.name, tgt))
                    if rec:
                        self.load(rec, route)
            for tgt in route.targets:
                rec = self.runs.get(("new", route.name, tgt))
                if rec is None:
                    continue
                row["targets"][tgt] = rec
            row["pictures"] = "pictures" in route.sets and "story" not in route.sets and "smoke" not in route.sets
            # per-target verdict of the commit under test
            for tgt, rec in row["targets"].items():
                if rec["status"] != "done":
                    row["problems"].append(("incomplete", "%s: %s" % (tgt, rec.get("why", rec["status"])), tgt))
                    continue
                if not rec["ends"]:
                    row["problems"].append(("fail", "%s: ends %r, expected %r" % (tgt, rec["end"], route.end), tgt))
                if rec["traps"]:
                    row["problems"].append(("fail", "%s: %d TRAP line(s)" % (tgt, rec["traps"]), tgt))
                if not row["pictures"] and not rec.get("audio"):
                    row["problems"].append(("fail", "%s: no audio hash" % tgt, tgt))
            # across targets: the Linux run (or the first target that ran) is the reference
            done = [t for t in route.targets if t in row["targets"] and row["targets"][t]["status"] == "done"]
            if len(done) > 1 and row["pictures"]:
                # a pictures route on more than one target (lx and l64 on <picture-host>'s Radeon): the shots of each against the first target's, pixel for pixel
                ref = done[0]
                for t in done[1:]:
                    c = self.compare_pictures(row["targets"][ref], row["targets"][t])
                    row["xt"][t] = dict(ref=ref, pictures=True, **c)
                    if not c["identical"]:
                        row["problems"].append(("fail", "%s vs %s: %s" % (t, ref, c["text"]), t))
            elif len(done) > 1:
                ref = done[0]
                for t in done[1:]:
                    c = self.compare(row["targets"][ref], row["targets"][t])
                    _, ctext = self.compare_py(route, "new", ref, t)
                    c["compare_py"] = [l.strip() for l in ctext.strip().splitlines()][-2:]
                    row["xt"][t] = dict(ref=ref, **c)
                    if not c["identical"]:
                        row["problems"].append(("fail", "%s vs %s: %s" % (t, ref, c["text"]), t))
            # against the control
            if self.ctl:
                ok_ctl = True
                for tgt in route.targets:
                    rn, rc = self.runs.get(("new", route.name, tgt)), self.runs.get(("ctl", route.name, tgt))
                    if rc is None or rn is None:
                        continue
                    if rc["status"] != "done":
                        row["ctl"][tgt] = dict(identical=None, text="no control run: %s" % rc.get("why", rc["status"]))
                        continue
                    if rn["status"] != "done":
                        row["ctl"][tgt] = dict(identical=None, text="no run of the commit")
                        continue
                    if row["pictures"]:
                        row["ctl"][tgt] = self.compare_pictures(rn, rc)
                        continue
                    c = self.compare(rn, rc)
                    row["ctl"][tgt] = c
                    if not rc["ends"] or rc["traps"]:
                        ok_ctl = False
                # the control's own agreement across targets: a difference that the control has too is not a regression of the commit
                cdone = [t for t in route.targets if self.runs.get(("ctl", route.name, t)) and self.runs[("ctl", route.name, t)]["status"] == "done"]
                if len(cdone) > 1 and not row["pictures"]:
                    for t in cdone[1:]:
                        if not self.compare(self.runs[("ctl", route.name, cdone[0])], self.runs[("ctl", route.name, t)])["identical"]:
                            ok_ctl = False
                row["ctl_ok"] = ok_ctl and any(r["identical"] is not None for r in row["ctl"].values())
            row["known"], row["fixed"] = [], []
            if route.known:
                keep = []
                for pr in row["problems"]:
                    (row["known"] if pr[2] in route.known else keep).append(pr)
                row["problems"] = keep
                row["fixed"] = [t for t in route.known if t in row["targets"] and row["targets"][t]["status"] == "done" and not any(pr[2] == t for pr in row["known"])]
            res[route.name] = row
        # regression: passes on the control, fails on the commit
        for row in res.values():
            fails = [p for p in row["problems"] if p[0] == "fail"]
            if fails and row["ctl_ok"]:
                row["regress"] = True
        return res

    def compare_pictures(self, rn, rc):
        a, b = rn.get("shots", {}), rc.get("shots", {})
        names = sorted(set(a) | set(b))
        try:
            import numpy as np
            from PIL import Image
        except Exception:
            np = None
        parts, ident = [], True
        for nm in names:
            if nm not in a or nm not in b:
                parts.append("%s: only in %s" % (nm, "the commit" if nm in a else "the control"))
                ident = False
                continue
            if np is None:
                same = Path(a[nm]).read_bytes() == Path(b[nm]).read_bytes()
                if not same:
                    parts.append("%s: files differ" % nm)
                    ident = False
                continue
            x = np.asarray(Image.open(a[nm]).convert("RGB"), dtype=np.int16)
            y = np.asarray(Image.open(b[nm]).convert("RGB"), dtype=np.int16)
            if x.shape != y.shape:
                parts.append("%s: size %s vs %s" % (nm, x.shape, y.shape))
                ident = False
                continue
            d = np.abs(x - y)
            if d.any():
                ident = False
                parts.append("%s: %d pixels differ, largest channel difference %d" % (nm, int((d.max(axis=2) > 0).sum()), int(d.max())))
        return dict(identical=ident, text="%d shot(s) %s" % (len(names), "identical" if ident else "; ".join(parts)), shots=len(names))

    # -- report ---------------------------------------------------------------------------------------------------------------------------------------------
    def verdict(self, res):
        fails, regress, incomplete = [], [], []
        for name, row in res.items():
            for kind, text, _tgt in row["problems"]:
                (fails if kind == "fail" else incomplete).append((name, text))
            if row["regress"]:
                regress.append(name)
        changed = [n for n, r in res.items() if any(c.get("identical") is False for c in r["ctl"].values())]
        if self.errors and not incomplete:
            incomplete = [("matrix", e) for e in self.errors]
        strict_fail = self.a.strict and changed
        if regress:
            v = "FAIL"
        elif fails or strict_fail:
            v = "FAIL"
        elif incomplete or self.errors:
            v = "INCOMPLETE"
        else:
            v = "PASS"
        return v, fails, regress, incomplete, changed

    def xt_cell(self, row, tgt):
        if tgt not in row["xt"]:
            return "(reference)" if row["xt"] and tgt == next(iter(row["xt"].values()))["ref"] else "-"
        x = row["xt"][tgt]
        if x["identical"]:
            return x["text"] if x.get("pictures") else "flip diff 0; state = ; audio ="
        return x["text"]

    def write_reports(self, res, v, fails, regress, incomplete, changed):
        hdr = ["route", "target", "ends?", "exit", "steps", "final flip", "TRAP", "audio sha256", "vs Linux (flips / state / audio)", "vs control"]
        rows = []
        for name, row in res.items():
            route = row["route"]
            for tgt in route.targets:
                rec = row["targets"].get(tgt)
                if rec is None:
                    continue
                if rec["status"] != "done":
                    rows.append([name, tgt, "NO RUN", "-", "-", "-", "-", "-", "-", rec.get("why", rec["status"])[:120]])
                    continue
                ends = "yes" if rec["ends"] else "NO (%s)" % rec["end"][:60]
                ctl = row["ctl"].get(tgt)
                if ctl is None:
                    cs = "-" if self.ctl else "(no control)"
                elif ctl["identical"]:
                    cs = ctl["text"] if row["pictures"] else "identical" + (" (cached)" if self.runs.get(("ctl", name, tgt), {}).get("cached") else "")
                else:
                    cs = ("DIFF: " if ctl["identical"] is False else "") + ctl["text"]
                gx = rec.get("game_rc")
                rows.append([name, tgt, ends, "-" if gx is None else str(gx), str(rec["steps_n"]), "{:,}".format(rec["flip"]), str(rec["traps"]),
                             "(shots)" if row["pictures"] else (rec.get("audio") or "-")[:12], self.xt_cell(row, tgt), cs])
        known = [(n, t, res[n]["route"].known.get(g, "")) for n, r in res.items() for _k, t, g in r["known"]]
        fixed = [(n, g) for n, r in res.items() for g in r["fixed"]]
        self.nknown = len(known)
        nruns = sum(1 for r in self.runs.values() if r["role"] == "new" and r["status"] == "done")
        ntot = sum(1 for r in self.runs.values() if r["role"] == "new")
        el = time.time() - self.t0
        head = "MATRIX %s" % v
        if v == "PASS":
            head += ": %d route(s) x %s: every route ends as expected, 0 TRAP lines, cross-target identical (compare.py largest flip difference 0, state lines and audio equal)" % (len(res), ",".join(self.targets))
            head += "; vs control: %s" % ("identical" if self.ctl and not changed else ("none" if not self.ctl else "%d route(s) CHANGED" % len(changed)))
            if known:
                head += "; %d KNOWN failure(s) of %s listed below, not counted" % (len(known), ", ".join(sorted({k[0] for k in known})))
        elif v == "FAIL":
            if regress:
                head += ": REGRESSION in %s (passes on the control %s, fails on %s)" % (", ".join(regress), self.ctl.short, self.new.short)
            elif fails:
                head += ": %d problem(s) in %s" % (len(fails), ", ".join(sorted({f[0] for f in fails})))
            else:
                head += ": --strict and %d route(s) differ from the control: %s" % (len(changed), ", ".join(changed))
        else:
            head += ": %d problem(s) with the harness (%s)" % (len(self.errors or incomplete), "; ".join((self.errors or [t for _, t in incomplete])[:2])[:200])
        L = [head]
        L.append("commit  %s  %s  (tree %s)" % (self.new.sha, self.new.subject, self.new.tree[:10]))
        if self.ctl:
            L.append("control %s  %s  (tree %s)%s" % (self.ctl.sha, self.ctl.subject, self.ctl.tree[:10], "  SAME TREE as the commit" if self.ctl.tree == self.new.tree else ""))
            if self.a.routes_from == "each":
                diff = self.route_text_diff()
                if diff:
                    L.append("route files that differ between the commit and the control (each ran its own): %s" % ", ".join(diff))
        for n in sorted(set(self.notes)):
            L.append("note: " + n)
        L.append("set %s%s; targets %s; %d of %d run(s) of the commit finished; %d s; evidence %s" % (self.a.set if not self.a.routes else "routes " + self.a.routes, "", ",".join(self.targets), nruns, ntot, el, str(self.ev)))
        for t in self.targets:
            for rev in [self.new] + ([self.ctl] if self.ctl else []):
                b = self.builds.get((rev.role, t))
                if b:
                    L.append("build %-3s %-3s sha256 %s  %s" % (rev.role, t, b["sha256"][:12], "cached" if b.get("cached") else ("prebuilt " + b["prebuilt"] if b.get("prebuilt") else "built on %s in %ds" % (b.get("host"), b.get("secs", 0)))))
        if regress:
            L.append("")
            L.append("REGRESSED (pass on the control, fail on the commit):")
            for n in regress:
                L.append("  %s: %s" % (n, "; ".join(t for k, t, _g in res[n]["problems"] if k == "fail")[:300]))
        if fails and not regress:
            L.append("")
            L.append("FAILED:")
            for n, t in fails:
                L.append("  %s: %s" % (n, t[:300]))
        elif fails:
            L.append("FAILED (all):")
            for n, t in fails:
                L.append("  %s: %s" % (n, t[:300]))
        if known:
            L.append("")
            L.append("KNOWN (a `known` column of tools/p3/matrix-routes.tsv names them; not counted by the verdict):")
            for n, t, why in known:
                L.append("  %s: %s   [%s]" % (n, t[:240], why[:200]))
        if fixed:
            L.append("")
            L.append("FIXED? (a known failure that passes now: drop its `known` entry): " + ", ".join("%s %s" % f for f in fixed))
        if incomplete:
            L.append("")
            L.append("NOT RUN:")
            for n, t in incomplete:
                L.append("  %s: %s" % (n, t[:300]))
        if self.errors:
            for e in self.errors:
                L.append("error: " + e)
        if changed:
            L.append("")
            L.append("CHANGED against the control (%d route(s)):" % len(changed))
            for n in changed:
                for t, c in res[n]["ctl"].items():
                    if c.get("identical") is False:
                        L.append("  %s %s: %s" % (n, t, c["text"][:300]))
        L.append("")
        rows = [[c if len(c) <= 100 else c[:97] + "..." for c in r] for r in rows]       # the full text of a long cell is in the sections above and in compare/
        w = [max(len(h), *(len(r[i]) for r in rows)) if rows else len(h) for i, h in enumerate(hdr)]
        fmt = lambda r: "| " + " | ".join(c.ljust(w[i]) for i, c in enumerate(r)) + " |"
        L.append(fmt(hdr))
        L.append("|" + "|".join("-" * (w[i] + 2) for i in range(len(hdr))) + "|")
        for r in rows:
            L.append(fmt(r))
        text = "\n".join(L) + "\n"
        (self.ev / "summary.txt").write_text(text, encoding="utf-8", newline="\n")
        (self.ev / "matrix.md").write_text("\n".join(L[L.index(fmt(hdr)):]) + "\n", encoding="utf-8", newline="\n")
        with open(self.ev / "matrix.tsv", "w", encoding="utf-8", newline="\n") as f:
            f.write("\t".join(hdr) + "\n")
            for r in rows:
                f.write("\t".join(r) + "\n")
        j = dict(known=[list(k) for k in known], fixed=[list(f) for f in fixed], verdict=v, commit=self.new.sha, tree=self.new.tree, control=self.ctl.sha if self.ctl else None, control_tree=self.ctl.tree if self.ctl else None, set=self.a.set, targets=self.targets,
                 regressed=regress, changed=changed, failed=[list(f) for f in fails], errors=self.errors, seconds=round(el), evidence=str(self.ev),
                 builds={"%s-%s" % k: v_ for k, v_ in self.builds.items()},
                 runs={"%s/%s/%s" % k: dict({x: r.get(x) for x in ("status", "rc", "game_rc", "cached", "cached_by", "reused", "key", "flat", "host", "audio", "why")},
                                             env=self.run_env_text(k[0]), binary=self.builds.get((k[0], k[2]), {}).get("sha256"),
                                             out_sha256=sha256_file(self.ev / "runs" / k[0] / ("%s-%s.out.gz" % (k[1], k[2]))) if (self.ev / "runs" / k[0] / ("%s-%s.out.gz" % (k[1], k[2]))).exists() else None)
                       for k, r in sorted(self.runs.items())},
                 routes_from=self.a.routes_from, no_run_cache=bool(self.a.no_run_cache), run_env=sorted(self.a.run_env or []),
                 routes={n: dict(targets={t: {k: r.get(k) for k in ("status", "end", "ends", "game_rc", "steps_n", "flip", "traps", "audio", "host", "ran", "why")} for t, r in row["targets"].items()},
                                 xt={t: {k: x.get(k) for k in ("identical", "flipdiff", "states_equal", "audio_equal", "text", "compare_py")} for t, x in row["xt"].items()},
                                 ctl={t: {k: c.get(k) for k in ("identical", "text")} for t, c in row["ctl"].items()}) for n, row in res.items()})
        (self.ev / "matrix.json").write_text(json.dumps(j, indent=1), encoding="utf-8", newline="\n")
        (self.ev / "summary-line.txt").write_text(self.summary_line(v, res, regress, fails, changed) + "\n", encoding="utf-8", newline="\n")
        return text

    def summary_line(self, v, res, regress, fails, changed):
        ctl = " control %s" % self.ctl.short if self.ctl else ""
        if v == "PASS":
            what = "%d routes x %s all end, cross-target 0, audio identical" % (len(res), "+".join(self.targets))
            what += "; vs control %s" % ("identical" if self.ctl and not changed else "-" if not self.ctl else "CHANGED: " + ",".join(changed))
            if getattr(self, "nknown", 0):
                what += "; %d known failure(s) not counted" % self.nknown
        elif regress:
            what = "REGRESSION: " + ", ".join(regress)
        elif fails:
            what = "FAIL: " + ", ".join(sorted({f[0] for f in fails}))
        else:
            what = "INCOMPLETE: " + "; ".join(self.errors)[:160]
        return "%s %s %s%s set=%s %s (%ds)" % (time.strftime("%Y-%m-%d %H:%M"), v, self.new.short, ctl, self.a.set if not self.a.routes else self.a.routes, what, time.time() - self.t0)

    def route_text_diff(self):
        out = []
        if not self.ctl or not self.new.routes_dir or not self.ctl.routes_dir:
            return out
        for r in self.routes:
            a, b = self.new.routes_dir / r.route, self.ctl.routes_dir / r.route
            if a.exists() and b.exists() and a.read_bytes() != b.read_bytes():
                out.append(r.route)
        # fragments (lib/) change a route without touching its file
        la, lb = self.new.routes_dir / "lib", self.ctl.routes_dir / "lib"
        if la.exists() and lb.exists():
            ch = sorted(p.name for p in la.glob("*.route") if (lb / p.name).exists() and p.read_bytes() != (lb / p.name).read_bytes())
            if ch:
                out.append("lib/(%s)" % ",".join(ch[:6]) + ("..." if len(ch) > 6 else ""))
        return out

    # -- cleanup --------------------------------------------------------------------------------------------------------------------------------------------
    def clean_homes(self):
        """the matrix's build homes on the hosts: removed under the host's build lock (never while another build holds it)"""
        for host in sorted(h for h in self.hosts_used if h != "?"):
            rhome = ("orpheus/" if host in PREFIXED_HOSTS else "") + MATRIX_HOME
            if not re.fullmatch(r"(orpheus/)?orpheus-matrix[A-Za-z0-9._-]*", rhome):
                continue
            cmd = "mkdir -p $HOME/orpheus && exec 9>$HOME/orpheus/.build.lock && flock -n 9 && rm -rf $HOME/%s && echo removed || echo busy" % rhome
            r = subprocess.run(["ssh", "-o", "BatchMode=yes", host, cmd], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            log("clean %s:~/%s: %s" % (host, rhome, r.stdout.strip() or r.stderr.strip()[:100]))

    # -- disk ---------------------------------------------------------------------------------------------------------------------------------------------
    def disk_note(self, label):
        """`du -sx ~/orpheus` of every build / run host into the log and disk.txt of the evidence directory (Izanagi's rule: under 30 GB on every host; rrun-remote.sh / rbuild-remote.sh refuse to start above 25)"""
        hosts = []
        for h in BUILD_HOSTS + os.environ.get("ORPHEUS_RUN_HOSTS", "").split():
            if h not in hosts:
                hosts.append(h)
        lines = []
        for h in hosts:
            try:
                r = subprocess.run(["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=8", h, "du -sxm $HOME/orpheus | cut -f1"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                   text=True, timeout=60)
                mb = int(r.stdout.split()[0])
                lines.append("%s: ~/orpheus %.1f GB%s" % (h, mb / 1024, "  (OVER the %d GB limit: no run or build starts there)" % DISK_LIMIT_GB if mb > DISK_LIMIT_GB * 1024 else ""))
            except (OSError, ValueError, IndexError, subprocess.TimeoutExpired):
                lines.append("%s: no answer" % h)
        log("disk %s: %s" % (label, "; ".join(lines)))
        try:
            with open(self.ev / "disk.txt", "a", encoding="utf-8") as f:
                f.write("%s %s: %s\n" % (time.strftime("%Y-%m-%d %H:%M:%S"), label, "; ".join(lines)))
        except OSError:
            pass

    def tidy_homes(self):
        """the default cleaning (`--clean-homes` removes the matrix's whole home, `--no-clean-homes` nothing; MATRIX_TIDY_DRY=1 only lists), on every build host under the host's build lock (never while another build holds it):
        the matrix's own home is capped at MATRIX_HOME_MAX_GB (the oldest build directories go first) but never aged out, every other build home (a directory with bin/rbuild-remote.sh) that no build has used for MATRIX_HOME_DAYS
        (a day) is removed (a home is a cache: the next rbuild.sh makes it again, cold), and the leftovers of killed runs (the matrix's own run directories, tags mx*, and any wine prefix) older than 3 hours with no container of that name go.
        Run directories of other users are never touched."""
        for host in BUILD_HOSTS:
            rhome = ("orpheus/" if host in PREFIXED_HOSTS else "") + MATRIX_HOME
            if not re.fullmatch(r"(orpheus/)?orpheus-matrix[A-Za-z0-9._-]*", rhome):
                continue
            script = TIDY_SH % dict(rhome=rhome, minutes=int(HOME_DAYS * 1440), capmb=int(HOME_MAX_GB * 1024), dry=1 if os.environ.get("MATRIX_TIDY_DRY") == "1" else 0)
            try:
                # (bytes in and out: text mode would send the script with CRLF line ends from Windows)
                r = subprocess.run(["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=15", host, "bash -s"], input=script.encode(), stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=600)
                out = (r.stdout.decode(errors="replace").strip() or r.stderr.decode(errors="replace").strip()[:200]).replace("\n", "; ")
            except (OSError, subprocess.TimeoutExpired) as e:
                out = "no answer (%s)" % type(e).__name__
            log("tidy %s:~/%s: %s" % (host, rhome, out or "nothing to do"))

    def finish_files(self):
        shutil.rmtree(self.ev / "tmp", ignore_errors=True)
        for rev in [self.new, self.ctl]:
            if rev and rev.routes_dir:
                root = self.ev / "routes" / rev.role
                if root.exists():
                    with tarfile.open(self.ev / ("routes-%s-%s.tar.gz" % (rev.role, rev.short)), "w:gz") as t:
                        t.add(root, arcname="routes-%s" % rev.role)
                    shutil.rmtree(self.ev / "routes", ignore_errors=True)
        b = self.ev / "build"
        if b.exists():
            for f in list(b.glob("p3pc-mx-*")):
                if not f.name.endswith(".info"):
                    f.unlink()       # the binaries live in the cache, not in the evidence
        prune_cache()

    # -- main -----------------------------------------------------------------------------------------------------------------------------------------------
    def reanalyze(self):
        """rewrite the reports of an evidence directory (--out DIR) from its runs/ files: after a change of the manifest (`known`) or of the analysis"""
        old = json.loads((self.ev / "matrix.json").read_text()) if (self.ev / "matrix.json").exists() else {}
        self.builds = {}
        for k, b in (old.get("builds") or {}).items():
            role, _, tgt = k.partition("-")
            self.builds[(role, tgt)] = b
        for role in ("new", "ctl"):
            if role == "ctl" and not self.ctl:
                continue
            for route in self.routes:
                for tgt in route.targets:
                    if tgt not in self.targets:
                        continue
                    base = "%s-%s" % (route.name, tgt)
                    f = self.ev / "runs" / role / (base + ".out.gz")
                    rec = run_record(role, route, tgt)
                    self.runs[(role, route.name, tgt)] = rec
                    if not f.exists():
                        rec.update(status="error", why="no run in the evidence directory")
                        continue
                    sa = self.ev / "runs" / role / (base + ".audio.sha256")
                    lg = self.ev / "runs" / role / (base + ".log")
                    text = lg.read_text(encoding="utf-8", errors="replace") if lg.exists() else ""
                    gx = (re.findall(r"p3pc exit code (\d+)", text) or [None])[-1]
                    pic = "pictures" in route.sets and "story" not in route.sets and "smoke" not in route.sets
                    rec.update(status="done", audio=sa.read_text().split()[0] if sa.exists() and sa.read_text().strip() else None, game_rc=int(gx) if gx else None,
                               host=(re.findall(r"rrun\.sh: run host (\S+) ", text) or ["?"])[-1], pictures=pic)
                    if pic:
                        rec["shots"] = {p.name[len(base) + 1:-4]: str(p) for p in sorted((self.ev / "runs" / role).glob(base + "_*.png"))}
        res = self.analyze()
        v, fails, regress, incomplete, changed = self.verdict(res)
        text = self.write_reports(res, v, fails, regress, incomplete, changed)
        shutil.rmtree(self.ev / "tmp", ignore_errors=True)
        print(text, end="")
        return {"PASS": 0, "FAIL": 1, "INCOMPLETE": 2}[v]

    def main(self):
        global _logf
        if self.a.reanalyze:
            return self.reanalyze()
        self.ev.mkdir(parents=True, exist_ok=True)
        _logf = open(self.ev / "matrix.log", "a", encoding="utf-8")
        log("matrix: commit %s (%s)%s; set %s; targets %s; evidence %s" % (self.new.short, self.new.subject, "; control %s" % self.ctl.short if self.ctl else "; no control", self.a.set, ",".join(self.targets), self.ev))
        if self.new.image or (self.ctl and self.ctl.image):
            log("matrix: images: commit %s, control %s" % (self.new.image or "default", (self.ctl.image or "default") if self.ctl else "-"))
            self.notes.append("images: the commit is built and run in %s, the control in %s" % (self.new.image or "the default image", (self.ctl.image or "the default image") if self.ctl else "-"))
        self.disk_note("start")
        self.new.stage_routes(self.ev / "routes" / "new")
        if self.ctl:
            self.ctl.stage_routes(self.ev / ("routes") / "ctl")
            if self.a.routes_from == "new":
                # the control runs the routes of the commit under test: only the build differs
                shutil.rmtree(self.ctl.routes_dir)
                shutil.copytree(self.new.routes_dir, self.ctl.routes_dir)
        if self.a.dry_run:
            for r in self.routes:
                log("  route %-9s %-12s %-26s fixture %-26s %4ds %s targets %s" % (r.name, ",".join(r.sets), r.route, r.fixture or "-", r.secs, r.end, ",".join(r.targets)))
            return 0
        ok = self.pipeline()
        if not ok:
            log("matrix: a build failed: the runs of the targets that did build went on")
        res = self.analyze()
        v, fails, regress, incomplete, changed = self.verdict(res)
        text = self.write_reports(res, v, fails, regress, incomplete, changed)
        if self.a.clean_homes:
            self.clean_homes()
        elif not self.a.no_clean_homes:
            self.tidy_homes()
        self.disk_note("end")
        self.finish_files()
        print(text, end="")
        return {"PASS": 0, "FAIL": 1, "INCOMPLETE": 2}[v]


def dir_bytes(p):
    n = 0
    for root, _dirs, files in os.walk(p):
        for f in files:
            try:
                n += os.path.getsize(os.path.join(root, f))
            except OSError:
                pass
    return n


def prune_cache(keep_bins=10, keep_days=30, max_gb=None):
    """the cache's limits: the 10 newest binaries, runs for 30 days, and CACHE_MAX_GB in all (bins/ and runs/; the oldest entries go first, runs before binaries)"""
    max_gb = CACHE_MAX_GB if max_gb is None else max_gb
    try:
        bins = CACHE / "bins"
        if bins.exists():
            ds = sorted((d for d in bins.iterdir() if d.is_dir()), key=lambda d: d.stat().st_mtime, reverse=True)
            for d in ds[keep_bins:]:
                shutil.rmtree(d, ignore_errors=True)
        runs = CACHE / "runs"
        if runs.exists():
            old = time.time() - keep_days * 86400
            for d in runs.iterdir():
                if d.is_dir() and d.stat().st_mtime < old:
                    shutil.rmtree(d, ignore_errors=True)
        total = dir_bytes(CACHE) if CACHE.exists() else 0
        for sub in ("runs", "bins"):
            base = CACHE / sub
            if total <= max_gb * 2**30 or not base.exists():
                continue
            for d in sorted((x for x in base.iterdir() if x.is_dir()), key=lambda x: x.stat().st_mtime):
                if total <= max_gb * 2**30:
                    break
                total -= dir_bytes(d)
                shutil.rmtree(d, ignore_errors=True)
                log("cache: over %.1f GB: removed %s/%s" % (max_gb, sub, d.name))
    except OSError:
        pass


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.strip().split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--commit", default="HEAD", help="the commit under test (default HEAD)")
    ap.add_argument("--control", default="default", help="the control commit (default origin/main, `none` when the commit is origin/main or for no control)")
    ap.add_argument("--set", default="smoke", help="smoke | story | pictures | all | a comma list of sets (default smoke)")
    ap.add_argument("--routes", default="", help="only these routes of tools/p3/matrix-routes.tsv (comma list of names)")
    ap.add_argument("--targets", default="lx,w32,w64,l64", help="comma list of lx (Linux i386), w32, w64, l64 (Linux x86-64)")
    ap.add_argument("--out", default="", help="the evidence directory (default $ORPHEUS_WORK/orpheus-evidence/matrix/<stamp>-<commit>[-vs-<control>])")
    ap.add_argument("--jobs", type=int, default=3, help="game runs at once (default 3; the hosts' slots and the busy gate are rrun.sh's)")
    ap.add_argument("--build-jobs", type=int, default=2, help="builds at once (default 2: the two build hosts)")
    ap.add_argument("--build-wait", type=int, default=3 * 3600, help="how long a build may wait for a free host, seconds (default 3 h)")
    ap.add_argument("--run-wait", type=int, default=2 * 3600, help="how long a run may wait for a run host and slot beyond its own limit, seconds (default 2 h)")
    ap.add_argument("--bin", action="append", metavar="TARGET=FILE", help="a binary of the commit under test that somebody else built (lx, w32, w64, l64; repeatable): used as it is, not built and not cached (the run cache is keyed by its sha256 all the same)")
    ap.add_argument("--control-bin", action="append", metavar="TARGET=FILE", help="the same for the control")
    ap.add_argument("--routes-from", choices=["each", "new"], default="each", help="each: the control runs the route files of its own commit (default); new: the control runs the commit's route files")
    ap.add_argument("--image", default="", help="the container image the commit is built and run in (default: the hosts' localhost/p4pc-ci), e.g. one built from the commit's changed ci/Dockerfile; "
                    "only the hosts that have it build and run (ORPHEUS_BUILD_HOSTS / ORPHEUS_RUN_HOSTS); its binaries and runs are cached apart from the default image's")
    ap.add_argument("--control-image", default="", help="the same for the control")
    ap.add_argument("--run-env", action="append", metavar="VAR=VAL", help="an environment variable for the COMMIT's game runs (repeatable; e.g. P4PC_PORT_ARENA=6, a dev switch of the binary under test); the control's runs do not get it")
    ap.add_argument("--mask-readouts", action="store_true", help="drop the input script's battle-menu readout (menu= wheel= skill= item= pers= turn= tgt= ready=: the battle panel's work area, read whether or not it is initialised or still alive) from the state lines before they are compared; "
                    "default off (the runs' own text); the result of a run is not changed, only what counts as a state-line difference")
    ap.add_argument("--no-run-cache", action="store_true", help="never serve a control run from the run cache (a FRESH control; the binaries may still come from the cache); its clean runs are still saved")
    ap.add_argument("--no-cache", action="store_true", help="rebuild and rerun the control too (the cache only serves the control; the commit's own runs are always made)")
    ap.add_argument("--clean-homes", action="store_true", help="remove the matrix's whole build home on the hosts at the end (the next run's builds are cold then); by default the build directories unused for a day, "
                    "whatever is over MATRIX_HOME_MAX_GB (6), and the leftovers of killed runs go (tidy_homes)")
    ap.add_argument("--no-clean-homes", action="store_true", help="do not tidy the matrix's build home at the end")
    ap.add_argument("--strict", action="store_true", help="a route that differs from the control fails the run (default: it is reported as CHANGED)")
    ap.add_argument("--reuse-new", metavar="DIR", help="take the commit's runs from this earlier evidence directory when its binary is the same (sha256) instead of running them again (a comparison of an earlier nightly with another control)")
    ap.add_argument("--reanalyze", action="store_true", help="rewrite the reports of the evidence directory given with --out from its runs/ (after a change of the manifest or the analysis); nothing is built or run")
    ap.add_argument("--dry-run", action="store_true", help="stage the routes and print the plan; build and run nothing")
    a = ap.parse_args(argv)
    global MASK_READOUTS
    MASK_READOUTS = a.mask_readouts
    m = Matrix(a)
    try:
        return m.main()
    finally:
        if _logf:
            _logf.close()


if __name__ == "__main__":
    sys.exit(main())
