#!/usr/bin/env python3
"""Host test for tools/p3vita/sweep-sample.py: each line of sample.tsv can be played, and the fights and casts get a route that raises the enemies' maximum HP.

Run: python3 tools/p3/tests/sweep_sample_test.py     (needs no disc)
"""
import csv
import importlib.util
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
ROUTES = ROOT / "tools/p3/routes"
spec = importlib.util.spec_from_file_location("sweep_sample", ROOT / "tools/p3vita/sweep-sample.py")
sample = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sample)


def flatten(route, out, params=""):
    subprocess.run([sys.executable, ROUTES / "flatten.py", route, out], env=dict(os.environ, ROUTE_PARAMS=params), check=True, stdout=subprocess.DEVNULL)
    return out.read_text().splitlines()


with open(ROOT / "tools/p3vita/sample.tsv", newline="") as f:
    rows = list(csv.DictReader(f, delimiter="\t"))
assert {r["kind"] for r in rows} == set(sample.KINDS)
assert len({r["unit"] for r in rows}) == len(rows), "a unit is there twice"
assert all(r["reason"] and int(r["limit"]) > 0 for r in rows)
limits = [int(r["limit"]) for r in rows if r["kind"] == "menu"]
assert limits == sorted(limits), "menus with a long limit come last"

with tempfile.TemporaryDirectory() as folder:
    flat = Path(folder) / "route.flat"
    for row in rows:
        if row["kind"] == "menu":
            assert any(line.startswith("shot ") for line in flatten(ROUTES / (row["unit"] + ".route"), flat)), row["unit"]
    foes = Path(folder) / "foes.route"
    sample.fights.write_foes(foes)
    for start in ("state", "j", "a"):
        lines = flatten(ROUTES / "sweep-fight.route", flat, f"FROM={start} STEP=floor AT=3 FOES={foes} HP={sample.fights.FOES_HP}")
        pokes = [line for line in lines if line.startswith("poke ")]
        assert len(pokes) == 336 and pokes[1] == "poke 7ce410>42 20000"
        assert any(line.split("#")[0].split() == ["foehp", "20000", "keep"] for line in lines)
print("ok")
