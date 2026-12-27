#!/usr/bin/env python3
"""Finds small faults in the picture pairs of the sweeps that sweep-rank.py and sweep-rank-scenes.py cannot see, and shows them as close-ups.

    closeups.py scan OUT PAIRS... [--jobs N] [--units U...] [--thin SCORE]     PAIRS: folders of sweep-scenes.py, sweep-fights.py or sweep-skills.py,
                                                                               or of menu pictures
    closeups.py show OUT [--rank TSV...] [--limit N] [--least N] [--sheets N]
                      [--reason edge ...] [--zone scene]
    closeups.py prove OUT PAIRS... [--moments N] [--least N]

scan writes OUT/tiles.tsv, for each moment the highest places in the scene and in the text, over all and by each measure. A run that stopped goes on
where it was. sweep-scenes.py --check calls it for each unit as soon as both sides are done. show writes OUT/close.tsv and OUT/close-NN.jpg, with the
reason and zone in the name if given: one close-up for each group, those first that stand out most from the other places of their moment (a moving
camera makes all of them high), four times enlarged, the original above the port. With --rank it leaves out the moments that scored --limit or more in
the first comparison. prove puts mild faults of several sizes into copies of pictures and tells how many are found.

A picture is compared at full resolution in tiles of 12x12 pixels, 6 apart. Each region of the port's picture is first moved to where it fits best, by
parts of a pixel. The measures of a tile, each in units of its scale:
- edge: how far the gradients differ in direction and strength. A mirrored or shifted pattern has the same colours but other gradients.
- shift: how many pixels the pattern has moved, as far as that explains the difference.
- colour: how far its mean colour moves away from grey. stain: the same against the places around it, which sees a small move of a small place.
- light: how far its brightness moves against the whole picture.
- lost, extra: thin lines and spots of the original, or of the port, without a like one within 2 pixels on the other side.
The largest counts, in the pair of neighbouring pictures where it is least. From each measure half of what the most alike neighbours of one side
differ by it is taken away.

Known differences are not dropped. The column `known` names them, and their places come after all others:
- narrow letters: in the text, and the same line of the other side has the pattern at 3/4 or 4/3 of the width. Another letter or word is not marked.
- brighter: only light, and the port is up to 6 levels brighter. softer: the port's edges are weaker, as in its smoke.
- dots: lines both lost and extra at the same mean colour, as the dots of a fine pattern fall on other pixels at 960x544.
- eye band: the ends of the band in a fight or cast, which the port draws to the edges of the picture.
- moves: the side's own pictures differ there by at least half as much, as people and water do.
A mark is a guess: a missing thin line can be marked as softer. Places on the calendar, the text box and the like are of the zone `text` and come later.
"""
import argparse, collections, concurrent.futures, csv, ctypes, itertools, os, random, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SIDES = ("original", "port")
CELL = 6
PARTS = 9                        # MEASURES, soft and grey
MEASURES = ("edge", "colour", "lost", "extra", "light", "shift", "stain")
SCALE = (2.5, 2.0, .5, .5, 8.0, .15, .8)     # low enough to find the faults of prove: about five tiles in a hundred of a sound pair have more
KEPT, OF_EACH, APART = 8, 5, 4   # places of a moment in each zone, more of them for each measure, and cells between them
LOOK, AROUND = 6, 36             # a place's look is LOOK x LOOK points of the AROUND pixels about it
NEAR, ALIKE = 18, 12
KEEP = 1.0                       # the least score of a place in tiles.tsv
NARROW = .75                 # the width of the port's letters
STILL = ("narrow letters", "brighter")     # known differences that one picture shows as well as all
SAME_LETTERS, SOFTEST, SOFTER, BRIGHTER, MOVING = .45, .45, .75, 6, 1.0     # below SOFTEST the thing is gone
A_SHEET, ACROSS, CROP = 24, 8, 56
COLUMNS = ("folder", "unit", "moment", "score", *MEASURES, "soft", "grey", "moves", "known", "x", "y", "width", "height", "zone", "original", "port", "look")
TEXT = ((.34, 0, 1, .19), (.70, 0, 1, .26), (0, .86, .52, 1))
TALK = ((.02, .68, .98, 1), (.63, .23, 1, 1))     # the box and the portrait


