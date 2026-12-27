#!/usr/bin/env python3
"""Ranks the picture pairs of sweep-scenes.py by how much they differ, so that a person looks at the suspicious ones first.

    sweep-rank-scenes.py OUT [--to DIR] [--sheets N] [--jobs N]     DIR is OUT/rank unless given

Works while the sweep still runs: a unit that one side has not played yet is skipped and counted.

    DIR/rank.tsv        each moment of each unit, the most suspicious first. Before them the units that failed on one side only,
                        the moments without a picture on one side, and the units that failed on both (these have no sheet)
    DIR/worst-NN.jpg    twelve pairs a sheet in the order of the table, the original above the port, the worst place framed
    DIR/clean.jpg       pairs taken at random from those with a score below 5, to check that they are clean. A lost shadow of a person scores 8

How a moment is judged, with the measures of sweep_pictures.py (as sweep-rank.py does for fights):
- The overall brightness is made equal first, up to 8 levels. More than that counts as a difference.
- Every neighbouring picture of one side is compared with every one of the other. A tile's difference is the least of all these pairs, so what moves
  or blinks costs little and what is wrong in every picture stays. The worst tile is `steady`. `peak` is the worst tile of the picture without a match.
- `tint` is how far the colour of a place, averaged over about 40 pixels, moves away from grey: it sees through the pattern of a wall.
- The calendar and the place's name are measured apart as `text`, with the colours of a wider neighbourhood, as the port's letters are narrower.
- In an event the text box and the portrait are measured apart as `page`, at a quarter, as the two sides can be at another page of the talk.
- score = the largest of steady + peak / 4 + tint / 2, text / 2 and page / 4, plus the brightness beyond 8 levels.

The reason names the largest part: tile, colour, brightness, text, page, missing picture, failed.
"""
import argparse, collections, concurrent.futures, itertools, os, random, re, statistics, subprocess, sys

from sweep_pictures import HEIGHT, SMALL, TILE, WIDTH, coarse, load, ranges, shift, tiles

SIDES = ("original", "port")
BRIGHTER = 8
CLEAN = 5
NARROWER = 6                 # cells to each side in which a letter of the other side may stand
PICTURE = (640, 360)
A_SHEET, ACROSS, SHOWN = 12, 4, (480, 270)
A_CLEAN_SHEET, CLEAN_ACROSS, CLEAN_SHOWN = 30, 6, (320, 180)
COLUMNS = ("unit", "moment", "score", "reason", "steady", "peak", "tint", "text", "page", "brighter", "place")
BLOCKS = WIDTH // SMALL


def cells(*boxes):
    """A weight for each cell: 1 inside one of the boxes (left, top, right, bottom)."""
    return bytes(any(left <= x < right and top <= y < bottom for left, top, right, bottom in boxes) for y in range(HEIGHT) for x in range(WIDTH))


CALENDAR, NAME, BOX, PORTRAIT = (84, 0, 120, 17), (0, 59, 62, 66), (3, 47, 117, 68), (76, 16, 119, 68)
TEXT = cells(CALENDAR, NAME)
PAGE = bytes(p and not t for p, t in zip(cells(BOX, PORTRAIT), TEXT))
NOTHING = bytes(WIDTH * HEIGHT)


def block_differences(a, b):
    """For each block the port's difference in red, green and blue."""
    a, b = coarse(a), coarse(b)
    size = len(a) // 3
    return [tuple(b[c * size + k] - a[c * size + k] for c in range(3)) for k in range(size)]


