#!/usr/bin/env python3
"""Parity: orpheus-mods' planner (tools/p3/orpheus_mods/planner.py) against the game's (src/platform/mod/modplan.c).

    python tools/p3/tests/orpheus_mods/parity.py --c "PATH/modplan_test" [--run wine] [--fuzz N] [--seed S] [--keep DIR] [INPUT...]

Every input is planned by both: the C side is `modplan_test --explain FILE` with MODPLAN_CANONICAL=1 (what `p3pc --orpheus-mods plan
--explain --canonical --input FILE` prints: the explain text, then the canonical plan), the Python side is planner.plan_text. The exit
code, stdout (byte for byte; CR LF from a Windows build is read as LF) and, for an input the parser refuses, the reason must be equal.
Inputs: every .plan of tools/p3/tests/modplan/ (the planner's own corpus), every plan input the tool's golden tests lower
(tools/p3/tests/orpheus_mods/cases/*/plan-input.txt) and N seeded fuzz inputs (data sources with valid and invalid rows, fields, operations,
values at and beyond every bound, scales, expectations, exclusive patches, real and stale D4 picks, relations, ranks, a few file and rules
sources and malformed lines). Exit 0 = no difference. --keep DIR writes each differing input and both outputs there."""
import argparse
import os
import random
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "p3", "orpheus_mods"))
import planner  # noqa: E402


def run_c(cmd, path):
    env = dict(os.environ, MODPLAN_CANONICAL="1")
    r = subprocess.run(cmd + ["--explain", path], capture_output=True, env=env)
    out = r.stdout.replace(b"\r\n", b"\n").decode("latin-1")
    err = r.stderr.replace(b"\r\n", b"\n").decode("latin-1")
    return r.returncode, out, err


ROWS_GOOD = ["skill/agi", "skill/bufu", "skill/zio", "skill/garu", "skill/agilao", "skill/dia", "skill/maragidyne_050", "skill/slash_attack"]
ROWS_BAD = ["skill/008", "skill/for_debug", "skill/resist_slash", "skill/nope", "item/medicine", "new:skill/x", "-", "skill/agi_x"]
FIELDS = ["Power"] * 8 + ["EffectKind", "SpPower", "Name", "Flags", "Powr"]
EFFECT_KINDS = [0, 1, 1, 1, 2, 5, 6, 8, 9, 11, 12, 15, 16]


def value(rng):
    return rng.choice([rng.randint(-50, 400), rng.randint(0, 120), 0, 1, 100, 99, 101, -1, 32767, -32768, 32768, -32769, 65535, -65535,
                       65536, 9223372036854775807, -9223372036854775808, rng.randint(-40000, 40000)])


def scale(rng):
    if rng.random() < 0.04:
        return rng.choice(["1/0", "0/1", "1000000/1", "1/1000000", "-1/2", "3/-2", "1000001/1", "x/2", "5"])
    return "%d/%d" % (rng.choice([1, 2, 3, 5, 7, -3, 13, 997]), rng.choice([1, 2, 3, 4, 10, 6, 999]))


