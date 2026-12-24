#!/usr/bin/env python3
"""Prints one row per hardware run of prototype-session.sh, from each run's orpheus.log and outcome (only the lines after the route's
`measure`, `p4diag: window restarted`; a log without that line is read whole).

    session-table.py RUN_DIR...       each RUN_DIR named SCENE-ROUTE, as prototype-session.sh makes them

frame ms: the game's flip time (p4diag: perf): mean over all flips, the worst window's p95, the worst flip. 30 fps holds when at
most 1 % of the frames were shown late (see late), or, without p3gxm: perf lines, took more than two 60 Hz ticks (the perf lines' cad= counts):
a frame is on time within two screen refreshes, 33.37 ms at the Vita's 59.94 Hz, which the integer p95 rounds to 34. The old line, 5 % by the game's
own clock, called scenes steady that stuttered at every crossing of the two clocks. game: the game thread's CPU ms per flip (the cpu_ms of its pmu lines, p3vita: pmu thread=game, over
the flips of the same windows) and its cycles per instruction (CPI) from the clean pmu spans; the clean spans cover only part of the
thread's time, so their counts per flip would read low. cover: the share of the game and the render thread's CPU time those clean spans hold, in %; under 20 the
CPI stands for little, and something keeps the thread from a core to itself. render, gpu, gpuperiod: the render thread's work per frame, the GPU time of
the main scene and the GPU's frame-to-frame period (p3gxm: perf, P3VITA_DIAG=gpu): mean / p95 / max, the p95 and max being the worst
window's. gxm draws/calls: the mean sceGxmDraw calls and calls to the GXM context a frame (gxmdraws, gxmcalls), "-" for a build that does
not print them. late: the flips that came more than two vblanks after the flip before, summed.

Under the table, each run with p3gxm: gpuslow lines (P3VITA_DIAG=gpuslow) gets one line naming its slowest flips by GPU ms, slowest first:
"battle-stencil slowest gpu: flips 2731 52.1 ms, 2810 48.0 ms, ... (whole run: 37 of 4500 stamped frames at 33.3 ms or more)".
"""
import re
import sys
from pathlib import Path

PERF = re.compile(r'p4diag: perf t=\d+s area="[^"]*" fps=[\d.]+ n=(\d+) avg=([\d.]+)ms p50=\d+ p95=(\d+) p99=\d+ max=([\d.]+)ms')
COVER = re.compile(r'p3vita: pmu t=\d+s .*thread=(game|render) .*cover=([\d.]+)% cpu_ms=([\d.]+)')
PMU = re.compile(r'p3vita: pmu t=\d+s .*thread=game .*cpu_ms=([\d.]+) .*cycles=(\d+) ev68=(\d+)')
GXM = re.compile(r'p3gxm: perf frames=\S+ stamped=(\d+) .*')
SLOW = re.compile(r'p3gxm: gpuslow flip=(\d+) gpu=([\d.]+)ms')
SUMMARY = re.compile(r'p3gxm: gpuslow summary frames=(\d+) slow=(\d+)')
SLOWEST = 10


def stat(line, key):
    m = re.search(rf' {key}=([\d.]+)/([\d.]+)/([\d.]+)ms', line)
    return tuple(map(float, m.groups())) if m else None


def merge(rows):
    """(weight, (mean, p95, max)) rows to one weighted mean, the worst p95 and max."""
    rows = [(w, s) for w, s in rows if s and w]
    total = sum(w for w, _ in rows)
    if not total:
        return "-"
    mean = sum(w * s[0] for w, s in rows) / total
    return f"{mean:.1f}/{max(s[1] for _, s in rows):.1f}/{max(s[2] for _, s in rows):.1f}"


def counts(line):
    """(draws, calls) a frame of a p3gxm perf line, or None."""
    m = re.search(r' gxmdraws=([\d.]+) gxmcalls=([\d.]+)', line)
    return tuple(map(float, m.groups())) if m else None


def mean_counts(rows):
    rows = [r for r in rows if r]
    return "/".join(f"{sum(column) / len(rows):.0f}" for column in zip(*rows)) if rows else "-"