def tints(differences, scene):
    """{(block x, block y): how far the mean of 2x2 blocks moves away from grey}"""
    out = {}
    for y in range(HEIGHT // SMALL - 1):
        for x in range(BLOCKS - 1):
            if (x, y) in scene:
                around = [differences[(y + j) * BLOCKS + x + i] for i in (0, 1) for j in (0, 1)]
                mean = [sum(d[c] for d in around) / 4 for c in range(3)]
                out[x, y] = max(abs(m - sum(mean) / 3) for m in mean)
    return out


def least(pairs):
    """The place that differs most in the pair where it differs least: (difference, place, pair)"""
    places = next(iter(pairs.values()))
    return max((min((found[place], pair) for pair, found in pairs.items()) + (place,) for place in places), default=(0, (0, 0), (0, 0)))


def unmatched(pairs, counts):
    """The worst place of the picture whose best match is the worst: (difference, pair, place)"""
    worst = {pair: max((v, pair, place) for place, v in found.items()) for pair, found in pairs.items()}
    return max(min(w for pair, w in worst.items() if pair[side] == n) for side in (0, 1) for n in range(counts[side]))


def judge(job):
    """The row of one moment, or None when a picture was deleted meanwhile."""
    unit, moment, files = job
    try:
        sides = [load(side) for side in files]
    except subprocess.CalledProcessError:
        return None
    page = PAGE if unit.startswith("E") else NOTHING
    scene = bytes(not (t or p) for t, p in zip(TEXT, page))
    pairs = [(i, j) for i in range(len(sides[0])) for j in range(len(sides[1]))]

    differences = {(i, j): block_differences(sides[0][i], sides[1][j]) for i, j in pairs}
    clear = {(x, y) for y in range(HEIGHT // SMALL) for x in range(BLOCKS)
             if all(scene[(y * SMALL + j) * WIDTH + x * SMALL + i] for i in range(SMALL) for j in range(SMALL))}
    gap = statistics.median(sum(d[y * BLOCKS + x]) / 3 for d in differences.values() for x, y in clear)
    equal = round(max(-BRIGHTER, min(BRIGHTER, gap)))
    sides[1] = [shift(p, -equal) for p in sides[1]]

    def compared(weights, across=1):
        around = [[ranges(p, across) for p in side] for side in sides]
        both = {(i, j): (tiles(sides[0][i], around[1][j], weights), tiles(sides[1][j], around[0][i], weights)) for i, j in pairs}
        return {pair: {t: max(here[t], there[t]) for t in here} for pair, (here, there) in both.items()}

    in_scene = compared(scene)
    steady, peak = least(in_scene), unmatched(in_scene, [len(side) for side in sides])
    squares = {(x, y) for x, y in clear if {(x + 1, y), (x, y + 1), (x + 1, y + 1)} <= clear}
    tint = least({pair: tints(d, squares) for pair, d in differences.items()})
    text = least(compared(TEXT, NARROWER))
    talk = least(compared(page)) if any(page) else (0, (0, 0), (0, 0))

    parts = {"tile": steady[0] + peak[0] / 4 + tint[0] / 2, "text": text[0] / 2, "page": talk[0] / 4}
    reason = max(parts, key=parts.get)
    beyond = max(0, abs(gap) - BRIGHTER)
    score = parts[reason] + beyond
    shown, size = {"tile": steady if steady[0] >= peak[0] / 4 else peak, "text": text, "page": talk}[reason], TILE
    if reason == "tile" and tint[0] / 2 > steady[0] + peak[0] / 4:
        reason, shown, size = "colour", tint, SMALL
    if beyond > score / 2:
        reason = "brightness"
    _, (i, j), (x, y) = shown
    corner = [round(v * size * p / c) for v, p, c in zip((x, y), PICTURE, (WIDTH, HEIGHT))]
    return {"unit": unit, "moment": moment, "score": round(score, 1), "reason": reason, "steady": round(steady[0], 1), "peak": round(peak[0], 1),
            "tint": round(tint[0], 1), "text": round(text[0], 1), "page": round(talk[0], 1), "brighter": round(gap, 1), "place": "%d,%d" % tuple(corner),
            "files": (files[0][i], files[1][j])}


def moments(folder):
    found = collections.defaultdict(list)
    for name in sorted(os.listdir(folder)):
        if match := re.fullmatch(r"(\w+)-\d+\.(?:png|jpg)", name):
            found[match[1]].append(os.path.join(folder, name))
    return found


def status(folder):
    """("done" or "failed", the reason), or None when the unit is not played yet."""
    try:
        with open(os.path.join(folder, "status")) as f:
            fields = f.read().rstrip("\n").split("\t")
    except FileNotFoundError:
        return None
    return fields[0], fields[-1]


def survey(out):
    """(pairs to judge, rows known without a look, count of units by what became of them)"""
    jobs, known, counts = [], [], collections.Counter()
    for unit in sorted(os.listdir(out)):
        folders = [os.path.join(out, unit, side) for side in SIDES]
        if not any(map(os.path.isdir, folders)):
            continue
        results = [status(folder) for folder in folders]
        if None in results:
            counts["not played on both sides yet"] += 1
            continue
        failed = [side for side, result in zip(SIDES, results) if result[0] == "failed"]
        counts[("complete", "failed on one side", "failed on both sides")[len(failed)]] += 1
        found = [moments(folder) for folder in folders]
        if not any(found):
            counts["without any picture"] += 1
        last = tuple((f.pop("failed", None) or next(iter(f.values()), [None]))[0] for f in found)
        if failed:
            why = results[SIDES.index(failed[0])][1]
            known.append({"unit": unit, "moment": "-", "reason": f"failed on {' and '.join(failed)}: {why}", "files": last if len(failed) == 1 else None})
        for moment in sorted(set(found[0]) | set(found[1])):
            if all(moment in f for f in found):
                jobs.append((unit, moment, tuple(f[moment] for f in found)))
            elif not failed:
                known.append({"unit": unit, "moment": moment, "reason": "missing picture", "files": tuple(f[moment][0] if moment in f else None for f in found)})
    known.sort(key=lambda row: (row["files"] is None, row["moment"] != "-"))
    return jobs, known, counts


def sheet(path, numbered, across, shown):
    cards = []
    for number, row in numbered:
        pair = []
        for file in row["files"]:
            if file is None:
                pair += ["(", "-size", "%dx%d" % PICTURE, "xc:gray30", ")"]
                continue
            pair += ["(", file]
            if "place" in row:
                x, y = map(int, row["place"].split(","))
                size = TILE * PICTURE[0] // WIDTH
                pair += ["-fill", "none", "-stroke", "white", "-strokewidth", "5", "-draw", f"rectangle {x},{y} {x + size},{y + size}",
                         "-stroke", "red", "-strokewidth", "2", "-draw", f"rectangle {x},{y} {x + size},{y + size}"]
            pair.append(")")
        label = f"{number}  {row['unit']} {row['moment']}  {row.get('score', '')} {row['reason']}".replace("%", "%%").replace("\\", "/")
        cards.append(["(", *pair, "-resize", "%dx%d!" % shown, "-append", "-background", "white", "-stroke", "none", "-fill", "black", "-pointsize", "15",
                      "-gravity", "north", "-splice", "0x20", "-annotate", "+0+2", label[:shown[0] // 8], "-bordercolor", "white", "-border", "4", ")"])
    rows = [part for n in range(0, len(cards), across) for part in ("(", *itertools.chain(*cards[n:n + across]), "+append", ")")]
    subprocess.run(["magick", "-background", "white", *rows, "-append", "-quality", "85", path], check=True)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("out")
    p.add_argument("--to")
    p.add_argument("--sheets", type=int, default=60)
    p.add_argument("--jobs", type=int, default=4)
    a = p.parse_args()
    to = a.to or os.path.join(a.out, "rank")
    os.makedirs(to, exist_ok=True)
    jobs, table, counts = survey(a.out)
    with concurrent.futures.ProcessPoolExecutor(a.jobs) as pool:
        judged = list(pool.map(judge, jobs, chunksize=4))
    ranked = sorted(filter(None, judged), key=lambda row: -row["score"])
    table += ranked
    with open(os.path.join(to, "rank.tsv"), "w") as f:
        f.write("\t".join(("rank",) + COLUMNS) + "\n")
        f.writelines("\t".join([str(n)] + [str(row.get(c, "")) for c in COLUMNS]) + "\n" for n, row in enumerate(table, 1))

    for name in os.listdir(to):
        if re.fullmatch(r"worst-\d+\.jpg|clean\.jpg", name):
            os.remove(os.path.join(to, name))
    numbered = list(enumerate(table, 1))
    pictured = [pair for pair in numbered if pair[1]["files"]]
    sheets = [(os.path.join(to, f"worst-{n // A_SHEET + 1:02d}.jpg"), pictured[n:n + A_SHEET], ACROSS, SHOWN) for n in range(0, len(pictured), A_SHEET)][:a.sheets]
    clean = [pair for pair in numbered if pair[1].get("score", CLEAN) < CLEAN]
    if clean:
        chosen = sorted(random.sample(clean, min(A_CLEAN_SHEET, len(clean))), key=lambda pair: pair[0])
        sheets.append((os.path.join(to, "clean.jpg"), chosen, CLEAN_ACROSS, CLEAN_SHOWN))
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        list(pool.map(lambda job: sheet(*job), sheets))
    print(f"{len(ranked)} moments ranked, {len(table) - len(ranked)} without a pair, {judged.count(None)} unreadable. Units: "
          + ", ".join(f"{n} {what}" for what, n in sorted(counts.items())) + f". {to}/rank.tsv, {len(sheets)} sheets")


if __name__ == "__main__":
    sys.exit(main())
