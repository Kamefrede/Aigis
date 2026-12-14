#!/usr/bin/env python3
"""modproof.py: ONE command that proves a mod API increment (docs/p3/MODPROOF.md; REVIEW §8 "0b proof harness"; stage-0 review §2).

    python tools/p3/modproof.py freeze   --increment 0b --out DIR [--commit REV] [--control REV] [--cases a,b] [--routes r] [--targets t]
    python tools/p3/modproof.py run      --increment 0b --out DIR [...as freeze] [--jobs N] [--rerun] [--release]
    python tools/p3/modproof.py evaluate --out DIR [--oracle FILE] [--release]        STRICTLY OFFLINE: reads, verifies, judges; writes only a judgment
    python tools/p3/modproof.py needs    --increment 0b                               the capability gate of every case on every target
    python tools/p3/modproof.py selftest                                              the judge's own negative tests (no build, no run)
    python tools/p3/modproof.py needs-fixtures DIR                                    p3.need documents + the Python verdict (the host test compares C)

The three steps and what each may touch:
 1. FREEZE (once): DIR/inputs.json, canonical, never overwritten with other content (a second freeze must produce the same bytes or it is
    refused). It pins: the manifest bytes (validated by the closed schema tools/p3/modproof_schema.py), commit + control SHAs and trees,
    every route's row, git blob and FLATTENED text (includes resolved, ROUTE_PARAMS applied: sha1 as the matrix keys runs, sha256), the
    starting saves (sha256), the packages, every case's full effective environment (profile included), the capability catalogue of the
    commit (and the tools copy's must be the same), the toolchain/target flags of every target, the sha256 of the harness and runner
    files (modproof, schema, modwire, matrix, rrun/rbuild), the scope (a subset of cases/routes/targets is recorded and can never earn a
    release verdict), the contract and wire versions.
 2. RUN: verifies a re-derived freeze equals inputs.json, then runs every case as one tools/p3/matrix.py run (always --routes-from new:
    both sides run the commit's flattened route; the first runnable case gets a FRESH control, --no-run-cache) and writes, per case,
    DIR/artifacts/<case>.json once: the gate prediction per target, the sha256 of matrix.json and of every run output and audio line,
    the binaries (and for a build variant the cmake flags and whether the binary contains the mod host's log strings).
 3. EVALUATE: no git, no build, no host. Reads inputs.json (checked against inputs.sha256), artifacts and run files (checked against the
    artifact hashes), refuses mixed pins (another commit/control/tree, another binary of the same role and target between cases,
    another flattened route), missing or changed files; derives p3.receipt v2 documents and the verdicts and writes them to
    DIR/judgments/<stamp>-<an earlier batch>/ (judgment.json, summary.txt, receipts/). The oracle (the manifest) is the frozen one unless
    --oracle names another file: its sha256 is in the judgment, separate from the inputs.

What is judged (stage-0 review §2 items 3-5):
 - IDENTITY at matrix strength or stronger, on both sides: process exit 0 (the game's exit code, not script text), the route's end, no
   TRAP, nonempty step and state ledgers, audio present; then per-step (flip, label) identical, final flip, every state line, audio, end.
   The control must itself be valid and identical in every case that ran it (a control that differs between cases is a FAIL).
   Canonical semantics are compared across targets in EVERY case.
 - INTENDED change: the changed routes differ, the unchanged route does not, and on every changed route and target the first line that
   differs from the armed (noop) run's decision/trace stream is an ACCEPT of the named site whose input equals the noop's DEFER, with
   no step or state line before its flip differing from the control.
 - DELIVERIES (witnesses) are callback RETURNS: `p3mod: ret ev <event>` (logged after a subscribed provider's event callback returned)
   and `p3mod: dec <decision> ... <OUTCOME>` (after the decision callback returned). `p3mod: ev` lines (captures, written before the
   subscription test) and `p3mod: T` trace lines are DIAGNOSTICS, never deliveries. A run that does not end as its route says delivers
   nothing. Required minima per delivery route and target, required absences (a noop never ACCEPTs), the exact package id + digest
   + profile + plan of an active run, the exact refusal line of a refused run.
 - AVAILABILITY: the gate is predicted per case with the case's OWN profile; an unexpected refusal or grant is a FAIL; a case marked
   unavailable runs only as its negative test and its release role stays UNMET. A release verdict needs every release role PASS on the
   full scope; UNAVAILABLE and DEFERRED roles and unmeasured evidence are named. The smoke verdict says whether what ran passed.

summary.txt line 1: `MODPROOF SMOKE PASS|FAIL|INCOMPLETE ...`, line 2: `MODPROOF RELEASE PASS|UNMET ... (unmet: ...)`.
Exit: 0 smoke PASS, 1 FAIL, 2 INCOMPLETE; with --release, 3 when the release verdict is not PASS."""
import argparse
import datetime
import gzip
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
from io import BytesIO
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = Path(os.environ.get("MATRIX_REPO", str(HERE.parent.parent)))
sys.path.insert(0, str(HERE))
import modwire  # noqa: E402
import modproof_schema as schema  # noqa: E402
import modcaps_gen  # noqa: E402

CAPS = HERE.parent.parent / "config" / "modapi" / "capabilities.tsv"
PROOF_DIR = HERE.parent.parent / "config" / "modapi" / "proof"
WORK = os.environ.get("ORPHEUS_WORK", os.path.expanduser("~/orpheus-work"))   # the local work area (docs/p3/REMOTE.md "Configuration")
SAVES = Path(os.environ.get("ORPHEUS_SAVES", os.path.join(WORK, "orpheus-saves")))
EVIDENCE = Path(os.environ.get("MODPROOF_EVIDENCE", os.path.join(WORK, "orpheus-evidence", "modproof")))
CACHE = Path(os.environ.get("MODPROOF_CACHE", str(EVIDENCE / "cache")))
BASH = shutil.which("bash") or "C:/Program Files/Git/bin/bash.exe"
TARGET_BITS = dict(modcaps_gen.TARGETS)
PROFILE_BITS = dict(modcaps_gen.PROFILES)
CONTRACT = (1, 1)                # the bundle "contracts 1.1" (modcaps.h MC_CONTRACT_MAJOR/MINOR; MODAPI-CONTRACTS.md §2, §12)
HARNESS = 2                     # the harness format: inputs.json / artifacts / judgments of this file
TOOL_FILES = ("tools/p3/modproof.py", "tools/p3/modproof_schema.py", "tools/p3/modwire.py", "tools/p3/modcaps_gen.py", "tools/p3/matrix.py",
              "tools/p3/matrix-routes.tsv", "tools/p3/remote/rrun.sh", "tools/p3/remote/rrun-remote.sh", "tools/p3/remote/rrun-wine.sh",
              "tools/p3/remote/rbuild.sh", "tools/p3/remote/rbuild-remote.sh", "tools/p3/remote/rrun-slot.sh")

EV_RE = re.compile(r"^p3mod: ev (\S+) b=")
RET_RE = re.compile(r"^p3mod: ret ev (\S+) b=")
DEC_RE = re.compile(r"^p3mod: dec (\S+) .* in=(-?\d+) out=(-?\d+) (ACCEPT|DEFER|ERROR)$")
T_RE = re.compile(r"^p3mod: T f=(\d+) (?:b=\d+ )?(\S+)")
ACTIVE_RE = re.compile(r"^p3mod: package (\S+) v(\d+) active \(sha256 ([0-9a-f]{16})\.\.\.\)")
ARMED_RE = re.compile(r"^p3pc: mods: plan ARMED: mode (\S+), profile (\S+),")
PLAN_RE = re.compile(r"^p3pc: mods: plan sha256 ([0-9a-f]{64})$")
GATE_REFUSED_RE = re.compile(r"^p3pc: mods: (REFUSED [A-Z_]+:.*)$")
STATE_FLIP = re.compile(r"^\[state flip=(\d+)")
LOSS_RE = re.compile(r"^p3mod: (?!F ).*(withdrawn|lost|dropped|exhausted)")   # the broker's own F lines are judged by the manifest (log_absent)
FACT_RE = re.compile(r"^p3mod: (E (\d+) r=\d+ t=\d+ b=\d+ (\S+).*)$")     # one fact published by the B2a broker's trace subscriber (p3mod_broker.c)


def log(msg):
    print("%s %s" % (time.strftime("%H:%M:%S"), msg), flush=True)


def git(*a):
    return subprocess.run(["git", "-C", str(REPO)] + list(a), stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True).stdout


def sha256_bytes(b):
    return hashlib.sha256(b).hexdigest()


def sha256_file(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for blk in iter(lambda: f.read(1 << 20), b""):
            h.update(blk)
    return h.hexdigest()


def canon(obj):
    return (json.dumps(obj, sort_keys=True, indent=1, ensure_ascii=True) + "\n").encode("ascii")


def write_once(path, data):
    """write DATA to PATH unless it exists; an existing file must hold exactly DATA (immutable evidence)"""
    path = Path(path)
    if path.exists():
        if path.read_bytes() != data:
            raise SystemExit("modproof: %s exists with other content: frozen evidence is never rewritten (use a new --out)" % path)
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".part")
    tmp.write_bytes(data)
    os.replace(tmp, path)
    return True