def measured(run):
    """The lines of the run's orpheus.log after the route's measure starts."""
    log = (run / "orpheus.log").read_text(errors="replace").splitlines() if (run / "orpheus.log").exists() else []
    start = next((i for i, l in enumerate(log) if l.startswith("p4diag: window restarted")), 0)
    return log[start:]


def slowest(run):
    """The run's slowest flips line, or None without gpuslow lines."""
    slow, summary = [], None
    for line in measured(run):
        if m := SLOW.search(line):
            slow.append((float(m[2]), int(m[1])))
        elif m := SUMMARY.search(line):
            summary = f" (whole run: {m[2]} of {m[1]} stamped frames at 33.3 ms or more)"
    if not slow:
        return None
    slow.sort(reverse=True)
    flips = ", ".join(f"{flip} {ms:.1f} ms" for ms, flip in slow[:SLOWEST])
    return f"{run.name} slowest gpu: flips {flips}{summary or f' ({len(slow)} logged, no summary: the run did not exit cleanly)'}"


def row(run):
    outcome = (run / "outcome").read_text().strip() if (run / "outcome").exists() else "missing"
    flips = wall = 0
    p95 = worst = 0.0
    within_two = over_two = 0
    cpu_ms = 0.0
    cycles = instructions = 0
    render, gpu, gpu_period, gxm = [], [], [], []
    late = shown = 0
    clean = {"game": [0.0, 0.0], "render": [0.0, 0.0]}
    for line in measured(run):
        if m := COVER.search(line):
            clean[m[1]][0] += float(m[2]) * float(m[3])
            clean[m[1]][1] += float(m[3])
        if m := PERF.search(line):
            n = int(m[1])
            flips += n
            wall += n * float(m[2])
            p95 = max(p95, float(m[3]))
            worst = max(worst, float(m[4]))
            if c := re.search(r' cad=(\d+)/(\d+)/(\d+)/(\d+)', line):
                within_two += int(c[1]) + int(c[2])
                over_two += int(c[3]) + int(c[4])
        elif m := PMU.search(line):
            cpu_ms += float(m[1])
            cycles += int(m[2])
            instructions += int(m[3])
        elif m := GXM.search(line):
            render.append((150, stat(line, "render")))
            gxm.append(counts(line))
            gpu.append((int(m[1]), stat(line, "gpu")))
            gpu_period.append((int(m[1]), stat(line, "gpuperiod")))
            if n := re.search(r' late=(\d+)', line):
                late += int(n[1])
                shown += 150
    scene, _, route = run.name.partition("-")
    frame = f"{wall / flips:.1f}/{p95:.0f}/{worst:.0f}" if flips else "-"
    ticked = within_two + over_two
    holds = ("yes" if late <= 0.01 * shown else "no") if shown else ("yes" if over_two <= 0.01 * ticked else "no") if ticked else "-"
    cover = "/".join(f"{share / ms:.0f}" if ms else "-" for share, ms in clean.values())
    game = f"{cpu_ms / flips:.1f} {cycles / instructions:.2f}" if flips and instructions else "-"
    return [scene, route, outcome, str(flips), frame, holds, game, cover, merge(render), mean_counts(gxm), merge(gpu), merge(gpu_period), f"{late} of {shown}"]


def main():
    if len(sys.argv) < 2:
        print(__doc__, file=sys.stderr)
        return 2
    head = ["scene", "route", "outcome", "flips", "frame ms mean/p95/max", "30fps", "game ms/flip CPI", "cover %", "render ms", "gxm draws/calls", "gpu ms", "gpuperiod ms", "late"]
    rows = [head] + [row(Path(r)) for r in sys.argv[1:]]
    widths = [max(len(r[i]) for r in rows) for i in range(len(head))]
    for r in rows:
        print("  ".join(c.ljust(w) for c, w in zip(r, widths)).rstrip())
    lines = [s for s in (slowest(Path(r)) for r in sys.argv[1:]) if s]
    if lines:
        print()
        print("\n".join(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main())
