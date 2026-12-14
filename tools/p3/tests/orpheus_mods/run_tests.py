#!/usr/bin/env python3
"""The orpheus-mods tests: golden CLI outputs, the error corpus (every code of the tool's catalogue has a case), the lowered plan
inputs (the IR golden of docs/p3/MODAPI-DATA.md §2), the generated docs and the bundled single-file tool.

    python tools/p3/tests/orpheus_mods/run_tests.py [--work DIR] [--bless] [--tool EXE] [CASE...]

Each case is a folder of cases/: `cmd` (one tool command per line, run in a copy of the folder; @PRISTINE = pristine.txt, the test
values; @EXAMPLES = docs/mods/examples), the mod folders it names, `expected.txt` (every command's stdout and exit code) and, when a
command writes it, `plan-input.txt` (the lowering). The parity test (parity.py) plans every plan-input.txt with the C planner too.
Exit 0 = every case, the coverage, the docs and the bundle are as committed. --bless rewrites expected.txt / plan-input.txt (review the
diff: a changed golden is a changed message or plan for every author). --tool EXE runs every case with a frozen orpheus-mods program
(freeze.py: the release's single executable) instead of the source tree: the answers must be the same (the docs and bundle checks are the
source tree's and are skipped). Nothing outside --work is written; nothing is deleted."""
import argparse
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", "..", ".."))
TOOL = os.path.join(REPO, "tools", "p3", "orpheus_mods")
sys.path.insert(0, TOOL)
import lower  # noqa: E402

PY = sys.executable


def run_tool(args, cwd, tool=TOOL):
    env = dict(os.environ, PYTHONIOENCODING="utf-8", PYTHONDONTWRITEBYTECODE="1")
    env.pop("ORPHEUS_MODS_DISC", None)
    r = subprocess.run(([tool] if os.path.isfile(tool) and not tool.endswith(".pyz") else [PY, tool]) + args, cwd=cwd, capture_output=True, env=env)
    out = r.stdout.decode("utf-8").replace("\r\n", "\n")
    out = re.sub(r"(?m)^(  python         ).*$", r"\1<this machine>", out)   # doctor: host facts are not golden
    out = re.sub(r"(?m)^(  system         )[^,]*,", r"\1<this machine>,", out)
    if tool != TOOL:  # a frozen or bundled tool reads its data from inside itself: where the data came from is not part of the answer
        out = out.replace(", bundled)", ", checkout)").replace("(bundled)\n", "(checkout)\n")
    err = r.stderr.decode("utf-8").replace("\r\n", "\n")
    return r.returncode, out + (("STDERR:\n" + err) if err else "")


def case_output(case_dir, work, tool=TOOL):
    dst = os.path.join(work, os.path.basename(case_dir))
    if os.path.exists(dst):
        raise SystemExit("run_tests: %s exists: give a fresh --work (nothing is deleted)" % dst)
    shutil.copytree(case_dir, dst, ignore=shutil.ignore_patterns("expected.txt", "plan-input.txt"))
    with open(os.path.join(case_dir, "cmd"), encoding="utf-8") as fh:
        cmds = [c.strip() for c in fh if c.strip()]
    text = []
    for c in cmds:
        c = c.replace("@PRISTINE", os.path.join(HERE, "pristine.txt")).replace("@EXAMPLES", os.path.join(REPO, "docs", "mods", "examples"))
        c = c.replace("@TOOL", TOOL)
        args = [x.replace("\\", "/") for x in shlex.split(c.replace("\\", "/"))]
        rc, out = run_tool(args, dst, tool)
        shown = re.sub(r"(?:[A-Za-z]:)?/[^ \"]*/([^/ \"]+)", r"<\1>", " ".join(args))  # no machine paths in a golden
        text.append("$ orpheus-mods %s\n%sexit %d\n" % (shown, out, rc))
    pin = os.path.join(dst, "plan-input.txt")
    return "\n".join(text), (open(pin, encoding="utf-8").read() if os.path.isfile(pin) else None)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", default="")
    ap.add_argument("--bless", action="store_true")
    ap.add_argument("--tool", default=TOOL, help="a frozen orpheus-mods executable to run the cases with")
    ap.add_argument("cases", nargs="*")
    a = ap.parse_args()
    work = a.work or tempfile.mkdtemp(prefix="orpheus-mods-tests-")
    os.makedirs(work, exist_ok=True)
    cases_dir = os.path.join(HERE, "cases")
    names = a.cases or sorted(os.listdir(cases_dir))
    fails = 0
    seen_codes = set()
    for name in names:
        d = os.path.join(cases_dir, name)
        out, pin = case_output(d, os.path.join(work, "cases"), os.path.abspath(a.tool) if a.tool != TOOL else TOOL)
        exp_path = os.path.join(d, "expected.txt")
        for code in lower.ERRORS:
            if "[%s]" % code in out:
                seen_codes.add(code)
        ok = True
        if a.bless:
            with open(exp_path, "w", encoding="utf-8", newline="\n") as fh:
                fh.write(out)
            if pin is not None:
                with open(os.path.join(d, "plan-input.txt"), "w", encoding="utf-8", newline="\n") as fh:
                    fh.write(pin)
        else:
            exp = open(exp_path, encoding="utf-8").read() if os.path.isfile(exp_path) else None
            if exp != out:
                ok = False
                print("FAIL %s: the output differs from expected.txt" % name)
                import difflib
                for line in list(difflib.unified_diff((exp or "").split("\n"), out.split("\n"), "expected", "actual", lineterm=""))[:30]:
                    print("    " + line)
            gp = os.path.join(d, "plan-input.txt")
            if pin is not None and (not os.path.isfile(gp) or open(gp, encoding="utf-8").read() != pin):
                ok = False
                print("FAIL %s: the lowered plan input differs from plan-input.txt" % name)
        if not ok:
            fails += 1
        else:
            print("ok   %s" % name)
    if not a.cases and a.tool != TOOL:
        pass
    elif not a.cases:
        missing = sorted(set(lower.ERRORS) - seen_codes)
        if missing:
            fails += 1
            print("FAIL coverage: no case shows %s (every code of the error catalogue needs a case)" % ", ".join(missing))
        else:
            print("ok   coverage: all %d codes of the error catalogue appear in a case" % len(lower.ERRORS))
        rc, out = run_tool(["docs", "--out", os.path.join(REPO, "docs", "mods"), "--check"], REPO)
        if rc != 0:
            fails += 1
            print("FAIL docs: docs/mods is not what `orpheus-mods docs` generates:\n" + out)
        else:
            print("ok   docs: docs/mods is current")
        pyz = os.path.join(work, "orpheus-mods.pyz")
        rc, out = run_tool(["bundle", pyz], REPO)
        if rc != 0:
            fails += 1
            print("FAIL bundle: " + out)
        else:
            alt = os.path.join(work, "bundle-cases")
            os.makedirs(alt, exist_ok=True)
            out1, _ = case_output(os.path.join(cases_dir, "ok-agi"), alt, tool=pyz)
            exp = open(os.path.join(cases_dir, "ok-agi", "expected.txt"), encoding="utf-8").read()
            if out1 != exp:
                fails += 1
                print("FAIL bundle: the single-file tool answers ok-agi differently")
            else:
                print("ok   bundle: orpheus-mods.pyz gives the same answer")
    print("orpheus-mods tests: %s (%d cases, %d failed)" % ("ok" if fails == 0 else "FAILED", len(names), fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
