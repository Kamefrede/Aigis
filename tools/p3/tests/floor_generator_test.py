#!/usr/bin/env python3
"""Host test of the random floor generator: overrides/001bcac0.c, overrides/001bc630.c and the RpRandom and rng_skip rows of
config/p4rw_fixes.txt against retail's code (the decompilation's C and the text the RpRandom row replaces), over random seeds, pattern sets, grids
and whole layouts. The grid, the whole Field, the generator's counters, the random state and the number of draws must be equal (floor_generator_test.c). Every broken variant below must fail.

Run (from the repository root): python3 tools/p3/tests/floor_generator_test.py [ROUNDS]
Exit 0 = passes, 1 = a check failed.
"""
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
TESTS = ROOT / "tools/p3/tests"
PLACE, FIND, RANDOM = "overrides/001bcac0.c", "overrides/001bc630.c", "RpRandom rows"
MUTANTS = [
    (PLACE, "failed |= 1u << ((slot - 1) * 4 + rotation);", "failed |= 1u << ((slot - 1) * 4);"),
    (PLACE, "failed |= 1u << ((slot - 1) * 4 + rotation);", "failed |= 1u << (slot - 1);"),
    (PLACE, "besideJunction ? junctionSlots : 0", "0"),
    (PLACE, "DUNGEON_PATTERN_SLOT_FOUR_WAY - 1", "DUNGEON_PATTERN_SLOT_FOUR_WAY"),
    (PLACE, "field, x, y) >= 2", "field, x, y) >= 3"),
    (PLACE, "readySet != set", "readySet == NULL"),
    (PLACE, "cell[32].occupied != 1", "cell[32].occupied == 0"),
    (PLACE, "cell[-17].occupied != 1 && cell[15].occupied != 1", "cell[-17].occupied != 1"),
    (PLACE, "(up->connections & DUNGEON_CELL_DOOR_DOWN)", "(up->connections & DUNGEON_CELL_DOOR_UP)"),
    (FIND, "startX > left - width", "startX >= left - width"),
    (FIND, "gridY == 0xe &&", "gridY == 0xf &&"),
    (FIND, "gridX == 1 &&", "gridX == 0 &&"),
    (FIND, "cell[1].occupied != 0", "cell[1].occupied == 1"),
    (FIND, "*y = startY;", "*y = top;"),
    (PLACE, "0xfu << (5 - 1) * 4 : 0xffffffffu", "0xfu << (5 - 1) * 4 : 0xfffeffffu"),
    (PLACE, "(DUNGEON_MAX_ATTEMPTS - attempts)", "(DUNGEON_MAX_ATTEMPTS - attempts + 1)"),
    (PLACE, "(atStart ? 1 : 2)", "2"),
    (PLACE, "(atStart ? 1 : 2)", "1"),
    (RANDOM, "left < WORDS ? left : WORDS", "WORDS"),
    (RANDOM, "words[i + WORDS - lag]", "words[(i + WORDS - lag - 1) % WORDS]"),
    (RANDOM, "(back + count) % WORDS", "(back + count) % (WORDS - 1)"),
    (RANDOM, "p4pc_rng_draws += count;", ""),
    (RANDOM, "back >= end", "back > end"),
    (RANDOM, "front >= end", "front > end"),
]


def function(source, name):
    return re.search(rf"^(?:static inline )?\w+ {name}\([^;]*?\)\n{{.*?^}}\n", source, re.S | re.M).group(0)


def table(source, name):
    return re.search(rf"^static const \w+ {name}\[.*?^}};\n", source, re.S | re.M).group(0)