def library(out):
    path, source = os.path.join(out, "closeups.so"), os.path.join(HERE, "closeups.c")
    if not os.path.exists(path) or os.path.getmtime(path) < os.path.getmtime(source):
        subprocess.run(["cc", "-O3", "-march=native", "-ffast-math", "-shared", "-fPIC", "-o", path, source, "-lm"], check=True)
    return ctypes.CDLL(path)


def moments(folder, units=None):
    """(unit, moment, the original's pictures, the port's, size) of these units, or of all"""
    top = os.path.join(folder, "units") if os.path.isdir(os.path.join(folder, "units")) else folder
    for unit in units or sorted(os.listdir(top)):
        sides = []
        for side in SIDES:
            found = collections.defaultdict(dict)
            place = os.path.join(top, unit, side)
            for name in os.listdir(place) if os.path.isdir(place) else ():
                if match := re.fullmatch(r"(?:shot_)?(.+?)(?:-(\d+))?\.(?:png|jpg)", name):
                    found[match[1]][int(match[2] or 0)] = os.path.join(place, name)
            sides.append(found)
        fight, menu = top != folder, unit.startswith("pictures")
        for moment in sorted(set(sides[0]) & set(sides[1]) - {"failed"}):
            a, b = (side[moment] for side in sides)
            if menu:
                for n in sorted(set(a) & set(b)):
                    yield unit, f"{moment}-{n}", [a[n]], [b[k] for k in (n - 1, n, n + 1) if k in b], (800, 448)
            elif moment == "cast":      # its pictures differ, and some are all dark: each third is a moment of its own
                for n in sorted(set(a) & set(b))[1::3]:
                    yield unit, f"cast-{n}", [a[n]], [b[k] for k in range(n - 2, n + 3) if k in b], (480, 272)
            else:
                yield unit, moment, [a[k] for k in sorted(a)], [b[k] for k in sorted(b)], (480, 272) if fight else (640, 360)


def load(files, size):
    return subprocess.run(["magick", *files, "-resize", "%dx%d!" % size, "-depth", "8", "rgb:-"], capture_output=True, check=True).stdout


