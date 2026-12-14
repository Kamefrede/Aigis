"""Freeze orpheus-mods into ONE executable for players (no Python to install): orpheus-mods.exe on Windows, orpheus-mods on Linux.

    python tools/p3/orpheus_mods/freeze.py OUT_DIR [--check]

The freezer is PyInstaller (pinned below; GPL-2.0-or-later WITH the PyInstaller Bootloader exception, which lets the bootloader be shipped
inside a program under any licence: the tool stays MIT; the embedded CPython is PSF-2.0, its notice goes into THIRD_PARTY_NOTICES with the
release). It builds for the machine it runs on: run it on Windows for the .exe and on Linux (the p4pc-ci image, the same glibc floor as the
game's own Linux build) for the Linux program. Python 3.11+ and `pip install pyinstaller==PYINSTALLER` (a virtual environment) on the
build machine only.

What goes in: the tool's modules and the four data files the game is generated from (config/modapi: schema.txt, fields.tsv,
constraints.tsv, capabilities.tsv) under data/, where datafiles.py looks first. --check then runs the frozen program against the tool's
golden cases' answers and every runnable example of the player docs (tools/p3/tests/orpheus_mods/docs_examples.py --exe): the frozen
tool must print exactly what the source tree prints."""
import os
import shutil
import subprocess
import sys
import tempfile

PYINSTALLER = "6.22.3"
HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
MODULES = ["__main__.py", "cli.py", "planner.py", "lower.py", "caps.py", "disc.py", "tomlscan.py", "datafiles.py", "docsgen.py", "filemods.py", "play.py"]
DATA = ["schema.txt", "capabilities.tsv", "fields.tsv", "constraints.tsv"]


def main(argv):
    if not argv or argv[0].startswith("-"):
        print(__doc__)
        return 2
    out = os.path.abspath(argv[0])
    check = "--check" in argv[1:]
    sys.path.insert(0, HERE)
    import datafiles
    try:
        import PyInstaller
        version = PyInstaller.__version__
    except ImportError:
        print("freeze: PyInstaller is not installed: pip install pyinstaller==%s (in a virtual environment)" % PYINSTALLER)
        return 2
    if version != PYINSTALLER:
        print("freeze: PyInstaller %s, expected %s (the pin of this script): continuing, but say so in the release notes" % (version, PYINSTALLER))
    stage = tempfile.mkdtemp(prefix="orpheus-mods-freeze-")
    try:
        os.makedirs(os.path.join(stage, "src", "data"))
        for m in MODULES:
            shutil.copy2(os.path.join(HERE, m), os.path.join(stage, "src", m))
        for d in DATA:
            with open(os.path.join(stage, "src", "data", d), "wb") as fh:
                fh.write(datafiles.read(d))
        sep = ";" if os.name == "nt" else ":"
        cmd = [sys.executable, "-m", "PyInstaller", "--onefile", "--noconfirm", "--clean", "--name", "orpheus-mods", "--console",
               "--distpath", out, "--workpath", os.path.join(stage, "build"), "--specpath", stage,
               "--paths", os.path.join(stage, "src"), "--add-data", os.path.join(stage, "src", "data") + sep + "data",
               "--exclude-module", "tkinter", "--exclude-module", "unittest", "--exclude-module", "pydoc",
               os.path.join(stage, "src", "__main__.py")]
        for m in MODULES:
            if m != "__main__.py":
                cmd[-1:-1] = ["--hidden-import", m[:-3]]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout[-3000:] + r.stderr[-3000:])
            print("freeze: PyInstaller failed (exit %d)" % r.returncode)
            return 1
    finally:
        shutil.rmtree(stage, ignore_errors=True)
    exe = os.path.join(out, "orpheus-mods.exe" if os.name == "nt" else "orpheus-mods")
    import hashlib
    sha = hashlib.sha256(open(exe, "rb").read()).hexdigest()
    print("freeze: wrote %s (%d bytes, sha256 %s; PyInstaller %s, Python %d.%d.%d)" % (exe, os.path.getsize(exe), sha, version, *sys.version_info[:3]))
    if not check:
        return 0
    env = dict(os.environ)
    env.pop("PYTHONPATH", None)
    rc = 0
    r = subprocess.run([exe, "--help"], capture_output=True, text=True, env=env)
    print("freeze: --help exit %d (%s)" % (r.returncode, "ok" if r.returncode == 0 and "orpheus-mods" in r.stdout else "FAIL"))
    rc |= r.returncode != 0
    r = subprocess.run([sys.executable, os.path.join(REPO, "tools", "p3", "tests", "orpheus_mods", "run_tests.py"), "--tool", exe],
                       capture_output=True, text=True, env=env)
    print(r.stdout.strip().split("\n")[-1])
    rc |= r.returncode != 0
    r = subprocess.run([sys.executable, os.path.join(REPO, "tools", "p3", "tests", "orpheus_mods", "docs_examples.py"), "--exe", exe],
                       capture_output=True, text=True, env=env)
    print(r.stdout.strip())
    rc |= r.returncode != 0
    return 1 if rc else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