def retail_and_port():
    dungeon, field = ((ROOT / f"decomp/src/Kosaka/Field/{n}.c").read_text(encoding="utf-8").replace("\r\n", "\n") for n in ("k_dungeon", "k_field"))
    names = ["K_FldDungeon_PlacePattern", "K_FldDungeon_FindPatternPlacement", "K_FldDungeon_PlaceRoomsFrom", "K_FldDungeon_GenerateLayout"]
    parts = {
        "head": table(field, "sFldDungeonTileCells") + function(field, "rotateNibble") + function(field, "K_FldDungeon_RotatePattern")
        + table(dungeon, "sDungeonPatternsJourney") + table(dungeon, "sDungeonPatternsAnswer"),
        **{n: function(dungeon, n) for n in names},
    }
    rows = [line.split("\t") for line in (ROOT / "config/p4rw_fixes.txt").read_text(encoding="utf-8").splitlines()
            if line.startswith("src/promoted/code1_003b.c\t")]
    row = next(r for r in rows if r[1].startswith("    u32 goldenValue;"))
    skip = next(r[2] for r in rows if "void rng_skip" in r[2]).replace("\\n", "\n")
    draw = ["""u32 RpRandom(void)
{
    p4pc_rng_draws++;
    if (p4pc_align_rng_calls_enabled)
        p4pc_align_rng_call(p4pc_rng_draws, __builtin_return_address(0));
""" + text.replace("\\n", "\n") + "    return (raw >> 1) & 0x7FFFFFFF;\n}\n" for text in row[1:3]]
    port = {**parts, names[1]: (ROOT / FIND).read_text(encoding="utf-8"), names[2]: (ROOT / PLACE).read_text(encoding="utf-8")}
    return (parts, draw[0]), (port, skip + draw[1]), names


def compile_side(folder, side, parts, draw, names):
    folder.mkdir()
    (folder / "generator.inc").write_text(parts["head"] + "".join(parts[n] for n in names), encoding="utf-8")
    (folder / "random.inc").write_text(draw, encoding="utf-8")
    subprocess.run(["clang", *FLAGS, f"-DSIDE={side}", f"-I{folder}", "-c", str(TESTS / "floor_generator_test.c"), "-o", str(folder / "side.o")], check=True)
    return folder / "side.o"


FLAGS = ["-m32", "-std=gnu11", "-O1", "-w", f"-I{ROOT / 'decomp/include'}"]


def main():
    rounds = sys.argv[1] if len(sys.argv) > 1 else "3000"
    (retail, retail_draw), (port, port_draw), names = retail_and_port()
    with tempfile.TemporaryDirectory() as name, ThreadPoolExecutor(min(8, os.cpu_count())) as pool:
        out = Path(name)
        subprocess.run(["clang", *FLAGS, "-c", str(TESTS / "floor_generator_test.c"), "-o", str(out / "driver.o")], check=True)
        reference = compile_side(out / "retail", "retail_side", retail, retail_draw, names)

        def build(folder, parts, draw):
            side = compile_side(out / folder, "port_side", parts, draw, names)
            subprocess.run(["clang", "-m32", str(out / "driver.o"), str(reference), str(side), "-o", str(out / folder / "test")], check=True)
            return out / folder / "test"

        def mutant(number):
            where, old, new = MUTANTS[number]
            key = {PLACE: names[2], FIND: names[1]}.get(where)
            text = port[key] if key else port_draw
            assert text.count(old) >= 1, f"{where}: no text {old!r}"
            changed = text.replace(old, new)
            test = build(f"mutant{number}", {**port, key: changed} if key else port, port_draw if key else changed)
            for part in range(4):
                try:
                    if subprocess.run([str(test), str(part), rounds], capture_output=True, timeout=30).returncode == 1:
                        return True
                except subprocess.TimeoutExpired:
                    return True
            return False

        real = build("port", port, port_draw)
        runs = list(pool.map(lambda part: subprocess.run([str(real), str(part), rounds], capture_output=True, text=True, timeout=300), range(8)))
        print("".join(r.stdout for r in runs), end="")
        caught = list(pool.map(mutant, range(len(MUTANTS))))
    for found, (where, old, new) in zip(caught, MUTANTS):
        if not found:
            print(f"NOT CAUGHT: {where}: {old!r} -> {new!r}")
    print(f"{sum(caught)} of {len(MUTANTS)} broken variants fail")
    sys.exit(0 if all(caught) and all(r.returncode == 0 for r in runs) else 1)


if __name__ == "__main__":
    main()