# ------------------------------------------------------------------------------------------------------------------ the capability catalogue
def catalog(path=CAPS):
    """the validated generator reader (modcaps_gen.rows: duplicates, keys, bits OR'ed, a target named twice refused)"""
    return {r["member"]: dict(kind=r["kind"], tier=r["tier"], rev=r["rev"], targets=r["targets"], profiles=r["profiles"], owner=r["owner"])
            for r in modcaps_gen.rows(path)}


def check_needs(cat, client, needs, target, profile, major=CONTRACT[0], minor=CONTRACT[1], wire=modwire.FORMAT):
    """the Python twin of mc_check (src/platform/mod/modcaps.c): -> (None, granted, absent) or (refusal text, [], [])"""
    tp = "%s/%s" % (target, profile)
    ex, ac = "%d.%d/w%d" % (CONTRACT[0], CONTRACT[1], modwire.FORMAT), "%d.%d/w%d" % (major, minor, wire)
    if major < CONTRACT[0] or wire < modwire.FORMAT_MIN:
        return "REFUSED OLD_CLIENT owner=%s phase=check key=contract expected=%s actual=%s" % (client, ex, ac), [], []
    if major > CONTRACT[0] or minor > CONTRACT[1] or wire > modwire.FORMAT:
        return "REFUSED NEWER_CLIENT owner=%s phase=check key=contract expected=%s actual=%s" % (client, ex, ac), [], []
    granted, absent, prev = [], [], None
    for nid, minrev, optional in sorted(needs, key=lambda n: n[0].encode()):
        if nid == prev:
            return "REFUSED DUPLICATE_NEED owner=%s phase=check key=%s" % (client, nid), [], []
        prev = nid
        m = cat.get(nid)
        if m is None:
            if optional:
                absent.append(nid)
                continue
            return "REFUSED UNKNOWN_MEMBER owner=%s phase=check key=%s" % (client, nid), [], []
        if not (m["targets"] & TARGET_BITS[target] and m["profiles"] & PROFILE_BITS[profile]):
            if optional:
                absent.append(nid)
                continue
            return "REFUSED UNAVAILABLE owner=%s phase=check key=%s expected=%s actual=%s" % (client, nid, m["owner"], tp), [], []
        if m["rev"] < minrev:
            if optional:
                absent.append(nid)
                continue
            return "REFUSED REVISION owner=%s phase=check key=%s expected=>=%d actual=%d" % (client, nid, minrev, m["rev"]), [], []
        granted.append(nid)
    return None, granted, absent


def need_doc(client, needs, major=CONTRACT[0], minor=CONTRACT[1], wire=modwire.FORMAT):
    """a p3.need document; WIRE other than the current format patches the format byte (an old or newer client)"""
    b = modwire.encode("p3.need", 1, dict(client=client, major=major, minor=minor, needs=[dict(id=n, min=r, optional=bool(o)) for n, r, o in needs]))
    return b if wire == modwire.FORMAT else b[:4] + bytes([wire]) + b[5:]


def needs_fixtures(d):
    """p3.need documents and what the Python twin answers, for the host test to compare with C's mc_check_doc"""
    d = Path(d)
    d.mkdir(parents=True, exist_ok=True)
    cat = catalog()
    cases = [("noop", [("damage.before_clamp", 1, 0), ("battle.begin", 1, 0), ("trace", 1, 1)], "w64", "player", 1, 0, 1),
             ("stall", [("fixture.order_hold", 1, 0)], "lx", "player", 1, 0, 1),
             ("stall-proof", [("fixture.order_hold", 1, 0)], "lx", "proof", 1, 0, 1),
             ("agi", [("ui.notify", 1, 0), ("data.skills.power", 1, 0)], "l64", "player", 1, 0, 1),
             ("old", [], "l64", "player", 0, 9, 1),
             ("older-minor", [("battle.begin", 1, 0)], "l64", "player", 1, 0, 1),
             ("newer", [], "l64", "player", 1, 2, 1),
             ("rev", [("battle.end", 2, 0)], "w32", "dev", 1, 0, 1),
             ("android", [("battle.begin", 1, 0)], "android", "player", 1, 0, 1)]
    lines = []
    for name, needs, t, p, ma, mi, w in cases:
        (d / ("%s.need" % name)).write_bytes(need_doc(name, needs, ma, mi, w))
        r, g, a = check_needs(cat, name, needs, t, p, ma, mi, w)
        lines.append("%s\t%s\t%s\t%s" % (name, t, p, r if r else "GRANTED %d absent %d" % (len(g), len(a))))
    (d / "expect.tsv").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return len(cases)


# ------------------------------------------------------------------------------------------------------------------ manifest helpers
def package_sha(man, name):
    return sha256_bytes(man["packages"][name].encode("utf-8"))


def expand_env(man, env):
    """the FULL effective environment of a case's commit runs: packages inlined, digests computed, and the profile a run that names a
    package gets (the manifest's unless the case says otherwise; matrix.py applies the same rule)"""
    out = {}
    for k, v in (env or {}).items():
        if v.startswith("@inline:"):
            v = "inline:" + man["packages"][v[8:]]
        elif v.startswith("@sha:"):
            v = package_sha(man, v[5:])
        out[k] = v
    if out.get("P4PC_MODS_PACKAGE") and "P4PC_MODS_PROFILE" not in out:
        out["P4PC_MODS_PROFILE"] = man.get("profile", "proof")
    return out


def gate_prediction(cat, d, targets):
    """-> {target: refusal text or None} with the case's OWN profile"""
    return {tg: check_needs(cat, d["id"], d["needs"], tg, d["profile"])[0] for tg in targets}


def gate_problems(d, pred):
    """the gate prediction against what the case declares: an unexpected refusal or an unexpected grant is a problem"""
    c = d["case"]
    want = (c.get("unavailable") or {}).get("refusal") or c["expect"].get("gate")
    probs = []
    for tg, why in sorted(pred.items()):
        if want is None and why:
            probs.append("%s: UNEXPECTED refusal by the capability gate: %s" % (tg, why))
        elif want is not None:
            exp = "REFUSED %s owner=%s phase=check key=%s " % (want["code"], d["id"], want["member"])
            if not why:
                probs.append("%s: the gate GRANTS what the manifest says it refuses (%s %s): update the manifest" % (tg, want["code"], want["member"]))
            elif not (why + " ").startswith(exp):
                probs.append("%s: the gate refuses for another reason: %s (expected %s%s)" % (tg, why, want["code"], " " + want["member"]))
    return probs


# ------------------------------------------------------------------------------------------------------------------ 1. freeze
def import_matrix():
    import matrix as mx  # the route manifest, the target flags and the run parser of the matrix, not copies
    return mx


