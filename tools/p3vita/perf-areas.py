#!/usr/bin/env python3
"""Prints the fps of a run per area, from the `p4diag: perf` lines of its orpheus.log (P4PC_DIAG=1).

    perf-areas.py ORPHEUS_LOG       prints the table and writes it to perf-areas.txt beside ORPHEUS_LOG

A perf line covers one window (ten seconds, or up to an area change) of n flips at avg ms each, so its wall time is n * avg. The total and
every area's fps are flips over wall seconds. Busy is the game thread's ms per flip. Windows under 30 flips print no line and are not
counted, nor are flips after the 3000th line.
"""
import re
import sys
from pathlib import Path

PERF_LINE = re.compile(r'p4diag: perf t=\d+s area="([^"]*)" fps=[\d.]+ n=(\d+) avg=([\d.]+)ms .*? busy=([\d.]+)ms')


def main():
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    log = Path(sys.argv[1])
    areas = {}
    for line in log.read_text(errors="replace").splitlines():
        m = PERF_LINE.search(line)
        if not m:
            continue
        flips = int(m.group(2))
        area = areas.setdefault(m.group(1), [0, 0.0, 0.0])
        area[0] += flips
        area[1] += flips * float(m.group(3)) / 1000
        area[2] += flips * float(m.group(4))
    if not areas:
        print(f"no p4diag: perf lines in {log} (P4PC_DIAG=1 prints them)", file=sys.stderr)
        return 1

    flips = sum(a[0] for a in areas.values())
    wall = sum(a[1] for a in areas.values())
    busy = sum(a[2] for a in areas.values())
    rows = [("all", flips, wall, busy)] + [(name, *a) for name, a in areas.items()]
    lines = [f"{'area':<24} {'flips':>7} {'wall s':>8} {'fps':>6} {'busy ms/flip':>12}"]
    lines += [f"{name:<24} {n:>7} {s:>8.0f} {n / s:>6.1f} {b / n:>12.1f}" for name, n, s, b in rows]
    text = "\n".join(lines)
    (log.parent / "perf-areas.txt").write_text(text + "\n")
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