def fuzz_input(rng, n_index):
    lines = ["orpheus-plan-input 1"]
    if rng.random() < 0.92:
        lines.append("limit data=1")
    if rng.random() < 0.05:
        lines.append("scenario answer")
    if rng.random() < 0.05:
        lines.append("schema " + rng.choice(["0" * 64, planner.default_schema().sha256]))
    clean = rng.random() < 0.5  # half the inputs stay inside the schema: more plans reach the calculus, conflicts and picks
    rows = rng.sample(ROWS_GOOD, rng.randint(1, 4))
    for r in rows + (["skill/zio"] if rng.random() < 0.2 else []):
        parts = ["pristine", r]
        if rng.random() < 0.95:
            parts.append("Power=%d" % rng.choice([40, 0, 100, 10, 1, 50, 320, 32767]))
        if rng.random() < 0.9:
            parts.append("EffectKind=%d" % rng.choice(EFFECT_KINDS))
        if rng.random() < 0.9:
            parts.append("Flags=%d" % rng.choice([0, 0, 2, 3, 1]))
        lines.append(" ".join(parts))
    ids = ["a.mod", "b.mod", "c.mod", "d-mod", "e_mod"]
    n_src = rng.randint(1, 4)
    chosen = rng.sample(ids, n_src)
    if not clean and rng.random() < 0.05:
        chosen.append(chosen[0])
    for sid in chosen:
        src = ["source", "data", sid, rng.choice(["1", "2", "1.0.0"])]
        if rng.random() < 0.4:
            src.append("rank=%d" % rng.randint(0, 3))
        for rel in ("after", "before") if clean else ("after", "before", "requires"):
            if rng.random() < 0.15:
                src.append("%s=%s" % (rel, rng.choice(ids)))
        lines.append(" ".join(src))
        for k in range(rng.randint(0, 5)):
            serial = k + 1 if rng.random() < 0.97 else rng.choice([1, 1, 0, 4294967295, 4294967296, -1])
            row = rng.choice(rows) if clean or rng.random() < 0.9 else rng.choice(ROWS_BAD)
            field = "Power" if clean else rng.choice(FIELDS)
            op = rng.choice(["set", "set", "add", "scale", "atLeast", "atMost"] + (["mul"] if rng.random() < 0.01 else []))
            val = scale(rng) if op == "scale" else str(rng.randint(-20, 120) if clean else value(rng))
            parts = ["patch", str(serial), row, field, op, val]
            if rng.random() < 0.6:
                parts.append("at=data/skills.toml:%d" % rng.randint(1, 40))
            if rng.random() < (0.03 if clean else 0.2):
                parts.append("expect=%d" % rng.choice([40, 0, 100, 41]))
            if rng.random() < 0.06:
                parts.append("exclusive")
            if rng.random() < 0.005:
                parts.append(rng.choice(["at=/abs/path", "at=../x", "bogus"]))
            lines.append(" ".join(parts))
    if rng.random() < 0.1:
        lines.append("source files f.mod 1")
        lines.append("file BTL/BATTLE/SKILL.TBL @abc")
    if rng.random() < 0.03:
        lines.append(rng.choice(["bogus line", "patch 1 skill/agi Power set", "pristine skill/agi Power=x", "choice a b"]))
    text = "\n".join(lines) + "\n"
    # a real pick for the first conflict (computed by planning once), or a stale one
    if rng.random() < 0.5:
        try:
            inp, _ = planner.parse_input(text)
            plan = planner.resolve(inp)
            if plan.code == planner.ERR_FIELD and plan.conflict_digest:
                owner = rng.choice(chosen)
                digest = plan.conflict_digest if rng.random() < 0.8 else "f" * 64
                text += "choice %s %s %s %s\n" % (plan.conflict_row, plan.conflict_field, digest, owner)
        except planner.ParseError:
            pass
    return text


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--c", required=True, help="the C planner: a modplan_test binary")
    ap.add_argument("--run", default="", help="a runner prefix (wine)")
    ap.add_argument("--fuzz", type=int, default=400)
    ap.add_argument("--seed", type=int, default=20261213)
    ap.add_argument("--keep", default="")
    ap.add_argument("--work", default="", help="where the fuzz inputs are written (default: a new temporary directory)")
    ap.add_argument("inputs", nargs="*")
    a = ap.parse_args()
    cmd = (a.run.split() if a.run else []) + [a.c]
    inputs = list(a.inputs)
    if not inputs:
        corpus = os.path.join(REPO, "tools", "p3", "tests", "modplan")
        inputs += sorted(os.path.join(corpus, f) for f in os.listdir(corpus) if f.endswith(".plan"))
        cases = os.path.join(HERE, "cases")
        if os.path.isdir(cases):
            for d in sorted(os.listdir(cases)):
                p = os.path.join(cases, d, "plan-input.txt")
                if os.path.isfile(p):
                    inputs.append(p)
    if a.work:
        os.makedirs(a.work, exist_ok=True)
    tmp = a.work or tempfile.mkdtemp(prefix="orpheus-mods-parity-")  # the fuzz inputs stay (nothing is deleted)
    rng = random.Random(a.seed)
    for i in range(a.fuzz):
        p = os.path.join(tmp, "fuzz-%04d.plan" % i)
        with open(p, "wb") as fh:
            fh.write(fuzz_input(rng, i).encode("latin-1"))
        inputs.append(p)
    diffs = 0
    codes = {}
    for path in inputs:
        with open(path, "rb") as fh:
            text = fh.read().decode("latin-1")
        rc_c, out_c, err_c = run_c(cmd, path)
        rc_p, out_p, err_p = planner.plan_text(text)
        same = rc_c == rc_p and out_c == out_p and (rc_c != 2 or err_c.strip() == err_p.strip())
        if rc_c in (0, 1):
            code = "OK" if rc_c == 0 else out_c.split("Result: REFUSED ", 1)[-1].split(":", 1)[0]
        else:
            code = "PARSE"
        codes[code] = codes.get(code, 0) + 1
        if not same:
            diffs += 1
            print("DIFF %s: rc C %d / Python %d" % (path, rc_c, rc_p))
            if a.keep:
                os.makedirs(a.keep, exist_ok=True)
                base = os.path.join(a.keep, os.path.basename(path))
                with open(base, "wb") as fh:
                    fh.write(text.encode("latin-1"))
                with open(base + ".c.txt", "wb") as fh:
                    fh.write((out_c + err_c).encode("latin-1"))
                with open(base + ".py.txt", "wb") as fh:
                    fh.write((out_p + err_p).encode("latin-1"))
    print("parity: %s: %d inputs (%d corpus/cases, %d fuzz seed %d), %d differ; answers %s" % (
        "ok" if diffs == 0 else "FAILED", len(inputs), len(inputs) - a.fuzz, a.fuzz, a.seed, diffs,
        ", ".join("%s %d" % kv for kv in sorted(codes.items()))))
    return 1 if diffs else 0


if __name__ == "__main__":
    sys.exit(main())