def flatten_routes(commit, rows):
    """-> {route name: dict(blob, flat_sha1, flat_sha256)} of the commit's route files, flattened exactly as matrix.py does"""
    mx = import_matrix()
    out = {}
    with tempfile.TemporaryDirectory(prefix="modproof-routes-") as td:
        data = git("archive", "--format=tar", commit, mx.ROUTES_REL)
        with tarfile.open(fileobj=BytesIO(data)) as t:
            t.extractall(td, filter="data")
        rd = Path(td) / mx.ROUTES_REL
        for r in rows:
            path = rd / r.route
            if not path.exists():
                raise SystemExit("modproof: route %s (%s) is not in %s" % (r.name, r.route, commit[:9]))
            if r.wrap:
                path = rd / ("mx_%s.route" % r.name)
                path.write_text("include %s\nexit 0\n" % r.route, encoding="utf-8", newline="\n")
            env = dict(os.environ)
            env.pop("ROUTE_PARAMS", None)
            if r.params:
                env["ROUTE_PARAMS"] = r.params
            p = subprocess.run([sys.executable, str(rd / "flatten.py"), str(path)], env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            if p.returncode:
                raise SystemExit("modproof: flatten.py %s failed: %s" % (r.route, p.stderr.decode(errors="replace")[-200:]))
            out[r.name] = dict(blob=git("rev-parse", "%s:%s/%s" % (commit, mx.ROUTES_REL, r.route)).decode().strip(),
                               flat_sha1=hashlib.sha1(p.stdout).hexdigest(), flat_sha256=sha256_bytes(p.stdout), flat_bytes=len(p.stdout))
    return out


def freeze_inputs(a, man_path):
    """-> (inputs dict, manifest, derived): everything a run depends on, read now, once"""
    mx = import_matrix()
    man_bytes = Path(man_path).read_bytes()
    man = schema.load_strict(man_bytes.decode("utf-8"))
    cat = catalog()
    der = schema.validate(man, cat)
    fx = man["fixture"]
    commit = git("rev-parse", "--verify", a.commit + "^{commit}").decode().strip()
    ctl = a.control or fx["control"]
    if ctl.startswith("merge-base:"):
        ctl = git("merge-base", commit, ctl[len("merge-base:"):]).decode().strip()
    control = git("rev-parse", "--verify", ctl + "^{commit}").decode().strip()
    rows = {r.name: r for r in mx.read_manifest()}
    routes = a.routes.split(",") if a.routes else fx["routes"]
    targets = a.targets.split(",") if a.targets else fx["targets"]
    cases = a.cases.split(",") if a.cases else [d["id"] for d in der["cases"]]
    for r in routes:
        if r not in fx["routes"] or r not in rows:
            raise SystemExit("modproof: route %r is not a fixture route of the manifest" % r)
    for t in targets:
        if t not in fx["targets"]:
            raise SystemExit("modproof: target %r is not a fixture target" % t)
    ids = [d["id"] for d in der["cases"]]
    for c in cases:
        if c not in ids:
            raise SystemExit("modproof: unknown case %r (have %s)" % (c, ",".join(ids)))
    flat = flatten_routes(commit, [rows[r] for r in routes])
    rinfo = {}
    for r in routes:
        row = rows[r]
        save = None
        if row.fixture:
            sp = SAVES / ("%s.save.tar" % row.fixture)
            if not sp.exists():
                raise SystemExit("modproof: route %s needs the private fixture %s, which is missing" % (r, sp))
            save = dict(name=row.fixture, sha256=sha256_file(sp))
        rinfo[r] = dict(file=row.route, end=row.end, secs=row.secs, params=row.params, env=row.env, wrap=row.wrap, sets=row.sets, save=save, **flat[r])
    caps_commit = git("show", "%s:config/modapi/capabilities.tsv" % commit)
    if sha256_bytes(caps_commit) != sha256_file(CAPS):
        raise SystemExit("modproof: the tools copy's capabilities.tsv is not the commit's: run the harness of the commit under test")
    tools = {}
    for f in TOOL_FILES:
        lp = HERE.parent.parent / f
        try:
            at = sha256_bytes(git("show", "%s:%s" % (commit, f)))
        except subprocess.CalledProcessError:
            at = None
        tools[f] = dict(local=sha256_file(lp) if lp.exists() else None, commit=at)
    case_env = {d["id"]: expand_env(man, d["case"].get("env")) for d in der["cases"]}
    inputs = dict(harness=HARNESS, increment=man["increment"], manifest=dict(path=str(Path(man_path).name), sha256=sha256_bytes(man_bytes),
                                                                           text=man_bytes.decode("utf-8")),
                  commit=commit, commit_tree=git("rev-parse", commit + "^{tree}").decode().strip(), control=control,
                  control_tree=git("rev-parse", control + "^{tree}").decode().strip(),
                  scope=dict(cases=cases, routes=routes, targets=targets, full=cases == ids and routes == fx["routes"] and targets == fx["targets"]),
                  routes=rinfo, packages={k: dict(text=v, sha256=package_sha(man, k)) for k, v in sorted(man["packages"].items())},
                  env=case_env, catalogue_sha256=sha256_bytes(caps_commit),
                  targets={t: dict(cmake=mx.TARGETS[t]["cmake"], rrun=mx.TARGETS[t]["rrun"], exe=bool(mx.TARGETS[t]["exe"])) for t in targets},
                  tools=tools, contract="%d.%d" % CONTRACT, wire=modwire.FORMAT, receipt_version=2,
                  python=platform.python_version())
    return inputs, man, der


def inputs_sha(inputs):
    return sha256_bytes(canon(inputs))


# ------------------------------------------------------------------------------------------------------------------ 2. run
class Runner:
    def __init__(self, a):
        self.a = a
        self.ev = Path(a.out)
        man_path = PROOF_DIR / ("%s.json" % a.increment)
        self.inputs, self.man, self.der = freeze_inputs(a, man_path)
        data = canon(self.inputs)
        if (self.ev / "inputs.json").exists() and (self.ev / "inputs.json").read_bytes() != data:
            old = json.loads((self.ev / "inputs.json").read_text(encoding="ascii"))
            diff = sorted(k for k in set(old) | set(self.inputs) if old.get(k) != self.inputs.get(k))
            raise SystemExit("modproof: the inputs changed since %s/inputs.json was frozen (%s): a new run needs a new --out" % (self.ev, ", ".join(diff)))
        write_once(self.ev / "inputs.json", data)
        write_once(self.ev / "inputs.sha256", (sha256_bytes(data) + "  inputs.json\n").encode("ascii"))
        self.fixture_sha = sha256_bytes(data)
        self.mx = import_matrix()
        log("frozen inputs %s: commit %s control %s, %d cases x %d routes x %d targets%s" % (
            self.fixture_sha[:12], self.inputs["commit"][:9], self.inputs["control"][:9], len(self.inputs["scope"]["cases"]),
            len(self.inputs["scope"]["routes"]), len(self.inputs["scope"]["targets"]), "" if self.inputs["scope"]["full"] else " (SUBSET)"))

    def variant_bins(self, cmake_extra):
        bins, info = {}, {}
        tree = self.inputs["commit_tree"]
        tag = hashlib.sha1(cmake_extra.encode()).hexdigest()[:8]
        for tg in self.inputs["scope"]["targets"]:
            exe = self.mx.TARGETS[tg]["exe"]
            dst = CACHE / "bins" / ("%s-%s" % (tree[:16], tag)) / tg / ("p3pc.exe" if exe else "p3pc")
            cm = (self.mx.TARGETS[tg]["cmake"] + " " + cmake_extra).strip()
            if not dst.exists():
                name = "mp-%s-%s" % (tag, tg)
                out = self.ev / "build"
                out.mkdir(parents=True, exist_ok=True)
                cmd = [BASH, str(HERE / "remote" / "rbuild.sh"), "--head", "--rev", self.inputs["commit"], "--any-host", "--build", name, "--cmake", cm]
                env = {k: v for k, v in os.environ.items() if not k.startswith("P4PC_")}
                env.update(ORPHEUS_REPO=str(REPO).replace("\\", "/"), ORPHEUS_HOME_DIR=self.mx.MATRIX_HOME, ORPHEUS_REMOTE_OUT=str(out).replace("\\", "/"))
                deadline = time.time() + 3 * 3600
                while True:
                    log("build %s %s: rbuild.sh --cmake %r" % (cmake_extra, tg, cm))
                    with open(out / ("rbuild-%s.out" % name), "a", encoding="utf-8") as lf:
                        rc = subprocess.run(cmd, env=env, stdout=lf, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL).returncode
                    if rc not in (3, 4) or time.time() > deadline:
                        break
                    time.sleep(30)
                prod = out / ("p3pc-%s%s" % (name, ".exe" if exe else ""))
                if rc != 0 or not prod.exists():
                    log("build %s %s: FAILED rc=%d" % (cmake_extra, tg, rc))
                    continue
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(prod, dst)
                (dst.parent / "build.json").write_text(json.dumps(dict(commit=self.inputs["commit"], tree=tree, target=tg, cmake=cm), indent=1))
            blob = dst.read_bytes()
            bins[tg] = dst
            # the mod HOST's own format strings (p3mod_host.c): absent from a -DP3_MODAPI=OFF build. The gate's ("plan ARMED", modgate.c) stays
            # by design (P3_MODAPI=OFF removes the ABI sites and the host, not the gate): counted for the record, never judged
            probes = {k.decode(): blob.count(k) for k in (b"p3mod: package", b"package %s v%u active", b"ret ev %s", b"plan ARMED")}
            info[tg] = dict(sha256=sha256_bytes(blob), cmake=cm, probes=probes,
                            host_strings=any(probes[k] for k in ("p3mod: package", "package %s v%u active", "ret ev %s")))
        return bins, info

    def matrix(self, label, env, bins, control, fresh):
        out = self.ev / "mx" / label
        if (out / "matrix.json").exists() and not self.a.rerun:
            log("matrix %s: already run (%s): not run again" % (label, out))
            return out
        if (out / "matrix.json").exists():
            raise SystemExit("modproof: --rerun would overwrite %s: frozen evidence is never rewritten (use a new --out)" % out)
        cmd = [sys.executable, str(HERE / "matrix.py"), "--commit", self.inputs["commit"], "--control", control,
               "--routes", ",".join(self.inputs["scope"]["routes"]), "--targets", ",".join(self.inputs["scope"]["targets"]),
               "--out", str(out), "--jobs", str(self.a.jobs), "--no-clean-homes", "--routes-from", "new"]
        if fresh:
            cmd.append("--no-run-cache")
        for k, v in sorted(env.items()):
            cmd += ["--run-env", "%s=%s" % (k, v)]
        for tg, b in sorted((bins or {}).items()):
            cmd += ["--bin", "%s=%s" % (tg, str(b).replace("\\", "/"))]
        log("matrix %s: %s" % (label, " ".join(cmd[2:])[:300]))
        if self.a.dry_run:
            return None
        with open(self.ev / ("matrix-%s.log" % label), "w", encoding="utf-8") as lf:
            rc = subprocess.run(cmd, stdout=lf, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL).returncode
        log("matrix %s: rc=%d (%s)" % (label, rc, {0: "PASS", 1: "FAIL", 2: "INCOMPLETE"}.get(rc, "?")))
        return out

    def record(self, label, mxdir, pred, variant):
        """artifacts/<label>.json, written once: the hashes of everything evaluate will read"""
        files = {}
        if mxdir is not None:
            for p in sorted(mxdir.rglob("*")):
                rel = p.relative_to(self.ev).as_posix()
                if p.is_file() and (p.name == "matrix.json" or p.name.endswith(".out.gz") or p.name.endswith(".audio.sha256")):
                    files[rel] = sha256_file(p)
        art = dict(harness=HARNESS, case=label, inputs_sha256=self.fixture_sha, gate=pred, variant=variant, files=files,
                   matrix=(mxdir / "matrix.json").relative_to(self.ev).as_posix() if mxdir is not None and (mxdir / "matrix.json").exists() else None)
        write_once(self.ev / "artifacts" / ("%s.json" % label), canon(art))

    def run(self):
        cat = catalog()
        fresh_done = False
        for d in self.der["cases"]:
            label = d["id"]
            if label not in self.inputs["scope"]["cases"]:
                continue
            if (self.ev / "artifacts" / ("%s.json" % label)).exists():
                log("case %s: recorded already" % label)
                fresh_done = fresh_done or (self.ev / "mx" / label / "matrix.json").exists()
                continue
            c = d["case"]
            pred = gate_prediction(cat, d, self.inputs["scope"]["targets"])
            gp = gate_problems(d, pred)
            if gp and "unavailable" not in c and "gate" not in c["expect"]:
                log("case %s: NOT RUN: %s" % (label, gp[0]))
                self.record(label, None, pred, None)
                continue
            if "unavailable" in c and not c.get("env"):
                log("case %s: unavailable, gate only (%s)" % (label, "; ".join("%s: %s" % kv for kv in sorted(pred.items()))[:200]))
                self.record(label, None, pred, None)
                continue
            bins, variant = None, None
            if c.get("build"):
                if self.a.dry_run:
                    log("case %s: build variant %s (dry run)" % (label, c["build"]["cmake"]))
                else:
                    bins, variant = self.variant_bins(c["build"]["cmake"])
                    if len(bins) != len(self.inputs["scope"]["targets"]):
                        log("case %s: variant build missing: not run" % label)
                        self.record(label, None, pred, variant)
                        continue
            control = self.inputs["commit"] if c.get("control") == "commit" else self.inputs["control"]
            mxdir = self.matrix(label, self.inputs["env"][label], bins, control, fresh=not fresh_done)
            if mxdir is None:
                continue
            fresh_done = True
            self.record(label, mxdir, pred, variant)
        if self.a.dry_run:
            return 0
        return evaluate(self.ev, self.a.oracle, self.a.release)


# ------------------------------------------------------------------------------------------------------------------ 3. evaluate (offline)
def parse_run(lines, info, route_end):
    """one run's facts from its own output: matrix's parse (steps, end, flip, traps, state lines) + the p3mod and gate lines"""
    dl, dg, stream, facts = {}, {}, [], []
    active = armed = plan = refusal = None
    safe = False
    loss = []
    for line in lines:
        m = RET_RE.match(line)
        if m:
            dl[m.group(1)] = dl.get(m.group(1), 0) + 1
            continue
        m = DEC_RE.match(line)
        if m:
            k = "%s.%s" % (m.group(1), m.group(4).lower())
            dl[m.group(1)] = dl.get(m.group(1), 0) + 1
            dl[k] = dl.get(k, 0) + 1
            stream.append(line)
            continue
        m = T_RE.match(line)
        if m:
            k = "trace." + m.group(2)
            dg[k] = dg.get(k, 0) + 1
            stream.append(line)
            continue
        m = EV_RE.match(line)
        if m:
            dg["ev." + m.group(1)] = dg.get("ev." + m.group(1), 0) + 1
            continue
        m = FACT_RE.match(line)
        if m:
            # a PUBLICATION to the trace subscriber (written before the provider's callback): a diagnostic and the fact transcript, never
            # a delivery (the provider's delivery is its `ret ev fact.<kind>` line)
            dg["pub.fact." + m.group(3)] = dg.get("pub.fact." + m.group(3), 0) + 1
            facts.append(m.group(1))
            continue
        m = ACTIVE_RE.match(line)
        if m:
            active = dict(id=m.group(1), version=int(m.group(2)), sha16=m.group(3))
        m = ARMED_RE.match(line)
        if m:
            armed = dict(mode=m.group(1), profile=m.group(2))
        m = PLAN_RE.match(line)
        if m and plan is None:
            plan = m.group(1)
        m = GATE_REFUSED_RE.match(line)
        if m and refusal is None:
            refusal = m.group(1)
        if "SAFE MODE" in line:
            safe = True
        if LOSS_RE.match(line):
            loss.append(line)
    ends = info["end"] == route_end
    steps = info["steps"]
    p3 = any(l.startswith("p3mod: ") for l in lines)
    status = "active" if active else "refused" if refusal else "safe" if safe else "off"
    if not ends:
        dl = {}                        # a run that did not end as its route says delivers nothing (a timeout is not evidence)
        facts = []
    # the fact transcript: every published fact in order (ordinal, epoch, logical tick, battle, kind, payload), never a presentation time
    tx = sha256_bytes("\n".join(facts).encode("utf-8")) if facts else None
    return dict(end=info["end"], ends=ends, flips=info["flip"], traps=info["traps"], steps=steps, steps_n=len(steps),
                steps_sha=sha256_bytes("".join("%d\t%s\n" % s for s in steps).encode("utf-8")), states=info["states"],
                states_n=len(info["states"]), state_sha=sha256_bytes("\n".join(info["states"]).encode("utf-8")), status=status,
                deliveries=dl, diagnostics=dg, stream=stream, active=active, armed=armed, plan=plan, refusal=refusal, loss=loss,
                p3mod_lines=p3, draws=dg.get("trace.rand") if ends and dg.get("trace.rand") else None, transcript=tx, facts=len(facts),
                lines=[l for l in lines if l.startswith("p3mod:") or l.startswith("p3pc: mods:") or "SAFE MODE" in l])


def valid_run(r, need_audio=True):
    """a run that counts at all: the process ended with exit code 0, as its route says, no TRAP, nonempty ledgers, audio"""
    p = []
    if r is None:
        return ["no run"]
    if r.get("run_status") != "done":
        p.append("not run (%s)" % r.get("why") or r.get("run_status"))
        return p
    if r.get("rc") != 0:
        p.append("process exit %s (the game's own exit code, not the script's text)" % r.get("rc"))
    if not r["ends"]:
        p.append("ends %r, not as the route says" % r["end"])
    if r["traps"]:
        p.append("%d TRAP line(s)" % r["traps"])
    if not r["steps_n"]:
        p.append("empty step ledger")
    if not r["states_n"]:
        p.append("empty state ledger")
    if need_audio and not r.get("audio"):
        p.append("no audio hash")
    if r.get("loss"):
        p.append("loss/withdrawal/fault line: %s" % r["loss"][0][:120])
    return p


def identity_diffs(a, b):
    """identical at matrix strength or stronger: every step (flip, label), the final flip, every state line, audio, end"""
    d = []
    if a["steps"] != b["steps"]:
        i = next((k for k, (x, y) in enumerate(zip(a["steps"], b["steps"])) if x != y), min(len(a["steps"]), len(b["steps"])))
        d.append("step %d: %s vs %s" % (i + 1, a["steps"][i] if i < len(a["steps"]) else "-", b["steps"][i] if i < len(b["steps"]) else "-"))
    if a["flips"] != b["flips"]:
        d.append("final flip %d vs %d" % (a["flips"], b["flips"]))
    if a["state_sha"] != b["state_sha"]:
        i = next((k for k, (x, y) in enumerate(zip(a["states"], b["states"])) if x != y), min(len(a["states"]), len(b["states"])))
        fl = STATE_FLIP.match(a["states"][i] if i < len(a["states"]) else (b["states"][i] if i < len(b["states"]) else ""))
        d.append("state lines (first at #%d, flip %s)" % (i + 1, fl.group(1) if fl else "?"))
    if not a.get("audio") or not b.get("audio") or a["audio"] != b["audio"]:
        d.append("audio %s vs %s" % ((a.get("audio") or "-")[:12], (b.get("audio") or "-")[:12]))
    if a["end"] != b["end"]:
        d.append("end %r vs %r" % (a["end"], b["end"]))
    if a["traps"] != b["traps"]:
        d.append("TRAP %d vs %d" % (a["traps"], b["traps"]))
    return d


def first_change(new, armed, ctl, site):
    """the intended change's first divergence from the armed (noop) run: -> (problem or None, note)"""
    a, b = new["stream"], armed["stream"]
    i = next((k for k, (x, y) in enumerate(zip(a, b)) if x != y), None)
    if i is None:
        return "no line of the decision/trace stream differs from the armed run (%d vs %d lines)" % (len(a), len(b)), ""
    ma, mb = DEC_RE.match(a[i]), DEC_RE.match(b[i])
    if not ma or ma.group(1) != site or ma.group(4) != "ACCEPT":
        return "the first difference from the armed run (line %d) is not an ACCEPT of %s: %s" % (i + 1, site, a[i][:140]), ""
    if not mb or mb.group(1) != site or mb.group(4) != "DEFER" or mb.group(2) != ma.group(2) or a[i].split(" out=")[0] != b[i].split(" out=")[0]:
        return "the armed run's line %d is not the same call DEFERred: %s" % (i + 1, b[i][:140]), ""
    flip = 0
    for line in a[:i]:
        m = T_RE.match(line)
        if m:
            flip = int(m.group(1))
    # no earlier divergence: every step and state line before the change's flip is the control's
    before = lambda r: ([s for s in r["steps"] if s[0] < flip], [s for s in r["states"] if int(STATE_FLIP.match(s).group(1)) < flip])
    if before(new) != before(ctl):
        return "a step or state line before the first ACCEPT (flip %d) differs from the control" % flip, ""
    return None, "first change at stream line %d, flip ~%d: %s in=%s -> out=%s" % (i + 1, flip, site, ma.group(2), ma.group(3))


def judge_case(d, runs, ctl, targets, routes, battle, armed_runs, pred, variant, man):
    """-> (verdict, problems, notes)"""
    c, ex = d["case"], d["case"]["expect"]
    probs, notes = [], []
    probs += ["gate " + p for p in gate_problems(d, pred)]
    unavailable = "unavailable" in c
    if unavailable and not c.get("env"):
        return ("UNAVAILABLE (gate FAIL)" if probs else "UNAVAILABLE (gate)"), probs, ["gate: %s" % "; ".join("%s %s" % kv for kv in sorted(pred.items()))[:300]]
    if variant:
        for tg, v in sorted(variant.items()):
            if v["host_strings"]:
                probs.append("%s: the %s binary contains the mod host's log strings: not compiled out" % (tg, v["cmake"]))
    want_routes_changed = set(ex.get("changed_routes", []))
    for rt in routes:
        for tg in targets:
            r, k = runs.get((rt, tg)), ctl.get((rt, tg))
            if r is None or r.get("run_status") != "done":
                probs.append("INCOMPLETE %s %s: %s" % (rt, tg, "no run" if r is None else r.get("why", "not run")))
                continue
            for p in valid_run(r):
                probs.append("%s %s: %s" % (rt, tg, p))
            if k is None or k.get("run_status") != "done":
                probs.append("INCOMPLETE %s %s: no control run" % (rt, tg))
            else:
                for p in valid_run(k):
                    probs.append("%s %s: INVALID CONTROL: %s" % (rt, tg, p))
                if k.get("p3mod_lines") or k["status"] != "off":
                    probs.append("%s %s: the control is not clean (status %s, p3mod lines %s)" % (rt, tg, k["status"], k.get("p3mod_lines")))
            st = r["status"]
            if ex["status"] == "compiled-out":
                if r["p3mod_lines"] or st != "off":
                    probs.append("%s %s: runtime activation in the compiled-out build (status %s)" % (rt, tg, st))
            elif st != ex["status"]:
                probs.append("%s %s: status %s, expected %s" % (rt, tg, st, ex["status"]))
            if ex["status"] == "active":
                pkg = d["package"]
                want_sha = package_sha(man, ex["package"])[:16]
                if not r["active"] or r["active"]["id"] != pkg["id"] or r["active"]["sha16"] != want_sha:
                    probs.append("%s %s: active package %r, expected %s (sha256 %s...)" % (rt, tg, r["active"], pkg["id"], want_sha))
                if not r["armed"] or r["armed"]["profile"] != d["profile"]:
                    probs.append("%s %s: armed profile %r, expected %s" % (rt, tg, r["armed"], d["profile"]))
                if not r["plan"]:
                    probs.append("%s %s: no plan sha256 line" % (rt, tg))
            if ex["status"] == "refused":
                if not r["refusal"] or not re.search(ex["refusal"], r["refusal"]):
                    probs.append("%s %s: refusal %r, expected /%s/" % (rt, tg, r["refusal"], ex["refusal"]))
            for pat in ex.get("log_absent", []):
                hit = next((l for l in r["lines"] if re.search(pat, l)), None)
                if hit:
                    probs.append("%s %s: forbidden line /%s/: %s" % (rt, tg, pat, hit[:120]))
            lroutes = ex.get("log_present_routes", routes)
            lroutes = battle if lroutes == "battle_routes" else lroutes
            for pat in (ex.get("log_present", []) if rt in lroutes else []):     # e.g. a fixture that acts in battles only
                if not any(re.search(pat, l) for l in r["lines"]):
                    probs.append("%s %s: no line /%s/" % (rt, tg, pat))
            if k is None or k.get("run_status") != "done":
                continue
            dd = identity_diffs(r, k)
            if ex.get("vs_control", "identical") == "identical" or rt in ex.get("unchanged_routes", []):
                if dd:
                    probs.append("%s %s: differs from the control: %s" % (rt, tg, "; ".join(dd)))
            elif rt in want_routes_changed:
                if not dd:
                    probs.append("%s %s: identical to the control, a change was expected" % (rt, tg))
                else:
                    notes.append("%s %s: changed (%s)" % (rt, tg, "; ".join(dd)[:200]))
                    fc = ex["first_change"]
                    ar = armed_runs.get((rt, tg)) if armed_runs else None
                    if ar is None or ar.get("run_status") != "done":
                        probs.append("%s %s: no %s run to locate the first change against" % (rt, tg, fc["against"]))
                    else:
                        p, note = first_change(r, ar, k, fc["site"])
                        (probs.append("%s %s: %s" % (rt, tg, p)) if p else notes.append("%s %s: %s" % (rt, tg, note)))
    # deliveries: counted callback returns, per delivery route and target (deliveries_more: further groups, each with its own routes)
    groups = [(ex.get("deliveries", {}), ex.get("delivery_routes", []))] + [(g["deliveries"], g["routes"]) for g in ex.get("deliveries_more", [])]
    for site, minimum, dr in [(s, n, gr) for dd, gr in groups for s, n in sorted(dd.items())]:
        if dr == "battle_routes":
            dr = battle
        for rt in [x for x in routes if x in dr]:
            for tg in targets:
                r = runs.get((rt, tg))
                if r is None or r.get("run_status") != "done":
                    continue
                n = r["deliveries"].get(site, 0)
                if n < minimum:
                    probs.append("%s %s: delivery %s = %d (needs >= %d returns; a capture, a trace line, an enabled bit or a timeout is not one)" % (rt, tg, site, n, minimum))
    for site in ex.get("deliveries_absent", []):
        for (rt, tg), r in sorted(runs.items()):
            if r and r.get("run_status") == "done" and r["deliveries"].get(site):
                probs.append("%s %s: delivery %s = %d, must be absent" % (rt, tg, site, r["deliveries"][site]))
    # across targets, in every case: canonical semantics against the first target that ran
    for rt in routes:
        have = [tg for tg in targets if runs.get((rt, tg)) and runs[(rt, tg)].get("run_status") == "done"]
        for tg in have[1:]:
            a, b = runs[(rt, have[0])], runs[(rt, tg)]
            dd = identity_diffs(a, b)
            if a["deliveries"] != b["deliveries"]:
                dd.append("delivery counts")
            if a["status"] != b["status"]:
                dd.append("status")
            if a.get("transcript") != b.get("transcript"):
                dd.append("fact transcript %s vs %s" % ((a.get("transcript") or "-")[:12], (b.get("transcript") or "-")[:12]))
            if dd:
                probs.append("%s %s vs %s: across targets: %s" % (rt, tg, have[0], "; ".join(dd)))
        if have and runs[(rt, have[0])].get("transcript"):
            notes.append("%s: fact transcript %s (%d facts) on %s" % (rt, runs[(rt, have[0])]["transcript"][:16], runs[(rt, have[0])]["facts"], ",".join(have)))
    if probs and all(p.startswith("INCOMPLETE") for p in probs):
        v = "INCOMPLETE"
    else:
        v = "FAIL" if probs else "PASS"
    if unavailable:
        v = "UNAVAILABLE (negative %s)" % v
    return v, probs, notes


def evaluate(ev, oracle=None, release=False):
    """strictly offline: every file is checked against the hashes recorded when it was made; nothing outside EV is read but the oracle"""
    ev = Path(ev)
    import matrix as mx      # (its parser only: read_out reads a run file; nothing is built or run)
    data = (ev / "inputs.json").read_bytes()
    want = (ev / "inputs.sha256").read_text(encoding="ascii").split()[0]
    if sha256_bytes(data) != want:
        raise SystemExit("modproof: inputs.json does not match inputs.sha256: the frozen inputs were changed")
    inputs = json.loads(data.decode("ascii"))
    if inputs.get("harness") != HARNESS:
        raise SystemExit("modproof: %s was frozen by harness format %s, this is %d" % (ev, inputs.get("harness"), HARNESS))
    otext = Path(oracle).read_text(encoding="utf-8") if oracle else inputs["manifest"]["text"]
    man = schema.load_strict(otext)
    der = schema.validate(man)
    oracle_sha = sha256_bytes(otext.encode("utf-8"))
    if oracle and [c["id"] for c in der["cases"]] != [c["id"] for c in schema.validate(schema.load_strict(inputs["manifest"]["text"]))["cases"]]:
        raise SystemExit("modproof: --oracle has other cases than the frozen manifest: other cases need other runs, not another judgment")
    if oracle:
        for d in der["cases"]:
            if expand_env(man, d["case"].get("env")) != inputs["env"][d["id"]] or d["case"].get("build") != next(
                    x for x in json.loads(inputs["manifest"]["text"])["cases"] if x["id"] == d["id"]).get("build"):
                raise SystemExit("modproof: --oracle changes what case %s RAN (environment or build): that needs new runs" % d["id"])
    fixture_sha = want
    scope = inputs["scope"]
    routes, targets = scope["routes"], scope["targets"]
    cat_pred = {}
    problems_global = []
    pins = {}
    runs_by_case, ctl_by_case, art_by_case = {}, {}, {}
    for d in der["cases"]:
        lab = d["id"]
        if lab not in scope["cases"]:
            continue
        ap = ev / "artifacts" / ("%s.json" % lab)
        if not ap.exists():
            continue
        art = json.loads(ap.read_text(encoding="ascii"))
        if art.get("inputs_sha256") != fixture_sha:
            problems_global.append("%s: artifacts belong to other inputs (mixed fixture)" % lab)
            continue
        for rel, h in sorted(art["files"].items()):
            p = ev / rel
            if not p.exists():
                problems_global.append("%s: %s is missing" % (lab, rel))
            elif sha256_file(p) != h:
                problems_global.append("%s: %s changed since it was recorded" % (lab, rel))
        art_by_case[lab] = art
        cat_pred[lab] = art["gate"]
        if not art.get("matrix"):
            continue
        mj = json.loads((ev / art["matrix"]).read_text(encoding="utf-8"))
        expect_ctl = inputs["commit"] if d["case"].get("control") == "commit" else inputs["control"]
        if mj.get("commit") != inputs["commit"] or mj.get("tree") != inputs["commit_tree"] or mj.get("control") != expect_ctl:
            problems_global.append("%s: matrix.json pins commit %s / control %s, not the frozen %s / %s (mixed pins)" % (
                lab, (mj.get("commit") or "-")[:9], (mj.get("control") or "-")[:9], inputs["commit"][:9], expect_ctl[:9]))
        if mj.get("routes_from") != "new":
            problems_global.append("%s: the control did not run the commit's flattened routes (routes_from %s)" % (lab, mj.get("routes_from")))
        env_text = " ".join("%s=%s" % kv for kv in sorted(inputs["env"][lab].items()))
        rr, cc = {}, {}
        for rt in routes:
            for tg in targets:
                for role, dst in (("new", rr), ("ctl", cc)):
                    meta = (mj.get("runs") or {}).get("%s/%s/%s" % (role, rt, tg))
                    f = ev / art["matrix"].rsplit("/", 1)[0] / "runs" / role / ("%s-%s.out.gz" % (rt, tg))
                    if meta is None or not f.exists() or meta.get("status") != "done":
                        dst[(rt, tg)] = None if meta is None else dict(run_status=meta.get("status"), why=meta.get("why"))
                        continue
                    if meta.get("flat") != inputs["routes"][rt]["flat_sha1"]:
                        problems_global.append("%s %s %s %s: ran another flattened route (%s, frozen %s)" % (lab, role, rt, tg, (meta.get("flat") or "-")[:10], inputs["routes"][rt]["flat_sha1"][:10]))
                    if role == "new" and meta.get("env") != env_text:
                        problems_global.append("%s %s %s: ran with another environment than the frozen one" % (lab, rt, tg))
                    if role == "ctl" and meta.get("env"):
                        problems_global.append("%s ctl %s %s: the control ran with an environment" % (lab, rt, tg))
                    key = (role if not (role == "ctl" and d["case"].get("control") == "commit") else "new", tg, "variant" if d["case"].get("build") and role == "new" else "on")
                    if meta.get("binary"):
                        if pins.setdefault(key, meta["binary"]) != meta["binary"]:
                            problems_global.append("%s %s %s: another %s binary than the other cases (mixed pins)" % (lab, role, tg, key[2]))
                    with gzip.open(f, "rt", encoding="utf-8", errors="replace") as fh:
                        lines = [l.rstrip("\n") for l in fh]
                    info = mx.read_out(f)
                    r = parse_run(lines, info, inputs["routes"][rt]["end"])
                    sa = f.with_name("%s-%s.audio.sha256" % (rt, tg))
                    r.update(run_status="done", rc=meta.get("game_rc"), audio=(sa.read_text().split() or [None])[0] if sa.exists() else None,
                             out=sha256_file(f), binary=meta.get("binary"), flat=meta.get("flat"),
                             source="cache" if meta.get("cached") else "reuse" if meta.get("reused") else "fresh", cached_by=meta.get("cached_by"))
                    dst[(rt, tg)] = r
        runs_by_case[lab], ctl_by_case[lab] = rr, cc
    # the control must be the same in every case that ran it (else a contaminated or non-deterministic control)
    ref = {}
    for lab, cc in ctl_by_case.items():
        if next(x for x in der["cases"] if x["id"] == lab)["case"].get("control") == "commit":
            continue
        for k, r in cc.items():
            if r and r.get("run_status") == "done":
                sig = (r["steps_sha"], r["state_sha"], r.get("audio"), r["end"], r["flips"])
                if k in ref and ref[k][0] != sig:
                    problems_global.append("control %s %s differs between cases %s and %s" % (k[0], k[1], ref[k][1], lab))
                ref.setdefault(k, (sig, lab))
    # verdicts
    results = []
    armed_label = {d["id"]: d for d in der["cases"]}
    for d in der["cases"]:
        lab = d["id"]
        if lab not in scope["cases"]:
            results.append((d, "NOT IN SCOPE", [], []))
            continue
        if lab not in art_by_case:
            results.append((d, "INCOMPLETE", ["not run (no artifacts)"], []))
            continue
        fc = d["case"]["expect"].get("first_change")
        armed_runs = runs_by_case.get(fc["against"]) if fc else None
        if fc and fc["against"] not in armed_label:
            armed_runs = None
        if not art_by_case[lab].get("matrix"):
            if "unavailable" in d["case"]:
                v, p, n = judge_case(d, {}, {}, targets, routes, man["fixture"]["battle_routes"], None, cat_pred[lab], None, man)
            else:
                v, p, n = "FAIL", ["not run: " + "; ".join(gate_problems(d, cat_pred[lab])) or "not run"], []
            results.append((d, v, p, n))
            continue
        v, p, n = judge_case(d, runs_by_case[lab], ctl_by_case[lab], targets, routes, man["fixture"]["battle_routes"], armed_runs,
                             cat_pred[lab], art_by_case[lab].get("variant"), man)
        results.append((d, v, p, n))
    # receipts (derived data: in the judgment, never in the run's own files)
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    jd = ev / "judgments" / ("%s-%s" % (stamp, oracle_sha[:12]))
    jd.mkdir(parents=True, exist_ok=False)
    for lab, rr in runs_by_case.items():
        d = armed_label[lab]
        for role, src in (("new", rr), ("ctl", ctl_by_case[lab])):
            idx = []
            for (rt, tg), r in sorted(src.items()):
                if not r or r.get("run_status") != "done":
                    continue
                st = r["status"]
                if role == "new" and d["case"]["expect"]["status"] == "compiled-out" and st == "off" and not r["p3mod_lines"]:
                    st = "compiled-out"
                rec = dict(case=lab, mode=d["role"] if d["role"] != "extra" else lab, role=role, target=tg, route=rt,
                           end=re.sub(r"[^a-z0-9._:\-/@+]", "-", r["end"].lower())[:63] or "none", ends=r["ends"], rc=r.get("rc"),
                           flips=r["flips"], traps=r["traps"], steps_n=r["steps_n"], steps=r["steps_sha"], states_n=r["states_n"],
                           state=r["state_sha"], audio=r.get("audio"), out=r["out"], binary=r.get("binary") or "00" * 32,
                           flat=r["flat"], status=st, source=r["source"], fixture=fixture_sha, plan=r.get("plan"),
                           refusal=(re.match(r"REFUSED ([A-Z_]+)", r["refusal"]).group(1).lower() if r.get("refusal") and st == "refused" else None),
                           deliveries=r["deliveries"], diagnostics=r["diagnostics"], draws=r.get("draws"))
                b = modwire.receipt2(rec)
                p = jd / "receipts" / lab / role / ("%s-%s.p3mw" % (rt, tg))
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(b)
                idx.append("%s\t%s\t%s\t%s" % (rt, tg, modwire.digest(b), modwire.dump(b)))
            if idx:
                (jd / "receipts" / lab / role / "receipts.tsv").write_text("\n".join(idx) + "\n", encoding="utf-8")
    # verdicts: smoke and release
    ran = [(d, v) for d, v, _, _ in results if v != "NOT IN SCOPE"]
    bad = [d["id"] for d, v in ran if v == "FAIL" or v.endswith("FAIL)")]
    inc = [d["id"] for d, v in ran if v.startswith("INCOMPLETE") or v.endswith("INCOMPLETE)")]
    smoke = "FAIL" if bad or problems_global else "INCOMPLETE" if inc else "PASS"
    unmet = []
    roles = {d["role"]: (d["id"], v) for d, v in ran if d["role"] != "extra"}
    for role in schema.RELEASE_ROLES:
        if role in der["deferred"]:
            unmet.append("%s DEFERRED" % role)
        elif role not in roles:
            unmet.append("%s NOT RUN" % role)
        elif roles[role][1] != "PASS":
            unmet.append("%s %s" % (role, roles[role][1]))
    if not scope["full"]:
        unmet.insert(0, "SUBSET (cases/routes/targets narrowed: %s)" % json.dumps(scope, sort_keys=True)[:200])
    unmet += ["measure.shots NOT MEASURED (no picture route in the fixture)", "measure.card-tree NOT MEASURED (no ordinary card tree compare)",
              "target.android-device NOT RUN", "target.windows-native NOT RUN (Wine only)"]
    rel = "PASS" if not unmet and smoke == "PASS" else "UNMET"
    head1 = "MODPROOF SMOKE %s %s commit %s control %s inputs %s oracle %s: %s" % (
        smoke, inputs["increment"], inputs["commit"][:9], inputs["control"][:9], fixture_sha[:12], oracle_sha[:12],
        ", ".join("%s %s" % (d["id"], v) for d, v in ran))
    head2 = "MODPROOF RELEASE %s%s" % (rel, " (unmet: %s)" % "; ".join(unmet) if unmet else "")
    out = [head1, head2, "", "routes %s; targets %s; judged offline from %s" % (",".join(routes), ",".join(targets), ev), ""]
    if problems_global:
        out.append("## evidence integrity: FAIL")
        out += ["  - %s" % p for p in problems_global[:80]]
    for d, v, probs, notes in results:
        out.append("## %s [%s]: %s" % (d["id"], d["role"], v))
        out += ["  - %s" % p for p in probs[:60]]
        out += ["  . %s" % n for n in notes[:40]]
    text = "\n".join(out) + "\n"
    (jd / "summary.txt").write_text(text, encoding="utf-8")
    (jd / "judgment.json").write_bytes(canon(dict(harness=HARNESS, inputs_sha256=fixture_sha, oracle_sha256=oracle_sha, oracle=oracle or "frozen",
                                                  smoke=smoke, release=rel, unmet=unmet, integrity=problems_global,
                                                  cases={d["id"]: dict(role=d["role"], verdict=v, problems=probs, notes=notes) for d, v, probs, notes in results},
                                                  judged=datetime.datetime.now().isoformat(timespec="seconds"))))
    print(text, end="")
    log("judgment: %s" % jd)
    code = {"PASS": 0, "FAIL": 1, "INCOMPLETE": 2}[smoke]
    if release and rel != "PASS":
        return 3
    return code


# ------------------------------------------------------------------------------------------------------------------ selftest
def selftest():
    fails = []
    n = 0

    def check(cond, what):
        nonlocal n
        n += 1
        if not cond:
            fails.append(what)

    steps = [(10, "a"), (20, "b"), (30, "c")]
    states = ["[state flip=5 x]", "[state flip=25 y]"]

    def info(end="exit 0", st=steps, sts=states, flip=30):
        return dict(end=end, flip=flip, traps=0, states=list(sts), steps=list(st))

    good = ["p3pc: mods: plan ARMED: mode checked, profile proof, 1 sources (admitted packages only)",
            "p3pc: mods: plan sha256 " + "c9" * 32,
            "p3mod: package proof.b v1 active (sha256 e2941945f069430a...), provider orpheus.noop v1, owns 0x1, observes 0x7, on 0xf",
            "p3mod: T f=10 b=0 caller 1 12 0 0 amb=1 priv=0",
            "p3mod: ev battle.begin b=1 1=1", "p3mod: ret ev battle.begin b=1",
            "p3mod: T f=12 b=1 rand 1 2 3 raw=4 amb=0 priv=0",
            "p3mod: dec damage.before_clamp b=1 n=1 purpose=1 hit=1 ch=1 skill=1 kind=0 outcome=0 opt=0 src=P1 tgt=E1 in=23 out=23 DEFER",
            "p3mod: ev battle.end b=1 1=1", "p3mod: ret ev battle.end b=1"]

    def run(lines=good, **kw):
        r = parse_run(lines, info(**kw), "exit 0")
        r.update(run_status="done", rc=0, audio="aa" * 32, out="00" * 32, binary="11" * 32, flat="22" * 20, source="fresh")
        return r

    r = run()
    check(r["status"] == "active" and r["deliveries"].get("battle.begin") == 1 and r["deliveries"].get("damage.before_clamp.defer") == 1,
          "parse of an armed log: %r" % r["deliveries"])
    check("ev.battle.begin" in r["diagnostics"] and "battle.begin" in r["deliveries"] and r["diagnostics"].get("trace.rand") == 1,
          "ev and T lines are diagnostics, ret/dec lines deliveries")
    # no callback despite the event: an `ev` capture line without its `ret` return is NOT a delivery
    nd = run([l for l in good if not l.startswith("p3mod: ret ")])
    check(not nd["deliveries"].get("battle.begin") and nd["diagnostics"].get("ev.battle.begin") == 1, "an ev capture counted as a delivery")
    t = run(end="no end")
    check(not t["deliveries"], "a timed-out run kept deliveries")
    e = run(good[:3])
    check(not e["deliveries"], "the package line (on 0xf) counted as a delivery")
    ctl = run([], flip=30)
    ctl["status"] = "off"
    man = schema.load_strict((PROOF_DIR / "0b.json").read_text(encoding="utf-8"))
    der = schema.validate(man)
    D = {d["id"]: d for d in der["cases"]}
    armed = D["armed"]
    pred_ok = {"lx": None}
    J = lambda d, runs, ctls, targets=("lx",), routes=("ng",), armed_runs=None, pred=None: judge_case(
        d, runs, ctls, list(targets), list(routes), ["ng"], armed_runs, pred or {t: None for t in targets}, None, man)
    v, p, _ = J(armed, {("ng", "lx"): r}, {("ng", "lx"): ctl})
    check(v == "PASS", "an identical armed run: %s %s" % (v, p))
    v, p, _ = J(armed, {("ng", "lx"): nd}, {("ng", "lx"): ctl})
    check(v == "FAIL" and any("delivery battle.begin" in x for x in p), "no callback despite the event passed: %s" % p)
    mid = run(st=[(10, "a"), (21, "b"), (30, "c")])
    v, p, _ = J(armed, {("ng", "lx"): mid}, {("ng", "lx"): ctl})
    check(v == "FAIL" and any("step 2" in x for x in p), "an altered MIDDLE flip passed (final flip equal): %s" % p)
    na = dict(ctl, audio=None)
    v, p, _ = J(armed, {("ng", "lx"): r}, {("ng", "lx"): na})
    check(v == "FAIL" and any("INVALID CONTROL" in x for x in p), "a control without audio passed")
    v, p, _ = J(armed, {("ng", "lx"): dict(r, rc=139)}, {("ng", "lx"): ctl})
    check(v == "FAIL" and any("process exit 139" in x for x in p), "a crashed process passed on its script text")
    v, p, _ = J(armed, {("ng", "lx"): run(st=[], flip=30)}, {("ng", "lx"): run(st=[], flip=30)})
    check(v == "FAIL" and any("empty step ledger" in x for x in p), "an empty ledger passed")
    acc = run([l.replace("out=23 DEFER", "out=46 ACCEPT") for l in good])
    v, p, _ = J(armed, {("ng", "lx"): acc}, {("ng", "lx"): ctl})
    check(v == "FAIL", "a noop that ACCEPTs passed")
    v, p, _ = J(armed, {("ng", "lx"): r, ("ng", "w64"): dict(r, deliveries=dict(r["deliveries"], **{"battle.begin": 2}))},
                {("ng", "lx"): ctl, ("ng", "w64"): ctl}, targets=("lx", "w64"))
    check(v == "FAIL" and any("across targets" in x for x in p), "different delivery counts across targets passed")
    v, p, _ = J(armed, {("ng", "lx"): None}, {("ng", "lx"): ctl})
    check(v == "INCOMPLETE", "a missing run was not INCOMPLETE: %s" % v)
    wrongpkg = run([l.replace("e2941945f069430a", "483a214e04e34ebd") for l in good])
    v, p, _ = J(armed, {("ng", "lx"): wrongpkg}, {("ng", "lx"): ctl})
    check(v == "FAIL" and any("active package" in x for x in p), "another package's digest passed")
    # refusals: the exact reason, not any refusal
    bp = D["bad-package"]
    ref_lines = ["p3pc: mods: REFUSED SOURCE: the rules package is refused: provider 'orpheus.test-faulty' is not linked into this build"]
    rr = run(ref_lines)
    v, p, _ = J(bp, {("ng", "lx"): rr}, {("ng", "lx"): ctl})
    check(v == "FAIL" and any("refusal" in x for x in p), "a wrong refusal passed the bad-package case")
    good_ref = ["p3pc: mods: REFUSED SOURCE: the rules package's sha256 is e2941945f069430a..., not the 0000000000000000... it was selected with"]
    v, p, _ = J(bp, {("ng", "lx"): run(good_ref)}, {("ng", "lx"): ctl})
    check(v == "PASS", "the right refusal failed: %s" % p)
    # availability: an unexpected refusal is a FAIL, never UNAVAILABLE; partial availability is a FAIL too
    v, p, _ = J(armed, {("ng", "lx"): r}, {("ng", "lx"): ctl}, pred={"lx": "REFUSED UNAVAILABLE owner=armed phase=check key=trace expected=x actual=lx/proof"})
    check(v == "FAIL" and any("UNEXPECTED refusal" in x for x in p), "an unexpected refusal did not FAIL: %s" % v)
    rf = D["runtime-failure"]
    exp = "REFUSED UNAVAILABLE owner=runtime-failure phase=check key=orpheus.test-faulty expected=host actual=lx/proof"
    v, p, _ = J(rf, {("ng", "lx"): run(ref_lines)}, {("ng", "lx"): ctl}, pred={"lx": exp})
    check(v == "UNAVAILABLE (negative PASS)", "the runtime-failure negative: %s %s" % (v, p))
    v, p, _ = J(rf, {("ng", "lx"): run(ref_lines), ("ng", "w64"): run(ref_lines)}, {("ng", "lx"): ctl, ("ng", "w64"): ctl},
                targets=("lx", "w64"), pred={"lx": exp, "w64": None})
    check(v.endswith("FAIL)") and any("GRANTS" in x for x in p), "partial availability passed: %s" % v)
    # intended: first change = the first ACCEPT, nothing earlier differs; an unchanged route must not change
    it = D["intended"]
    tl = [l for l in good if not l.startswith("p3mod: ev") and not l.startswith("p3mod: ret")]
    tl = [l.replace("proof.b", "proof.c").replace("e2941945f069430a", package_sha(man, "proof.c")[:16]) for l in tl]
    armed_r = run(tl)
    new_r = run([l.replace("out=23 DEFER", "out=46 ACCEPT") for l in tl], st=[(10, "a"), (20, "b"), (35, "c")], flip=35)
    v, p, nn = J(it, {("ng", "lx"): new_r}, {("ng", "lx"): ctl}, armed_runs={("ng", "lx"): armed_r})
    check(v == "PASS", "an intended change at its first ACCEPT failed: %s" % p)
    early = run([l.replace("out=23 DEFER", "out=46 ACCEPT") for l in tl], st=[(9, "z"), (20, "b"), (35, "c")], flip=35)
    v, p, _ = J(it, {("ng", "lx"): early}, {("ng", "lx"): ctl}, armed_runs={("ng", "lx"): armed_r})
    check(v == "FAIL" and any("before the first ACCEPT" in x for x in p), "an earlier divergence passed: %s" % p)
    v, p, _ = J(it, {("ng", "lx"): new_r}, {("ng", "lx"): ctl}, armed_runs=None)
    check(v == "FAIL", "an intended change without the armed run passed")
    v, p, _ = J(it, {("chk", "lx"): new_r}, {("chk", "lx"): ctl}, routes=("chk",), armed_runs={("chk", "lx"): armed_r})
    check(v == "FAIL" and any("differs from the control" in x for x in p), "a change on the unchanged route passed")
    # compiled-out: any p3mod line is a runtime activation; a binary with the host's strings is not compiled out
    co = D["compiled-out"]
    v, p, _ = J(co, {("ng", "lx"): run(["p3mod: T f=1 b=0 caller 1 1 0 0 amb=0 priv=0"])}, {("ng", "lx"): ctl})
    check(v == "FAIL", "a compiled-out run with a p3mod line passed")
    v, p, _ = judge_case(co, {("ng", "lx"): ctl}, {("ng", "lx"): ctl}, ["lx"], ["ng"], ["ng"], None, {"lx": None},
                         {"lx": dict(sha256="0", cmake="-DP3_MODAPI=OFF", host_strings=True)}, man)
    check(v == "FAIL", "a compiled-out binary with the host's strings passed")
    # the capability gate itself
    cat = catalog()
    check(check_needs(cat, "x", [("fixture.order_hold", 1, 0)], "lx", "player")[0] is not None, "the stall fixture granted to player")
    check(check_needs(cat, "x", [("fixture.order_hold", 1, 0)], "lx", "proof")[0] is None, "the stall fixture refused to proof")
    check(check_needs(cat, "x", [("orpheus.demo-damage", 1, 0)], "w64", "player")[0] is not None, "the demo provider granted to player")
    check((check_needs(cat, "x", [], "lx", "player", 0, 0)[0] or "").startswith("REFUSED OLD_CLIENT"), "an old client was not refused")
    pp = D["player-profile"]
    check(pp["profile"] == "player" and gate_prediction(cat, pp, ["lx"])["lx"], "the player-profile case was preflighted as proof")
    # receipts v2: canonical, zero rows dropped, an unended run refused with deliveries
    z = "00" * 32
    rec = dict(case="t", mode="armed", role="new", target="lx", route="ng", end="exit-0", ends=True, rc=0, flips=1, traps=0, steps_n=1, steps=z,
               states_n=1, state=z, out=z, binary=z, flat="22" * 20, status="off", source="fresh", fixture=z, deliveries={"b": 1, "a": 0}, diagnostics={})
    d2 = modwire.decode(modwire.receipt2(rec))[3]
    check([w["site"] for w in d2["deliveries"]] == ["b"] and "audio" not in d2, "receipt v2: zero row kept or absent audio written")
    try:
        modwire.receipt2(dict(rec, ends=False))
        check(False, "receipt v2 of an unended run with deliveries accepted")
    except ValueError:
        check(True, "")
    # the B2a broker's facts (the fact-broker work, ported to format 2 by the join): an `E` line is a publication (diagnostic + transcript), the
    # provider's delivery is its `ret ev fact.<kind>` line; a different transcript across targets fails; the broker's summary is no loss
    fl = good + ["p3mod: E 1 r=1 t=40 b=1 battle.begin a=1", "p3mod: E 2 r=1 t=41 b=1 turn.started a=1 b=0",
                 "p3mod: F summary: run 1, tick 99, published 2, captured 2, unavailable 0, refused 0, nested 0, nested pumps 0, duplicate pumps 0, "
                 "cancelled 0, discarded 0, subscriber stops 0, stops 0, field recontrol 0"]
    fr = run(fl)
    check(fr["diagnostics"].get("pub.fact.battle.begin") == 1 and "fact.battle.begin" not in fr["deliveries"] and fr["facts"] == 2 and fr["transcript"],
          "fact publication lines: %r" % fr["diagnostics"])
    check(not fr["loss"], "the broker summary line counted as a loss")
    fr2 = run(fl[:-2] + ["p3mod: E 2 r=1 t=42 b=1 turn.started a=1 b=0"])
    v, p, _ = J(armed, {("ng", "lx"): fr, ("ng", "w64"): fr2}, {("ng", "lx"): ctl, ("ng", "w64"): ctl}, targets=("lx", "w64"))
    check(v == "FAIL" and any("fact transcript" in x for x in p), "a different fact transcript across targets passed: %s" % p)
    fd = run(fl + ["p3mod: ret ev fact.battle.begin b=1 n=1"])
    check(fd["deliveries"].get("fact.battle.begin") == 1, "a fact delivery (ret ev fact.<kind>) was not counted")
    # frozen evidence is never rewritten
    with tempfile.TemporaryDirectory() as td:
        write_once(Path(td) / "x", b"a")
        try:
            write_once(Path(td) / "x", b"b")
            check(False, "frozen evidence was rewritten")
        except SystemExit:
            check(True, "")
    for f in fails:
        print("modproof selftest FAIL: %s" % f)
    print("modproof selftest: %d checks, %d failed" % (n, len(fails)))
    return 1 if fails else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("cmd", choices=["freeze", "run", "evaluate", "needs", "selftest", "needs-fixtures"])
    ap.add_argument("dir", nargs="?")
    ap.add_argument("--increment", default="0b")
    ap.add_argument("--commit", default="HEAD")
    ap.add_argument("--control", default="")
    ap.add_argument("--targets", default="")
    ap.add_argument("--routes", default="")
    ap.add_argument("--cases", default="")
    ap.add_argument("--out", default="")
    ap.add_argument("--oracle", default="", help="evaluate: judge with this manifest instead of the frozen one (same cases, same runs; its sha256 is recorded)")
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--rerun", action="store_true")
    ap.add_argument("--release", action="store_true", help="exit 3 unless the RELEASE verdict is PASS")
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args(argv)
    if a.cmd == "selftest":
        return selftest()
    if a.cmd == "needs-fixtures":
        print("modproof: %d need documents in %s" % (needs_fixtures(a.dir), a.dir))
        return 0
    if a.cmd == "needs":
        man, der = schema.load(PROOF_DIR / ("%s.json" % a.increment), catalog())
        cat = catalog()
        for d in der["cases"]:
            for tg, why in sorted(gate_prediction(cat, d, a.targets.split(",") if a.targets else man["fixture"]["targets"]).items()):
                print("%-20s %-4s %-6s %s" % (d["id"], tg, d["profile"], why or "GRANTED"))
            for p in gate_problems(d, gate_prediction(cat, d, a.targets.split(",") if a.targets else man["fixture"]["targets"])):
                print("%-20s PROBLEM %s" % (d["id"], p))
        return 0
    if not a.out:
        raise SystemExit("modproof: --out DIR (an evidence directory: frozen inputs, artifacts, judgments)")
    if a.cmd == "evaluate":
        return evaluate(a.out, a.oracle or None, a.release)
    r = Runner(a)
    if a.cmd == "freeze":
        return 0
    return r.run()


if __name__ == "__main__":
    sys.exit(main())
