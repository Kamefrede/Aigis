#!/usr/bin/env python3
"""compare.py ORIGINAL PORT [--pairs DIR] [--limit LEVELS]: the colours of the original's pictures beside the port's, as a table.

ORIGINAL holds play.py's shot_NAME.png (640x448), PORT the port's shot_NAME.png of the same route at P4PC_ASPECT=4:3 (a Vita
capture holds the 4:3 picture stretched over 960x544). Regions are in 640x448 coordinates (REGIONS). For each: the mean RGB of both, the difference (port less original), the
difference of the medians, and the overlap of the two brightness histograms (1.00: the same). Lines beyond LEVELS (default 3, what the Vita's
rounding explains) get a mark. A low overlap with near means says that the contents differ (a pose, a camera), not the colours.
--pairs writes NAME.png with the original on the left.
"""
import argparse, os, subprocess

WIDTH, HEIGHT = 640, 448
REGIONS = {
    # name: [(what, left, top, width, height)]
    "title": [("silhouette", 60, 220, 60, 60), ("logo red", 560, 100, 50, 8)],
    "title-load": [("silhouette", 60, 220, 60, 60)],
    "load": [("panel", 200, 200, 300, 25), ("bottom bar", 250, 420, 200, 20)],
    "lounge": [("carpet", 100, 260, 400, 120), ("counter", 420, 110, 180, 40)],
    "camp": [("orange bar", 5, 200, 25, 200)],
    "camp-skill": [("dark blue", 20, 200, 120, 100), ("light blue", 330, 260, 150, 60)],
    "camp-item": [("left", 20, 200, 180, 150), ("right", 300, 270, 250, 30)],
    "camp-persona": [("background", 230, 300, 60, 80)],
    "camp-equip": [("background", 20, 250, 130, 100)],
    "camp-status": [("background", 20, 370, 250, 30)],
    "camp-config": [("panel", 540, 100, 80, 200)],
    "entrance": [("rug", 330, 370, 150, 50), ("place name", 200, 410, 100, 18)],
    "floor": [("tiles", 250, 160, 160, 60), ("place name", 150, 412, 120, 16)],
    "battle-start-10": [], "battle-start-20": [], "battle-start-35": [],
    "wheel": [("floor", 240, 330, 100, 40), ("wall", 380, 60, 90, 40)],
    "skills": [("list", 130, 312, 200, 14), ("wall", 380, 60, 90, 40)],
    "target": [("wall", 380, 60, 90, 40)],
    "agi-60": [], "agi-90": [], "agi-120": [], "agi-150": [],
}


def pixels(path):
    command = ["magick", path, "-alpha", "off"]
    command += ["-filter", "box", "-resize", f"{WIDTH}x{HEIGHT}!", "-depth", "8", "rgb:-"]
    return subprocess.run(command, capture_output=True, check=True).stdout


def region(data, left, top, width, height):
    rows = b"".join(data[3 * (WIDTH * y + left):3 * (WIDTH * y + left + width)] for y in range(top, top + height))
    channels = [rows[c::3] for c in range(3)]
    count = width * height
    mean = [sum(c) / count for c in channels]
    median = [sorted(c)[count // 2] for c in channels]
    histogram = [0] * 32
    for r, g, b in zip(*channels):
        histogram[(r * 77 + g * 151 + b * 28) >> 11] += 1
    return mean, median, [n / count for n in histogram]


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("original")
    p.add_argument("port")
    p.add_argument("--pairs")
    p.add_argument("--limit", type=float, default=3)
    a = p.parse_args()
    print("| moment | region | original RGB | port RGB | difference | medians | overlap | |\n|---|---|---|---|---|---|---|---|")
    for name, regions in REGIONS.items():
        ours, theirs = (os.path.join(d, f"shot_{name}.png") for d in (a.port, a.original))
        if not (os.path.exists(ours) and os.path.exists(theirs)):
            print(f"| {name} | no picture | | | | | | |")
            continue
        original, port = pixels(theirs), pixels(ours)
        for what, *box in [("whole", 0, 0, WIDTH, HEIGHT), *regions]:
            (m0, d0, h0), (m1, d1, h1) = region(original, *box), region(port, *box)
            difference = [y - x for x, y in zip(m0, m1)]
            medians = [y - x for x, y in zip(d0, d1)]
            overlap = sum(map(min, h0, h1))
            text = lambda v, f: " ".join(format(x, f) for x in v)
            mark = "**" if max(map(abs, difference)) > a.limit else ""
            print(f"| {name} | {what} | {text(m0, '.1f')} | {text(m1, '.1f')} | {text(difference, '+.1f')} | {text(medians, '+d')} | {overlap:.2f} | {mark} |")
        if a.pairs:
            os.makedirs(a.pairs, exist_ok=True)
            subprocess.run(["magick", theirs, "(", ours, "-resize", f"{WIDTH}x{HEIGHT}!", ")", "-alpha", "off", "+append",
                            os.path.join(a.pairs, f"{name}.png")], check=True)


if __name__ == "__main__":
    main()