def judge(lib, pixels, size, counts):
    """The scores of all tiles, their measures, pairs, and how much each side's own pictures differ there"""
    w, h = size
    cells = (w // CELL) * (h // CELL)
    best, measures, pair, moves = (ctypes.c_float * cells)(), (ctypes.c_float * (cells * PARTS))(), (ctypes.c_int * cells)(), (ctypes.c_float * cells)()
    lib.judge(bytes(pixels), w, h, *counts, (ctypes.c_float * len(SCALE))(*SCALE), best, measures, pair, moves)
    return best, measures, pair, moves


def places(judged, size, least, where):
    """The cells of the highest tiles of one zone, then of the highest by each measure, some way apart. where: (unit, moment, zone)

    Not the lowest: the last line of the original's pictures is always dark."""
    best, measures = judged[:2]
    across, down = size[0] // CELL, size[1] // CELL
    cells = [k for k in range(across * (down - 2)) if least <= best[k] < 1e8 and zone(*where[:2], size, k % across * CELL, k // across * CELL) == where[2]]
    chosen = []

    def choose(score, most):
        for k in sorted(cells, key=score, reverse=True):
            if len(chosen) >= most or score(k) < least:
                break
            x, y = k % across, k // across
            if all(max(abs(x - a), abs(y - b)) > APART for a, b in chosen):
                chosen.append((x, y))
    choose(lambda k: best[k], KEPT)
    for n, scale in enumerate(SCALE):
        choose(lambda k: measures[k * PARTS + n] / scale, len(chosen) + OF_EACH)
    return chosen


def look(pixels, picture, size, x, y):
    w, h = size
    out = bytearray()
    for j in range(LOOK):
        for i in range(LOOK):
            px = min(w - 2, max(0, x + CELL + int((i + .5) * AROUND / LOOK) - AROUND // 2))
            py = min(h - 2, max(0, y + CELL + int((j + .5) * AROUND / LOOK) - AROUND // 2))
            at = [((picture * h + py + b) * w + px + a) * 3 for a in (0, 1) for b in (0, 1)]
            out += bytes(sum(pixels[k + c] for k in at) // 4 for c in range(3))
    return out.hex()


def zone(unit, moment, size, x, y):
    boxes = TEXT + (TALK if unit.startswith("E") or moment == "busy" else ())
    x, y = (x + CELL) / size[0], (y + CELL) / size[1]
    return "text" if any(l <= x < r and t <= y < b for l, t, r, b in boxes) else "scene"


def in_band(size, x, y):
    """At the sides, beyond the 4:3 picture, at the height of the eye band"""
    across, down = (x + CELL) / size[0], (y + CELL) / size[1]
    return .53 < down < .81 and abs(across - .5) > .37


def known_difference(m, score, moves, where, band, narrower):
    """The names of the known differences that could explain a place, or nothing. narrower: asks for the comparison of letters"""
    why, names = main_measure(m), []
    if where == "text" and why not in ("colour", "light") and narrower() < SAME_LETTERS:
        names.append("narrow letters")
    if band:
        names.append("eye band")
    if why == "light" and 0 < m["grey"] <= BRIGHTER:
        names.append("brighter")
    if why in ("edge", "lost") and SOFTEST < m["soft"] < SOFTER and m["colour"] < SCALE[1]:
        names.append("softer")
    if why in ("edge", "lost", "extra") and min(m["lost"], m["extra"]) > max(m["lost"], m["extra"]) / 2 and m["colour"] < SCALE[1] and abs(m["grey"]) <= BRIGHTER:
        names.append("dots")
    if moves > max(MOVING, score / 2):
        names.append("moves")
    return ",".join(names)


def thin(a, b, pair):
    """Keeps of each side the picture that most places were judged by, as nothing stands out in any of them. Returns the two."""
    i, j = divmod(collections.Counter(pair).most_common(1)[0][0], len(b))
    for path in {*a, *b} - {a[i], b[j]}:
        os.unlink(path)
    return a[i], b[j]


def scan(job):
    out, folder, (unit, moment, a, b, size), limit = job
    try:
        pixels = load(a + b, size)
    except subprocess.CalledProcessError:
        return [[folder, unit, moment, "unreadable"] + [""] * (len(COLUMNS) - 4)]
    lib = library(out)
    judged = best, measures, pair, moves = judge(lib, pixels, size, (len(a), len(b)))
    rows = []
    for cx, cy in (place for name in ("scene", "text") for place in places(judged, size, KEEP, (unit, moment, name))):
        k = cy * (size[0] // CELL) + cx
        i, j = divmod(pair[k], len(b))
        x, y = cx * CELL, cy * CELL
        parts, where = measures[k * PARTS:(k + 1) * PARTS], zone(unit, moment, size, x, y)
        known = known_difference(dict(zip((*MEASURES, "soft", "grey"), parts)), best[k], moves[k], where, unit[0] not in "EF" and in_band(size, x, y),
                                 lambda: lib.narrower(pixels, *size, i, len(a) + j, x + CELL, y + CELL, ctypes.c_float(NARROW)))
        rows.append([folder, unit, moment, f"{best[k]:.2f}", *(f"{m:.2f}" for m in (*parts, moves[k])), known, x, y, *size, where, a[i], b[j],
                     look(pixels, i, size, x, y) + look(pixels, len(a) + j, size, x, y)])
    if all(float(row[3]) < limit or row[COLUMNS.index("known")] in STILL for row in rows):
        kept = thin(a, b, pair)
        for row in rows:
            row[COLUMNS.index("original"):COLUMNS.index("port") + 1] = kept
    return rows or [[folder, unit, moment, 0] + [""] * (len(COLUMNS) - 4)]


def read(path):
    with open(path) as f:
        return [row for row in csv.DictReader(f, delimiter="\t") if row["look"] is not None]


def run_scan(a):
    table = os.path.join(a.out, "tiles.tsv")
    done = {(r["folder"], r["unit"], r["moment"]) for r in read(table)} if os.path.exists(table) else set()
    jobs = [(a.out, folder, m, a.thin) for folder in map(os.path.abspath, a.pairs) for m in moments(folder, a.units) if (folder, m[0], m[1]) not in done]
    with open(table, "a") as f, concurrent.futures.ProcessPoolExecutor(a.jobs) as pool:
        if not done:
            f.write("\t".join(COLUMNS) + "\n")
        for rows in pool.map(scan, jobs, chunksize=2):
            f.write("".join("\t".join(map(str, row)) + "\n" for row in rows))
            f.flush()
    print(f"{len(jobs)} moments scanned, {len(done)} were done")


def scene_of(row):
    """What is likely to stay in one place: the room file, the event, the fight's stage"""
    unit = row["unit"]
    return unit[:8] if unit[0] == "F" else unit[:4] if unit[0] == "E" else unit, row["moment"].split("-")[0] if unit[0] == "F" else ""


def main_measure(row):
    return max(zip((float(row[m]) / s for m, s in zip(MEASURES, SCALE)), MEASURES))[1]


def card(name, row):
    w, h, x, y = (int(row[k]) for k in ("width", "height", "x", "y"))
    left, top = (min(most - CROP, max(0, v + CELL - CROP // 2)) for v, most in ((x, w), (y, h)))
    l, t = 4 * (x - left), 4 * (y - top)
    crops = [part for side in SIDES for part in ("(", row[side], "-resize", f"{w}x{h}!", "-crop", f"{CROP}x{CROP}+{left}+{top}", "+repage", "-filter", "point",
             "-resize", "400%", "-fill", "none", "-stroke", "red", "-draw", f"rectangle {l},{t} {l + 8 * CELL},{t + 8 * CELL}", ")")]
    label = f"{name} {main_measure(row)} {row['known']}\\n{row['unit']} {row['moment']} {x},{y}"
    return ["(", *crops, "-append", "-background", "white", "-stroke", "none", "-fill", "black", "-pointsize", "14", "-gravity", "north", "-splice", "0x36",
            "-annotate", "+0+2", label, "+gravity", "-bordercolor", "white", "-border", "3", ")"]


def run_show(a):
    name = "-".join(["close", *(a.reason if a.reason != MEASURES else ()), *(a.zone if len(a.zone) == 1 else ())])
    old = {}
    for path in a.rank:
        with open(path) as f:
            for r in csv.DictReader(f, delimiter="\t"):
                if r["score"]:
                    old[r["unit"], r.get("moment") or r["stage"]] = float(r["score"])
    rows = [r for r in read(os.path.join(a.out, "tiles.tsv")) if r["look"]]
    whole = collections.defaultdict(list)
    for r in rows:
        r["zone"] = zone(r["unit"], r["moment"], (int(r["width"]), int(r["height"])), int(r["x"]), int(r["y"]))
        whole[r["folder"], r["unit"], r["moment"], r["zone"]].append(float(r["score"]))
    for r in rows:
        others = sorted(whole[r["folder"], r["unit"], r["moment"], r["zone"]], reverse=True)
        r["alone"] = float(r["score"]) / max(1, others[5] if len(others) > 5 else 0)
    rows = [r for r in rows if float(r["score"]) >= a.least and old.get((r["unit"], r["moment"].split("-")[0]), 0) < a.limit]
    rows = [r for r in rows if main_measure(r) in a.reason and r["zone"] in a.zone]
    rows.sort(key=lambda r: (bool(r["known"]), r["zone"] == "text", -r["alone"]))
    n, size = len(rows), 2 * LOOK * LOOK * 3
    scenes = {s: k for k, s in enumerate(dict.fromkeys(map(scene_of, rows)))}
    ints = lambda values: (ctypes.c_int * n)(*values)
    label = (ctypes.c_int * n)()
    count = library(a.out).group(n, size, bytes.fromhex("".join(r["look"] for r in rows)), ints(scenes[scene_of(r)] for r in rows),
                                 ints(int(r["x"]) for r in rows), ints(int(r["y"]) for r in rows), NEAR, ctypes.c_float(ALIKE), label)
    groups = [[] for _ in range(count)]
    for r, g in zip(rows, label):
        groups[g].append(r)
    with open(os.path.join(a.out, name + ".tsv"), "w") as f:
        f.write("group\tsheet\tplaces\tunits\tscore\treason\tknown\tzone\tx\ty\tfirst\tall\n")
        for g, members in enumerate(groups):
            r, units = members[0], sorted({m["unit"] for m in members})
            f.write("\t".join(map(str, (g, g // A_SHEET + 1, len(members), len(units), r["score"], main_measure(r), r["known"], r["zone"], r["x"], r["y"], f"{r['unit']} {r['moment']}", " ".join(units)))) + "\n")
    cards = [card(f"{g} n{len(m)} {m[0]['score']}", m[0]) for g, m in enumerate(groups[:a.sheets * A_SHEET])]

    def sheet(n):
        mine = cards[n:n + A_SHEET]
        lines = [part for k in range(0, len(mine), ACROSS) for part in ("(", *itertools.chain(*mine[k:k + ACROSS]), "+append", ")")]
        subprocess.run(["magick", *lines, "-append", "-quality", "88", os.path.join(a.out, f"{name}-{n // A_SHEET + 1:02d}.jpg")], check=True)
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        list(pool.map(sheet, range(0, len(cards), A_SHEET)))
    print(f"{n} places in {count} groups, {sum(g[0]['zone'] == 'text' for g in groups)} of them text; {len(cards)} on sheets")


def spoil(pixels, size, counts, fault, x, y, s):
    """Puts a fault of s x s pixels into every picture of the port. A lost spot or line is one that only the original has."""
    w, h = size
    at = lambda n, px, py: ((n * h + py) * w + px) * 3
    for n in range(sum(counts)):
        if fault in ("spot", "outline"):
            for j, i in itertools.product(range(s), range(s)) if n < counts[0] else ():
                if fault == "outline":
                    by = -60 if i == s // 2 else 0
                else:
                    by = round(60 * max(0, 1 - ((i - (s - 1) / 2) ** 2 + (j - (s - 1) / 2) ** 2) / (s / 2) ** 2))
                for k in range(at(n, x + i, y + j), at(n, x + i, y + j) + 3):
                    pixels[k] = min(255, max(0, pixels[k] + by))
        elif n >= counts[0]:
            rows = [bytes(pixels[at(n, x, y + j):at(n, x + s + 2, y + j)]) for j in range(s)]
            for j, i in itertools.product(range(s), range(s)):
                k, row = at(n, x + i, y + j), rows[j]
                if fault == "mirrored":
                    pixels[k:k + 3] = row[(s - 1 - i) * 3:(s - i) * 3]
                elif fault == "hue":
                    pixels[k] = min(255, pixels[k] + 6)
                else:
                    by = 2 * w / 960
                    f = int(by)
                    pixels[k:k + 3] = bytes(round((1 - by + f) * row[(i + f) * 3 + c] + (by - f) * row[min(i + f + 1, s + 1) * 3 + c]) for c in range(3))


FAULTS, SIZES = ("mirrored", "shifted", "spot", "outline", "hue"), (12, 18, 24, 36, 48, 72)     # sizes in pixels of the 960x544 picture
SEEN = 1.0      # the least change of a fault, in levels of a pixel: a shift on a black wall is none


def prove(job):
    out, (unit, moment, a, b, size), seed, least = job
    lib, dice, counts = library(out), random.Random(seed), (len(a), len(b))
    pixels, w = load(a + b, size), size[0]
    before = judge(lib, pixels, size, counts)[0]
    found = []

    def pattern(x, y, s):
        rows = [pixels[((counts[0] * size[1] + y + j) * w + x) * 3 + 1:((counts[0] * size[1] + y + j) * w + x + s) * 3:3] for j in range(s)]
        return sum(abs(r[i] - r[i - 1]) for r in rows for i in range(1, s)) / (s * s)

    def changed(copy, x, y, s, picture):
        starts = [((picture * size[1] + y + j) * w + x) * 3 for j in range(s)]
        return sum(abs(p - q) for k in starts for p, q in zip(copy[k:k + 3 * s], pixels[k:k + 3 * s])) / (3 * s * s)
    for fault in FAULTS:
        for wide in SIZES:
            s = max(2, round(wide * w / 960))
            spots = [(dice.randrange(6, w - s - 8), dice.randrange(size[1] // 6, size[1] * 2 // 3 - s)) for _ in range(12)]
            x, y = max(spots, key=lambda p: pattern(*p, s)) if fault in ("mirrored", "shifted") else spots[0]
            copy = bytearray(pixels)
            spoil(copy, size, counts, fault, x, y, s)
            if changed(copy, x, y, s, 0 if fault in ("spot", "outline") else counts[0]) < SEEN:
                continue
            judged = judge(lib, copy, size, counts)
            after = judged[0]
            across = w // CELL
            here = {(cx, cy) for cx in range((x - CELL) // CELL, (x + s) // CELL + 1) for cy in range((y - CELL) // CELL, (y + s) // CELL + 1)}
            hit = any(after[cy * across + cx] >= least and after[cy * across + cx] > before[cy * across + cx] + .1 for cx, cy in here)
            found.append((fault, wide, hit and bool(here & set(places(judged, size, least, (unit, moment, "scene"))))))
    return found


def run_prove(a):
    found = [list(moments(os.path.abspath(folder))) for folder in a.pairs]
    chosen = [m for all_of_it in found for m in random.Random(1).sample(all_of_it, min(a.moments, len(all_of_it)))]
    total, planted = collections.Counter(), collections.Counter()
    with concurrent.futures.ProcessPoolExecutor(a.jobs) as pool:
        for found in pool.map(prove, [(a.out, m, n, a.least) for n, m in enumerate(chosen)]):
            total.update((fault, wide) for fault, wide, hit in found if hit)
            planted.update((fault, wide) for fault, wide, hit in found)
    print(f"found / planted in {len(chosen)} moments, by size in pixels of 960x544\nfault\t" + "\t".join(map(str, SIZES)))
    for fault in FAULTS:
        print(fault + "\t" + "\t".join(f"{total[fault, wide]}/{planted[fault, wide]}" for wide in SIZES))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("what", choices=("scan", "show", "prove"))
    p.add_argument("out")
    p.add_argument("pairs", nargs="*")
    p.add_argument("--jobs", type=int, default=8)
    p.add_argument("--rank", nargs="*", default=[])
    p.add_argument("--limit", type=float, default=1e9)
    p.add_argument("--least", type=float, default=1)
    p.add_argument("--reason", nargs="*", choices=MEASURES, default=MEASURES)
    p.add_argument("--zone", nargs="*", choices=("scene", "text"), default=("scene", "text"))
    p.add_argument("--sheets", type=int, default=10)
    p.add_argument("--units", nargs="*", help="scan: only these")
    p.add_argument("--thin", type=float, default=0, metavar="SCORE", help="scan: DELETE all but one picture a side of a moment without a place of this score, but for narrow letters")
    p.add_argument("--moments", type=int, default=100)
    a = p.parse_args()
    os.makedirs(a.out, exist_ok=True)
    library(a.out)
    {"scan": run_scan, "show": run_show, "prove": run_prove}[a.what](a)


if __name__ == "__main__":
    sys.exit(main())
